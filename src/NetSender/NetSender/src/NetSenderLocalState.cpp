#include "NetSenderLocalState.h"
#include "NetSenderMacro.h"
#include "CSystem/CSystemAPI.h"
#include <algorithm>
#include <cstring>
#include <utility>

int32_t NetSenderLocalState::configureRaw(NetInterfaceEntropyFunction entropy, void* context,
    NetSenderLocalRawListener* listener, bool server, uint32_t maximum)
{
    if (m_started || m_stopping || listener == nullptr || entropy == nullptr || maximum == 0 || m_pid <= 0)
    {
        return NI_INVALID_ARGUMENT;
    }
    if (m_inbox->active())
    {
        return NI_INVALID_STATE;
    }
    // 默认输出池的初始化失败是持久状态，必须在发布IPC代次前报告，允许启动前重新配置。
    if (m_outputPool->status() != NI_OK) { return m_outputPool->status(); }
    const int32_t capacity = ProcessWork::instance().receivePayloadLimit();
    if (ProcessWork::instance().receiveBufferCount() == 0)
    {
        return NI_INVALID_STATE;
    }
    if (capacity < kNetSenderLocalReceiveBytes - 12)
    {
        return NI_BUFFER_TOO_SMALL;
    }
    const int32_t peersReady = preparePeers(maximum);
    if (peersReady != NI_OK) { return peersReady; }
    m_started = true;
    m_options = NetInterfaceTlsOptions();
    m_options.server = server ? 1 : 0;
    m_options.entropy = entropy;
    m_options.entropyContext = context;

    m_now = now();
    const int32_t started = m_inbox->start(server);
    if (started != NI_OK)
    {
        m_started = false;
        return started;
    }
    m_rawListener = listener;
    return NI_OK;
}

void NetSenderLocalState::pumpRaw(uint64_t id, NetSenderLocalPeer& peer)
{
    if (!peer.m_ready)
    {
        // 这里不认证PID。业务/管理端点将通过远端CA及本次挑战认证。
        peer.m_ready = true;
        m_rawListener->onRawLocalReady(id, peer.m_pid);
    }
    uint32_t inputSteps = 0;
    for (; inputSteps < m_policy.m_peerSteps && peer.m_phase != NET_LOCAL_CLOSED && !m_stopping; ++inputSteps)
    {
        NetInterfaceTunnelRecord record = {};
        const int32_t ready = peer.m_rawDecoder->peek(record);
        if (ready == NI_READY)
        {
            const uint64_t admitted = peer.m_rawDeadline != 0 || peer.m_phase != NET_LOCAL_ACTIVE ? now() : 0;
            if (expireDrain(id, peer, admitted))
            {
                return;
            }
            if (peer.m_rawDeadline != 0 && admitted >= peer.m_rawDeadline)
            {
                close(id, NI_TIMEOUT);
                return;
            }
            if (!m_rawListener->onRawLocalRecord(id, record))
            {
                const uint64_t rejected = now();
                if (peer.m_rawDeadline == 0)
                {
                    peer.m_rawDeadline = rejected > UINT64_MAX - m_policy.m_backpressureMs ? UINT64_MAX : rejected + m_policy.m_backpressureMs;
                }
                if (rejected >= peer.m_rawDeadline)
                {
                    close(id, NI_TIMEOUT);
                    return;
                }
                NetExecution::deadline(peer.m_rawDeadline, rejected);
                break;
            }
            peer.m_rawDeadline = 0;
            peer.m_rawDecoder->consume();
            peer.m_activity = m_now;
        }
        else if (ready < 0)
        {
            close(id, ready);
            break;
        }
        else if (!peer.m_input.empty())
        {
            NetSenderLocalChunk& chunk = peer.m_input.front();
            uint32_t used = 0;
            const int32_t fed = peer.m_rawDecoder->feed(chunk.m_bytes.data() + chunk.m_offset,
                static_cast<uint32_t>(chunk.m_bytes.size()) - chunk.m_offset, used);
            if (fed < 0)
            {
                close(id, fed);
                break;
            }
            chunk.m_offset += used;
            if (chunk.m_offset == chunk.m_bytes.size())
            {
                if (peer.m_window.received(chunk.m_packet) != NI_OK)
                {
                    close(id, NI_PROTOCOL_ERROR);
                    break;
                }
                peer.m_ackPending = peer.m_window.receipt();
                peer.m_input.pop_front();
            }
        }
        else
        {
            if (peer.m_phase == NET_LOCAL_ENDED)
            {
                const int32_t finished = peer.m_rawDecoder->finish();
                close(id, finished < 0 ? finished : NI_OK);
            }
            break;
        }
    }
    if (peer.m_phase == NET_LOCAL_CLOSED || m_stopping)
    {
        return;
    }
    if (inputSteps == m_policy.m_peerSteps)
    {
        NetInterfaceTunnelRecord pending = {};
        // 解码、派发和处理有序 END 各占一步。仅预算用尽且本地还有工作时立即续轮。
        if (!peer.m_input.empty() || peer.m_phase == NET_LOCAL_ENDED || peer.m_rawDecoder->peek(pending) == NI_READY)
        {
            NetExecution::progress();
        }
    }
    if (peer.m_ackPending != 0 && peer.m_remoteKnown && peer.m_phase == NET_LOCAL_ACTIVE)
    {
        const int32_t sent = transmit(peer, NET_LOCAL_ACK, peer.m_ackPending, nullptr, 0);
        if (sent == NET_SENDER_IPC_ACCEPTED)
        {
            peer.m_ackPending = 0;
        }
        else if (!NetSenderIpcChannel::retryable(sent))
        {
            sendFailure(id, peer, sent);
            return;
        }
    }
    uint32_t budget = m_policy.m_outputBytes;
    for (uint32_t step = 0; step < m_policy.m_peerSteps && !peer.m_rawOutput.empty() && peer.m_phase == NET_LOCAL_ACTIVE && !m_stopping; ++step)
    {
        const uint64_t next = peer.m_window.next();
        if (next == 0 || budget == 0)
        {
            break;
        }
        NetSenderLocalChunk& front = peer.m_rawOutput.front();
        const uint32_t size = (std::min)((std::min)(static_cast<uint32_t>(front.m_bytes.size()) - front.m_offset, 16384U), budget);
        const int32_t sent = transmit(peer, peer.m_remoteKnown ? NET_LOCAL_DATA : NET_LOCAL_OPEN,
            next, front.m_bytes.data() + front.m_offset, size);
        if (NetSenderIpcChannel::retryable(sent))
        {
            break;
        }
        if (sent != NET_SENDER_IPC_ACCEPTED)
        {
            sendFailure(id, peer, sent);
            break;
        }
        if (peer.m_window.outstanding() == 0)
        {
            peer.m_ackTime = now();
        }
        if (peer.m_window.published(next) != NI_OK)
        {
            close(id, NI_INVALID_STATE);
            break;
        }
        front.m_offset += size;
        budget -= size;
        if (front.m_offset == front.m_bytes.size())
        {
            peer.m_rawOutput.pop_front();
        }
        if ((budget == 0 || step + 1 == m_policy.m_peerSteps) && !peer.m_rawOutput.empty() && peer.m_window.next() != 0)
        {
            NetExecution::progress();
            break;
        }
    }
}

NetSenderLocalRouteKey::NetSenderLocalRouteKey(const uint8_t* generation, int32_t pid, bool open) :
m_pid(pid), m_open(open)
{
    std::copy(generation, generation + 16, m_generation.begin());
}

bool NetSenderLocalRouteKey::operator==(const NetSenderLocalRouteKey& other) const
{
    return m_pid == other.m_pid && m_open == other.m_open && m_generation == other.m_generation;
}

size_t NetSenderLocalRouteHash::operator()(const NetSenderLocalRouteKey& key) const
{
    size_t value = static_cast<size_t>(key.m_pid) ^ (key.m_open ? 2166136261U : 16777619U);
    for (size_t index = 0; index < key.m_generation.size(); ++index)
    {
        value = (value ^ key.m_generation[index]) * 16777619U;
    }
    return value;
}

NetSenderLocalInboxCall::NetSenderLocalInboxCall(NetSenderLocalInboxState& state) :
m_state(state), m_accepted(false)
{
    uint32_t value = state.m_admission.load(std::memory_order_acquire);
    uint32_t retries = 0;
    while (value < 0x7fffffffU)
    {
        if (state.m_admission.compare_exchange_weak(value, value + 1, std::memory_order_acquire, std::memory_order_acquire))
        {
            m_accepted = true;
            break;
        }
        NetSenderLocalInboxState::pauseContention(retries);
    }
}

NetSenderLocalInboxCall::~NetSenderLocalInboxCall()
{
    if (m_accepted)
    {
        if (m_state.m_execution != nullptr) { m_state.m_execution->wake(); }
        m_state.m_admission.fetch_sub(1, std::memory_order_release);
    }
}

bool NetSenderLocalInboxCall::accepted() const
{
    return m_accepted;
}

NetSenderLocalInput::NetSenderLocalInput() :
m_pid(0),
m_peer(0),
m_reason(NI_OK)
{

}

NetSenderLocalInput::NetSenderLocalInput(NetSenderLocalInput&& other) :
m_lane(std::move(other.m_lane)),
m_pid(other.m_pid),
m_peer(other.m_peer),
m_reason(other.m_reason),
m_bytes(std::move(other.m_bytes))
{
    other.m_pid = 0;
    other.m_peer = 0;
    other.m_reason = NI_OK;
}

NetSenderLocalInput& NetSenderLocalInput::operator=(NetSenderLocalInput&& other)
{
    if (this != &other)
    {
        m_lane = std::move(other.m_lane);
        m_pid = other.m_pid;
        m_peer = other.m_peer;
        m_reason = other.m_reason;
        m_bytes = std::move(other.m_bytes);
        other.m_pid = 0;
        other.m_peer = 0;
        other.m_reason = NI_OK;
    }
    return *this;
}

NetSenderLocalInboxLane::NetSenderLocalInboxLane(int32_t pid, uint64_t peer, const uint8_t* remote) :
m_pid(pid),
m_peer(peer),
m_remote(),
m_reason(NI_OK),
m_retired(false),
m_failureTaken(false),
m_queued(false),
m_previous(nullptr),
m_next(nullptr)
{
    if (remote != nullptr)
    {
        std::copy(remote, remote + 16, m_remote.begin());
    }
}

NetSenderLocalInboxState::NetSenderLocalInboxState(const NetSenderLocalInboxPools& pools) :
m_execution(nullptr),
m_admission(0x80000000U),
m_routeFailed(false),
m_initializationResult(NI_OK),
m_importBudget(pools.m_importBudget),
m_queueMaintenance(pools.m_queueMaintenance),
m_routeMaintenance(pools.m_routeMaintenance),
m_clearMaintenance(pools.m_clearMaintenance),
m_dataPool(pools.m_data),
m_controlPool(pools.m_control),
m_openPool(pools.m_open),
m_incoming(false),
m_routes(pools.m_routeBuckets, pools.m_routes),
m_open(new NetSenderLocalInboxLane(0, 0)),
m_first(nullptr),
m_last(nullptr),
m_started(false),
m_active(false),
m_acceptOpen(false)
{
    if (pools.m_routeBuckets == 0 || m_importBudget == 0)
    {
        m_initializationResult = NI_INVALID_ARGUMENT;
        return;
    }
    const int32_t states[] = {m_dataPool.status(), m_controlPool.status(), m_openPool.status()};
    for (size_t index = 0; index < 3; ++index)
    {
        if (states[index] != NI_OK)
        {
            m_initializationResult = states[index];
            return;
        }
    }
    LockFreeQueueResult result = m_incoming.configurePool(pools.m_queue);
    if (result == LockFreeQueueSuccess)
    {
        result = m_incoming.configureAutomaticMaintenance(pools.m_queueMaintenanceInterval, pools.m_queueMaintenanceBudget);
    }
    if (result == LockFreeQueueSuccess)
    {
        result = m_incoming.configureConsumerYieldInterval(pools.m_queueConsumerYieldInterval);
    }
    if (result == LockFreeQueueSuccess)
    {
        result = m_incoming.configureCapacityWait(pools.m_queueCapacityRetriesBeforeSleep, pools.m_queueCapacitySleepMilliseconds);
    }
    if (result == LockFreeQueueSuccess)
    {
        result = m_incoming.configureProducerCounters(pools.m_queueDistributedCounters);
    }
    if (result == LockFreeQueueSuccess)
    {
        result = m_incoming.configureCancelableReservations(pools.m_queueCancelableReservations);
    }
    if (result == LockFreeQueueSuccess)
    {
        result = m_incoming.setGrowPolicy(pools.m_queueGrowPolicy);
    }
    if (result == LockFreeQueueSuccess)
    {
        result = m_incoming.setShrinkPolicy(pools.m_queueShrinkPolicy);
    }
    if (result == LockFreeQueueSuccess)
    {
        result = m_incoming.tryInit();
    }
    if (result != LockFreeQueueSuccess)
    {
        m_initializationResult = result == LockFreeQueueInvalidConfiguration ? NI_INVALID_ARGUMENT :
            result == LockFreeQueueAtomicUnavailable ? NI_NOT_SUPPORTED : NI_NO_MEMORY;
    }
    else if (m_routes.status() != LockFreeHashMapOk)
    {
        m_initializationResult = m_routes.status() == LockFreeHashMapInvalidArgument ? NI_INVALID_ARGUMENT :
            m_routes.status() == LockFreeHashMapUnsupported ? NI_NOT_SUPPORTED : NI_NO_MEMORY;
    }
}

NetSenderLocalInboxState::~NetSenderLocalInboxState()
{
    quiesce();
    clear();
}

void NetSenderLocalInboxState::queue(NetSenderLocalInboxLane& lane)
{
    if (lane.m_queued)
    {
        return;
    }
    lane.m_previous = m_last;
    lane.m_next = nullptr;
    if (m_last == nullptr)
    {
        m_first = &lane;
    }
    else
    {
        m_last->m_next = &lane;
    }
    m_last = &lane;
    lane.m_queued = true;
}

void NetSenderLocalInboxState::unqueue(NetSenderLocalInboxLane& lane)
{
    if (!lane.m_queued)
    {
        return;
    }
    if (lane.m_previous == nullptr)
    {
        m_first = lane.m_next;
    }
    else
    {
        lane.m_previous->m_next = lane.m_next;
    }
    if (lane.m_next == nullptr)
    {
        m_last = lane.m_previous;
    }
    else
    {
        lane.m_next->m_previous = lane.m_previous;
    }
    lane.m_previous = nullptr;
    lane.m_next = nullptr;
    lane.m_queued = false;
}

void NetSenderLocalInboxState::fail(NetSenderLocalInboxLane& lane, int32_t reason)
{
    int32_t expected = NI_OK;
    lane.m_reason.compare_exchange_strong(expected, reason);
}

void NetSenderLocalInboxState::pauseContention(uint32_t& retries)
{
    if (++retries == 64)
    {
        retries = 0;
        CSystem::Sleep(0);
    }
}

int32_t NetSenderLocalInboxState::routeResult(const LockFreeHashMapResult& result)
{
    if (result.m_committed)
    {
        return NI_OK;
    }
    switch (result.m_status)
    {
    case LockFreeHashMapCapacityLimit:
    case LockFreeHashMapGrowthDeclined:
    case LockFreeHashMapProtectionUnavailable:
    case LockFreeHashMapVersionExhausted:
    case LockFreeHashMapDirectoryFull:
        return NI_LIMIT_EXCEEDED;
    case LockFreeHashMapNoMemory:
        return NI_NO_MEMORY;
    default:
        return NI_INVALID_STATE;
    }
}

void NetSenderLocalInboxState::discard(NetSenderLocalInboxLane& lane)
{
    lane.m_input.clear();
}

void NetSenderLocalInboxState::quiesce()
{
    m_admission.fetch_or(0x80000000U, std::memory_order_acq_rel);
    while (m_admission.load(std::memory_order_acquire) != 0x80000000U)
    {
        CSystem::Sleep(1);
    }
}

void NetSenderLocalInboxState::eraseRoute(const NetSenderLocalRouteKey& key, const std::shared_ptr<NetSenderLocalInboxLane>& lane)
{
    // 只有owner修改路由，find/erase之间不存在另一个写者；快照仅用于核对归属。
    decltype(m_routes)::Snapshot snapshot;
    const LockFreeHashMapResult found = m_routes.find(key, snapshot);
    if (found.m_status == LockFreeHashMapNotFound)
    {
        return;
    }
    if (found.m_status != LockFreeHashMapOk)
    {
        m_routeFailed = true;
        return;
    }
    if (*snapshot.m_value == lane && !m_routes.tryEraseIf(key, snapshot.m_version, true, false).m_committed)
    {
        m_routeFailed = true;
    }
}

void NetSenderLocalInboxState::pump()
{
    if (m_routeFailed.load())
    {
        // 路由查询或撤销失败后无法证明连接归属；由owner结算各通道，禁止继续静默丢包。
        for (const auto& item : m_generations)
        {
            fail(*item.second, NI_INVALID_STATE);
        }
    }
    NetSenderLocalInput* incoming = nullptr;
    // 只限制本轮导入工作量，后续轮次继续消费；不是接纳或队列容量限制。
    uint32_t imported = 0;
    for (; imported < m_importBudget && m_incoming.pop(&incoming); ++imported)
    {
        std::unique_ptr<NetSenderLocalInput> input(incoming);
        std::shared_ptr<NetSenderLocalInboxLane> lane = input->m_lane;
        // 未识别OPEN在owner按最新绑定重新归属，共同入口保证它不被同生产者后来的DATA越过。
        if (lane == m_open)
        {
            for (const auto& item : m_generations)
            {
                if (item.second->m_pid == input->m_pid &&
                    NetSenderLocalPacket::sameGeneration(item.second->m_remote.data(), input->m_bytes.data() + 16))
                {
                    lane = item.second;
                    break;
                }
            }
        }
        input->m_lane.reset();
        if (!lane)
        {
            continue;
        }
        if (lane->m_retired.load() || lane->m_reason.load() < 0)
        {
            if (!lane->m_retired.load() && !lane->m_failureTaken)
            {
                // 失败通知占用原通道的轮转位置，不能被随后导入的其它通道插到前面。
                queue(*lane);
            }
            continue;
        }
        try
        {
            input->m_peer = lane->m_peer;
            lane->m_input.push_back(std::move(*input));
            queue(*lane);
        }
        catch (...)
        {
            if (lane != m_open)
            {
                fail(*lane, NI_NO_MEMORY);
            }
        }
    }
    if (imported == m_importBudget)
    {
        // 本批可能全属于退役通道。继续检查入口一次，空队列下一轮即可正常等待。
        NetExecution::progress();
    }
    // 错误标量不依赖正文队列空位；满队列/低内存仍会交付一次通道终态。
    for (const auto& item : m_generations)
    {
        NetSenderLocalInboxLane& lane = *item.second;
        if (lane.m_reason.load() < 0 && !lane.m_failureTaken)
        {
            discard(lane);
            queue(lane);
        }
    }
    m_incoming.maintain(m_queueMaintenance);
    m_routes.maintain(m_routeMaintenance);
}

void NetSenderLocalInboxState::adoptOpen(NetSenderLocalInboxLane& lane)
{
    auto input = m_open->m_input.begin();
    while (input != m_open->m_input.end())
    {
        if (input->m_pid != lane.m_pid || !NetSenderLocalPacket::sameGeneration(input->m_bytes.data() + 16, lane.m_remote.data()))
        {
            ++input;
            continue;
        }
        if (lane.m_reason.load() == NI_OK)
        {
            try
            {
                input->m_peer = lane.m_peer;
                lane.m_input.push_back(std::move(*input));
            }
            catch (...)
            {
                fail(lane, NI_NO_MEMORY);
            }
        }
        input = m_open->m_input.erase(input);
    }
    if (m_open->m_input.empty())
    {
        unqueue(*m_open);
    }
    if (!lane.m_input.empty() || lane.m_reason.load() < 0)
    {
        queue(lane);
    }
}

void NetSenderLocalInboxState::clear()
{
    // quiesce完成之后才能调用，既无在途发布，也无第二个队列消费者。
    NetSenderLocalInput* incoming = nullptr;
    while (m_incoming.pop(&incoming))
    {
        std::unique_ptr<NetSenderLocalInput> input(incoming);
    }
    for (const auto& item : m_generations)
    {
        item.second->m_retired.store(true);
        discard(*item.second);
    }
    m_routeFailed = !m_routes.tryClear(true, false).m_committed;
    m_routes.maintain(m_clearMaintenance);
    m_first = nullptr;
    m_last = nullptr;
    m_generations.clear();
    discard(*m_open);
    m_open->m_queued = false;
    m_open->m_previous = nullptr;
    m_open->m_next = nullptr;
}

NetSenderLocalChunk::NetSenderLocalChunk() : m_packet(0), m_offset(0)
{

}

NetSenderLocalChunk::NetSenderLocalChunk(NetSenderLocalChunk&& other) :
m_packet(other.m_packet), m_offset(other.m_offset), m_bytes(std::move(other.m_bytes))
{
    other.m_packet = 0;
    other.m_offset = 0;
}

NetSenderLocalChunk& NetSenderLocalChunk::operator=(NetSenderLocalChunk&& other)
{
    if (this != &other)
    {
        m_packet = other.m_packet;
        m_offset = other.m_offset;
        m_bytes = std::move(other.m_bytes);
        other.m_packet = 0;
        other.m_offset = 0;
    }
    return *this;
}

NetSenderLocalPeer::NetSenderLocalPeer() :
m_pid(0),
m_reason(0),
m_ready(false),
m_phase(NET_LOCAL_ACTIVE),
m_remoteKnown(false),
m_endPending(false),
m_ackPending(0),
m_ackTime(0),
m_activity(0),
m_drainSince(0),
m_outputDeadline(0),
m_pingTime(0),
m_pingId(0),
m_pingSubmitDeadline(0),
m_rawDeadline(0)
{
    std::memset(m_local, 0, sizeof(m_local));
    std::memset(m_remote, 0, sizeof(m_remote));
}

void NetSenderLocalPeer::drain(uint64_t now, bool end)
{
    if (m_phase == NET_LOCAL_CLOSED || m_phase == NET_LOCAL_ENDED)
    {
        return;
    }
    if (m_phase == NET_LOCAL_ACTIVE)
    {
        m_drainSince = now;
    }
    m_phase = end ? NET_LOCAL_ENDED : NET_LOCAL_DRAINING;
}

NetSenderLocalState::NetSenderLocalState(NetSenderLocalInbox& inbox) : m_inbox(&inbox), m_listener(nullptr), m_rawListener(nullptr),
    m_options(), m_connectionPools(new NetConnectionPoolConfig()), m_outputPool(new NetBufferPool(NetBufferPoolConfig())), m_peerConfig(new LockFreeHashMapPoolConfig), m_pid(static_cast<int32_t>(CSystem::currentProcessPid())), m_lastPeer(0), m_lastPing(0), m_now(0), m_processCheckAt(0), m_listenerHeartbeat(false), m_started(false), m_stopping(false), m_polling(false)
{
    m_peerConfig->initialCapacity = 128;
    m_peerConfig->maximumCapacity = 8388608 / sizeof(LockFreeHashMapPoolSlot<NetObjectPoolItem<NetSenderLocalPeer>>);
    m_peerConfig->directoryCapacity = 128;
    m_peerConfig->lookupCacheCapacity = 0;
}

NetSenderLocalState::~NetSenderLocalState()
{
    wipePrivateKey();
}

void NetSenderLocalState::wipePrivateKey()
{
    m_options.privateKey = nullptr;
    m_options.privateKeySize = 0;
    if (!m_privateKey.empty())
    {
        NetInterface::wipe(m_privateKey.data(), static_cast<uint32_t>(m_privateKey.size()));
        m_privateKey.clear();
    }
}

int32_t NetSenderLocalState::preparePeers(uint32_t initialPeers)
{
    try
    {
        LockFreeHashMapPoolConfig config = *m_peerConfig;
        // 监听参数只提示预热。先按 64 位比较，仅在上限小于提示时才缩窄。
        if (config.maximumCapacity >= 0 && config.maximumCapacity < static_cast<int64_t>(initialPeers))
        {
            initialPeers = static_cast<uint32_t>(config.maximumCapacity);
        }
        config.initialCapacity = (std::max)(config.initialCapacity, static_cast<size_t>(initialPeers));
        std::unique_ptr<NetObjectPool<NetSenderLocalPeer>> pool(new NetObjectPool<NetSenderLocalPeer>(config));
        if (pool->status() != NI_OK) { return pool->status(); }
        m_peerPool.swap(pool);
        return NI_OK;
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

uint64_t NetSenderLocalState::now()
{
    return NetInterface::monotonicMilliseconds();
}

int32_t NetSenderLocalState::configure(const NetInterfaceTlsOptions& tls,
    NetSenderLocalListener* listener, bool server, uint32_t maximum)
{
    if (m_started || m_stopping || listener == nullptr || tls.server != (server ? 1 : 0) ||
        tls.entropy == nullptr || maximum == 0 || m_pid <= 0)
    {
        return NI_INVALID_ARGUMENT;
    }
    if (m_inbox->active())
    {
        return NI_INVALID_STATE;
    }
    const int32_t capacity = ProcessWork::instance().receivePayloadLimit();
    if (ProcessWork::instance().receiveBufferCount() == 0)
    {
        return NI_INVALID_STATE;
    }
    if (capacity < kNetSenderLocalReceiveBytes - 12)
    {
        return NI_BUFFER_TOO_SMALL;
    }
    const int32_t peersReady = preparePeers(maximum);
    if (peersReady != NI_OK) { return peersReady; }
    m_started = true;
    m_options = tls;
    try
    {
        NetInterfaceConnection validation(tls, NET_INTERFACE_DEFAULT_PAYLOAD_LIMIT + 32,
            *m_connectionPools, m_ciphertext);
        if (validation.status() < 0)
        {
            m_options = NetInterfaceTlsOptions();
            m_started = false;
            return validation.status();
        }
        if (server)
        {
            m_certificate.assign(tls.certificate, tls.certificate + tls.certificateSize);
            m_privateKey.assign(tls.privateKey, tls.privateKey + tls.privateKeySize);
            m_options.certificate = m_certificate.data();
            m_options.privateKey = m_privateKey.data();
            m_options.authority = nullptr;
            m_options.authoritySize = 0;
            m_options.hostname = nullptr;
        }
        else
        {
            m_authority.assign(tls.authority, tls.authority + tls.authoritySize);
            m_hostname = tls.hostname;
            m_options.authority = m_authority.data();
            m_options.hostname = m_hostname.c_str();
            m_options.certificate = m_options.privateKey = nullptr;
            m_options.certificateSize = m_options.privateKeySize = 0;
        }
        m_now = now();
        const int32_t started = m_inbox->start(server);
        if (started != NI_OK)
        {
            wipePrivateKey();
            m_options = NetInterfaceTlsOptions();
            m_started = false;
            return started;
        }
        m_listener = listener;
        return NI_OK;
    }
    catch (...)
    {
        wipePrivateKey();
        m_options = NetInterfaceTlsOptions();
        m_started = false;
        return NI_NO_MEMORY;
    }
}

int32_t NetSenderLocalState::createPeer(int32_t pid, const uint8_t* remote, uint64_t& id)
{
    id = 0;
    if (pid <= 0 || pid == m_pid || m_stopping || !m_started || (m_listener == nullptr && m_rawListener == nullptr) ||
        !m_peerPool || m_lastPeer == UINT64_MAX)
    {
        return NI_INVALID_ARGUMENT;
    }
    try
    {
        NetObjectReference<NetSenderLocalPeer> peer;
        const int32_t allocated = m_peerPool->create(peer);
        if (allocated != NI_OK) { return allocated; }
        peer->m_pid = pid;
        peer->m_activity = peer->m_ackTime = peer->m_pingTime = m_now;
        if (m_options.entropy(m_options.entropyContext, peer->m_local, 16) != 0)
        {
            return NI_INVALID_STATE;
        }
        uint8_t nonzero = 0;
        for (uint32_t index = 0; index < 16; ++index)
        {
            nonzero |= peer->m_local[index];
        }
        if (nonzero == 0)
        {
            return NI_INVALID_STATE;
        }
        if (remote != nullptr)
        {
            std::memcpy(peer->m_remote, remote, 16);
            peer->m_remoteKnown = true;
        }
        if (m_ipcOptions && peer->m_sender.configureOptions(*m_ipcOptions) != NET_SENDER_IPC_ACCEPTED)
        {
            return NI_NO_MEMORY;
        }
        if (m_producers && peer->m_sender.configureProducers(*m_producers) != NET_SENDER_IPC_ACCEPTED)
        {
            return NI_NO_MEMORY;
        }
        const int32_t opened = peer->m_sender.open(pid, m_pid, 16440);
        if (opened != NET_SENDER_IPC_ACCEPTED)
        {
            return opened == NET_SENDER_IPC_TOO_LARGE ? NI_BUFFER_TOO_SMALL :
                opened == NET_SENDER_IPC_NO_MEMORY ? NI_NO_MEMORY :
                opened == NET_SENDER_IPC_RESOURCE ? NI_LIMIT_EXCEEDED : NI_NOT_FOUND;
        }
        if (m_rawListener != nullptr)
        {
            peer->m_rawDecoder.reset(new NetInterfaceTunnel());
        }
        else
        {
            peer->m_connection.reset(new NetInterfaceConnection(m_options, NET_INTERFACE_DEFAULT_PAYLOAD_LIMIT + 32,
                *m_connectionPools, m_ciphertext));
            if (peer->m_connection->status() < 0)
            {
                return peer->m_connection->status();
            }
        }
        const uint64_t next = ++m_lastPeer;
        m_peers.insert(std::make_pair(next, std::move(peer)));
        const int32_t allowed = m_inbox->allowGeneration(m_peers.find(next)->second->m_local, pid, next, remote);
        if (allowed != NI_OK) { m_peers.erase(next); return allowed; }
        id = next;
        // 出站连接在下一轮交付透明就绪回调或生成 TLS 首包，尚无远端输入可唤醒宿主。
        if (remote == nullptr)
        {
            NetExecution::progress();
        }
        return NI_OK;
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

void NetSenderLocalState::accept(NetSenderLocalInput& input)
{
    // 收件箱失败是本地可信通知，不伪造END，也不把一个通道的过载扩大到全箱。
    if (input.m_reason < 0)
    {
        const auto found = m_peers.find(input.m_peer);
        if (found != m_peers.end() && found->second->m_pid == input.m_pid)
        {
            close(input.m_peer, input.m_reason);
        }
        return;
    }
    NetSenderLocalPacketView packet = {};
    if (NetSenderLocalPacket::parse(input.m_bytes.data(), static_cast<uint32_t>(input.m_bytes.size()), packet) != NI_OK)
    {
        return;
    }
    uint64_t id = 0;
    if (input.m_peer != 0)
    {
        const auto found = m_peers.find(input.m_peer);
        if (found == m_peers.end() || found->second->m_pid != input.m_pid ||
            (packet.m_kind == NET_LOCAL_OPEN ? !found->second->m_remoteKnown ||
            !NetSenderLocalPacket::sameGeneration(found->second->m_remote, packet.m_source) :
            !NetSenderLocalPacket::sameGeneration(found->second->m_local, packet.m_target)))
        {
            return;
        }
        NetSenderLocalPeer& peer = *found->second;
        if (peer.m_phase == NET_LOCAL_CLOSED)
        {
            // OPEN 已发布但 close 先于首个反向包。只认本代有效回复的寻址信息，不恢复业务。
            if (peer.m_endPending && packet.m_kind == NET_LOCAL_END &&
                (!peer.m_remoteKnown || NetSenderLocalPacket::sameGeneration(peer.m_remote, packet.m_source)))
            {
                peer.m_endPending = false;
            }
            else if (peer.m_endPending && !peer.m_remoteKnown && m_now - peer.m_drainSince < m_policy.m_drainTimeoutMs &&
                ((packet.m_kind == NET_LOCAL_ACK && peer.m_window.acknowledge(packet.m_packet) == NI_OK) ||
                (packet.m_kind == NET_LOCAL_DATA && packet.m_packet == 1)))
            {
                std::memcpy(peer.m_remote, packet.m_source, sizeof(peer.m_remote));
                peer.m_remoteKnown = true;
            }
            return;
        }
        id = found->first;
    }
    else
    {
        // OPEN尚无本地目标号，只有这条握手路径需要寻找既有远端代次。
        for (const auto& entry : m_peers)
        {
            const NetSenderLocalPeer& peer = *entry.second;
            if (peer.m_pid == input.m_pid && peer.m_phase != NET_LOCAL_CLOSED && peer.m_remoteKnown &&
                NetSenderLocalPacket::sameGeneration(peer.m_remote, packet.m_source))
            {
                id = entry.first;
                break;
            }
        }
    }
    if (id == 0)
    {
        if (m_options.server != 1 || packet.m_kind != NET_LOCAL_OPEN || packet.m_packet != 1)
        {
            return;
        }
        if (createPeer(input.m_pid, packet.m_source, id) != NI_OK)
        {
            return;
        }
    }
    NetSenderLocalPeer& peer = *m_peers.find(id)->second;
    if (!peer.m_remoteKnown)
    {
        std::memcpy(peer.m_remote, packet.m_source, 16);
        peer.m_remoteKnown = true;
    }
    else if (!NetSenderLocalPacket::sameGeneration(peer.m_remote, packet.m_source))
    {
        return;
    }
    if (packet.m_kind == NET_LOCAL_ACK)
    {
        const uint64_t before = peer.m_window.outstanding();
        if (peer.m_phase == NET_LOCAL_ACTIVE && before != 0 && m_now - peer.m_ackTime >= m_policy.m_ackTimeoutMs)
        {
            // 本轮随后仍可接纳有序 END；迟到确认不能刷新活跃连接的既有截止。
            return;
        }
        if (peer.m_window.acknowledge(packet.m_packet) != NI_OK)
        {
            close(id, NI_PROTOCOL_ERROR);
        }
        else if (peer.m_window.outstanding() < before)
        {
            peer.m_ackTime = m_now;
        }
        return;
    }
    if (packet.m_kind == NET_LOCAL_END)
    {
        peer.drain(m_now, true);
        return;
    }
    if (peer.m_phase == NET_LOCAL_ENDED)
    {
        close(id, NI_TRUNCATED);
        return;
    }
    if (packet.m_packet <= peer.m_window.receipt())
    {
        peer.m_ackPending = peer.m_window.receipt();
        return;
    }
    if (peer.m_input.size() == UINT64_MAX || peer.m_window.receipt() > UINT64_MAX - peer.m_input.size() - 1 ||
        packet.m_packet != peer.m_window.receipt() + peer.m_input.size() + 1)
    {
        close(id, NI_PROTOCOL_ERROR);
        return;
    }
    NetSenderLocalChunk chunk;
    chunk.m_packet = packet.m_packet;
    // 输入已从收件箱转移到owner，连同信封一起转交通道，保留正文起点。
    // 避免每个IPC片再次分配和复制密文；后续解码仍只消费正文，不借用临时input。
    chunk.m_offset = static_cast<uint32_t>(packet.m_data - input.m_bytes.data());
    chunk.m_bytes.swap(input.m_bytes);
    try
    {
        peer.m_input.push_back(std::move(chunk));
    }
    catch (...)
    {
        close(id, NI_NO_MEMORY);
    }
}

int32_t NetSenderLocalState::transmit(NetSenderLocalPeer& peer, uint32_t kind,
    uint64_t number, const uint8_t* data, uint32_t size)
{
    NetSenderLocalPacketView packet = {};
    packet.m_kind = kind;
    packet.m_packet = number;
    std::memcpy(packet.m_source, peer.m_local, 16);
    if (peer.m_remoteKnown)
    {
        std::memcpy(packet.m_target, peer.m_remote, 16);
    }
    packet.m_data = data;
    packet.m_size = size;
    uint8_t bytes[16440];
    uint32_t required = 0;
    if (NetSenderLocalPacket::encode(packet, bytes, sizeof(bytes), required) != NI_OK)
    {
        return NET_SENDER_IPC_INVALID;
    }
    if (kind != NET_LOCAL_END && peer.m_outputDeadline != 0 && now() >= peer.m_outputDeadline)
    {
        // 未提交；由本轮 pump 的期限结算关闭，不能把 NI 错误混入 IPC 返回域。
        return NET_SENDER_IPC_BUSY;
    }
    const int32_t sent = peer.m_sender.trySend(bytes, required, NET_SENDER_LOCAL_MESSAGE);
    if (kind != NET_LOCAL_END && NetSenderIpcChannel::retryable(sent))
    {
        // 对端归还 IPC 槽不会唤醒本执行者；OPEN、DATA 和累计 ACK 均尚未发布。
        NetExecution::deadline(1, 0);
    }
    return sent;
}

NetInterfaceConnection* NetSenderLocalState::writableConnection(uint64_t id) const
{
    const auto found = m_peers.find(id);
    if (m_stopping || found == m_peers.end() || !found->second->m_ready ||
        found->second->m_phase != NET_LOCAL_ACTIVE)
    {
        return nullptr;
    }
    return found->second->m_connection.get();
}

void NetSenderLocalState::sendFailure(uint64_t id, NetSenderLocalPeer& peer, int32_t result)
{
    if (result == NET_SENDER_IPC_UNAVAILABLE)
    {
        // 这只证明反向接收入口关闭；本方向先前提交的END仍可能等待原IPC回调。
        peer.drain(now(), false);
    }
    else if (result != NET_SENDER_IPC_ACCEPTED && !NetSenderIpcChannel::retryable(result))
    {
        close(id, NI_INVALID_STATE);
    }
}

void NetSenderLocalState::pump(uint64_t id, NetSenderLocalPeer& peer)
{
    if (peer.m_phase == NET_LOCAL_CLOSED)
    {
        if (peer.m_endPending)
        {
            const uint64_t elapsed = m_now - peer.m_drainSince;
            if (elapsed >= m_policy.m_drainTimeoutMs || peer.m_sender.flushNotifications() < 0)
            {
                peer.m_endPending = false;
            }
            else if (peer.m_remoteKnown)
            {
                peer.m_endPending = NetSenderIpcChannel::retryable(transmit(peer, NET_LOCAL_END, 0, nullptr, 0));
            }
            if (peer.m_endPending)
            {
                // 对端归还 IPC 槽不会唤醒本执行循环；在截止前再次尝试，避免零等待轮询。
                NetExecution::deadline((std::max)(UINT64_C(1), (m_policy.m_drainTimeoutMs - elapsed) / 2), 0);
            }
        }
        return;
    }
    if (peer.m_outputDeadline != 0 && now() >= peer.m_outputDeadline)
    {
        close(id, NI_TIMEOUT);
        return;
    }
    if (peer.m_phase == NET_LOCAL_ACTIVE && peer.m_sender.flushNotifications() < 0)
    {
        peer.drain(now(), false);
    }
    if (peer.m_phase != NET_LOCAL_ACTIVE && expireDrain(id, peer, now()))
    {
        return;
    }
    if (m_rawListener != nullptr)
    {
        pumpRaw(id, peer);
    }
    else
    {
        pumpTls(id, peer);
    }
    checkTransportDeadline(id, peer, now());
}

void NetSenderLocalState::checkTransportDeadline(uint64_t id, NetSenderLocalPeer& peer, uint64_t current)
{
    if (peer.m_phase == NET_LOCAL_CLOSED || m_stopping)
    {
        return;
    }
    if (peer.m_outputDeadline != 0)
    {
        if (current >= peer.m_outputDeadline)
        {
            close(id, NI_TIMEOUT);
            return;
        }
        NetExecution::deadline(peer.m_outputDeadline, current);
    }
    // 排空期间只允许在原期限内交付完整前缀；END不被反向失败或未回ACK覆盖。
    if (peer.m_phase != NET_LOCAL_ACTIVE)
    {
        NetExecution::deadline(m_policy.m_drainTimeoutMs, current - peer.m_drainSince);
        expireDrain(id, peer, current);
    }
    else if (peer.m_window.outstanding() != 0)
    {
        NetExecution::deadline(m_policy.m_ackTimeoutMs, current - peer.m_ackTime);
        if (current - peer.m_ackTime >= m_policy.m_ackTimeoutMs)
        {
            close(id, NI_TIMEOUT);
        }
    }
    else if (peer.m_window.next() == 0)
    {
        // 末包已累计确认，本代不能再分配 DATA 编号。显式收尾以释放尚未发布的输出。
        close(id, NI_LIMIT_EXCEEDED);
    }
}

bool NetSenderLocalState::expireDrain(uint64_t id, NetSenderLocalPeer& peer, uint64_t current)
{
    if ((peer.m_phase == NET_LOCAL_DRAINING || peer.m_phase == NET_LOCAL_ENDED) &&
        current - peer.m_drainSince >= m_policy.m_drainTimeoutMs)
    {
        close(id, peer.m_phase == NET_LOCAL_ENDED ? NI_TIMEOUT : NI_TRUNCATED);
        return true;
    }
    return false;
}

bool NetSenderLocalState::expireHeartbeat(uint64_t id, NetSenderLocalPeer& peer, uint64_t current)
{
    // 进入排空的代次仍按顺序交付前缀；活跃代次的迟到帧不能延长已经到期的心跳。
    if (!m_listenerHeartbeat && peer.m_phase == NET_LOCAL_ACTIVE && peer.m_ready && !m_stopping &&
        (current - peer.m_activity >= m_policy.m_idleTimeoutMs ||
        (peer.m_pingId != 0 && current - peer.m_pingTime >= m_policy.m_pongTimeoutMs)))
    {
        close(id, NI_TIMEOUT);
        return true;
    }
    return false;
}

void NetSenderLocalState::pumpTls(uint64_t id, NetSenderLocalPeer& peer)
{
    if (expireHeartbeat(id, peer, now()))
    {
        return;
    }
    uint32_t outputBudget = m_policy.m_outputBytes;
    for (uint32_t step = 0; step < m_policy.m_peerSteps && peer.m_phase != NET_LOCAL_CLOSED && !m_stopping; ++step)
    {
        bool moved = false;
        bool blocked = false;
        if (!peer.m_input.empty())
        {
            NetSenderLocalChunk& chunk = peer.m_input.front();
            uint32_t used = 0;
            const int32_t fed = peer.m_connection->feed(chunk.m_bytes.data() + chunk.m_offset,
                static_cast<uint32_t>(chunk.m_bytes.size()) - chunk.m_offset, used);
            if (fed < 0)
            {
                close(id, fed);
                break;
            }
            chunk.m_offset += used;
            moved = used != 0;
            if (chunk.m_offset == chunk.m_bytes.size())
            {
                if (peer.m_window.received(chunk.m_packet) != NI_OK)
                {
                    close(id, NI_PROTOCOL_ERROR);
                    break;
                }
                peer.m_ackPending = peer.m_window.receipt();
                peer.m_input.pop_front();
            }
        }
        if (peer.m_phase == NET_LOCAL_ENDED && peer.m_input.empty())
        {
            peer.m_connection->finishInput();
        }
        const int32_t state = peer.m_connection->progress(now());
        if (state < 0 || state == NET_INTERFACE_TLS_CLOSED)
        {
            close(id, state < 0 ? state : NI_OK);
            break;
        }
        if (state == NET_INTERFACE_TLS_READY)
        {
            if (peer.m_phase != NET_LOCAL_ACTIVE && expireDrain(id, peer, now()))
            {
                return;
            }
            if (!peer.m_ready)
            {
                peer.m_ready = true;
                peer.m_activity = peer.m_pingTime = now();
                m_listener->onLocalReady(id, peer.m_pid);
                moved = true;
            }
            if (peer.m_phase == NET_LOCAL_CLOSED || m_stopping)
            {
                break;
            }
            NetInterfaceFrame frame = {};
            if (peer.m_connection->peek(frame) == NI_READY)
            {
                // 解码和前一回调都可能跨截止。已接纳帧的活动时刻取回调入口。
                const uint64_t admitted = now();
                if (expireDrain(id, peer, admitted) || expireHeartbeat(id, peer, admitted))
                {
                    return;
                }
                bool consume = true;
                if (!m_listenerHeartbeat && (frame.m_kind == NI_PING || frame.m_kind == NI_PONG))
                {
                    NetInterfaceFrame reply = {};
                    const int32_t control = NetInterfaceRpc::control(frame, reply);
                    if (control < 0 || (frame.m_kind == NI_PONG && frame.m_requestId != peer.m_pingId))
                    {
                        close(id, NI_PROTOCOL_ERROR);
                        break;
                    }
                    if (control == NI_READY && peer.m_phase == NET_LOCAL_ACTIVE)
                    {
                        const int32_t sent = peer.m_connection->send(reply);
                        if (sent == NI_LIMIT_EXCEEDED)
                        {
                            // 保留当前 PING；本轮仍把占用容量的密文交给 IPC。
                            consume = false;
                            NetExecution::deadline(1, 0);
                        }
                        else if (sent != NI_OK)
                        {
                            close(id, sent);
                            break;
                        }
                    }
                    if (frame.m_kind == NI_PONG)
                    {
                        peer.m_pingId = 0;
                    }
                }
                else
                {
                    consume = m_listener->onLocalFrame(id, frame);
                }
                if (consume)
                {
                    peer.m_connection->consume();
                    peer.m_activity = admitted;
                    moved = true;
                }
                else
                {
                    blocked = true;
                }
            }
        }
        if (peer.m_phase == NET_LOCAL_CLOSED || m_stopping)
        {
            break;
        }
        if (peer.m_ackPending != 0 && peer.m_remoteKnown && peer.m_phase == NET_LOCAL_ACTIVE)
        {
            const int32_t sent = transmit(peer, NET_LOCAL_ACK, peer.m_ackPending, nullptr, 0);
            if (sent == NET_SENDER_IPC_ACCEPTED)
            {
                peer.m_ackPending = 0;
                moved = true;
            }
            else if (!NetSenderIpcChannel::retryable(sent))
            {
                sendFailure(id, peer, sent);
                break;
            }
        }
        const uint64_t next = peer.m_window.next();
        const uint8_t* output = nullptr;
        uint32_t size = 0;
        peer.m_connection->peekOutput(output, size);
        size = (std::min)((std::min)(size, 16384U), outputBudget);
        if (next != 0 && size != 0 && peer.m_phase == NET_LOCAL_ACTIVE)
        {
            const int32_t sent = transmit(peer, peer.m_remoteKnown ? NET_LOCAL_DATA : NET_LOCAL_OPEN, next, output, size);
            if (sent == NET_SENDER_IPC_ACCEPTED)
            {
                if (peer.m_window.outstanding() == 0)
                {
                    peer.m_ackTime = now();
                }
                peer.m_window.published(next);
                peer.m_connection->consumeOutput(size);
                outputBudget -= size;
                moved = true;
            }
            else if (!NetSenderIpcChannel::retryable(sent))
            {
                sendFailure(id, peer, sent);
                break;
            }
        }
        if (blocked || !moved || outputBudget == 0)
        {
            break;
        }
    }
    if (!m_listenerHeartbeat && peer.m_phase == NET_LOCAL_ACTIVE && peer.m_ready && !m_stopping)
    {
        uint64_t current = now();
        if (expireHeartbeat(id, peer, current))
        {
            return;
        }
        if (peer.m_pingId == 0 && current - peer.m_pingTime >= m_policy.m_pingIntervalMs)
        {
            if (peer.m_pingSubmitDeadline && current >= peer.m_pingSubmitDeadline)
            {
                close(id, NI_TIMEOUT);
                return;
            }
            if (m_lastPing == UINT64_MAX)
            {
                close(id, NI_LIMIT_EXCEEDED);
                return;
            }
            NetInterfaceFrame ping = {};
            ping.m_kind = NI_PING;
            ping.m_requestId = m_lastPing + 1;
            const int32_t sent = peer.m_connection->send(ping);
            if (sent == NI_LIMIT_EXCEEDED)
            {
                if (peer.m_pingSubmitDeadline == 0)
                {
                    const uint64_t refused = now();
                    peer.m_pingSubmitDeadline = refused > UINT64_MAX - m_policy.m_backpressureMs ?
                        UINT64_MAX : refused + m_policy.m_backpressureMs;
                }
                NetExecution::deadline(1, 0);
                return;
            }
            if (sent != NI_OK)
            {
                close(id, sent);
                return;
            }
            peer.m_pingSubmitDeadline = 0;
            m_lastPing = ping.m_requestId;
            current = now();
            peer.m_pingTime = current;
            peer.m_pingId = ping.m_requestId;
        }
        NetExecution::deadline(m_policy.m_idleTimeoutMs, current - peer.m_activity);
        NetExecution::deadline(peer.m_pingId == 0 ? m_policy.m_pingIntervalMs : m_policy.m_pongTimeoutMs,
            current - peer.m_pingTime);
    }
}

bool NetSenderLocalState::close(uint64_t id, int32_t reason)
{
    const auto found = m_peers.find(id);
    if (found == m_peers.end() || found->second->m_phase == NET_LOCAL_CLOSED)
    {
        return false;
    }
    NetSenderLocalPeer& peer = *found->second;
    const bool notify = peer.m_phase == NET_LOCAL_ACTIVE && (peer.m_remoteKnown || peer.m_window.outstanding() != 0);
    peer.m_phase = NET_LOCAL_CLOSED;
    peer.m_reason = reason;
    if (notify)
    {
        // 只有确认未提交的临时状态才保留发送器；已发布的 END 绝不重复。
        const bool pending = !peer.m_remoteKnown || NetSenderIpcChannel::retryable(transmit(peer, NET_LOCAL_END, 0, nullptr, 0));
        peer.m_endPending = !m_stopping && pending;
        if (peer.m_endPending)
        {
            peer.m_drainSince = now();
            NetExecution::deadline((std::max)(1U, m_policy.m_drainTimeoutMs / 2), 0);
        }
    }
    return !peer.m_endPending;
}

void NetSenderLocalState::collect()
{
    // 先移除再回调。回调可能停止所有通道，这时回到表头收敛先前跳过的活动项。
    for (auto entry = m_peers.begin(); entry != m_peers.end();)
    {
        if (entry->second->m_phase != NET_LOCAL_CLOSED || entry->second->m_endPending)
        {
            ++entry;
            continue;
        }
        const bool stopping = m_stopping;
        const uint64_t id = entry->first;
        const int32_t reason = entry->second->m_reason;
        m_inbox->removeGeneration(entry->second->m_local);
        entry = m_peers.erase(entry);
        try
        {
            if (m_rawListener != nullptr)
            {
                m_rawListener->onRawLocalClosed(id, reason);
            }
            else
            {
                m_listener->onLocalClosed(id, reason);
            }
        }
        catch (...)
        {
            // 已经移除本代资源；业务回调异常不得触发重复终态。
        }
        if (!stopping && m_stopping)
        {
            entry = m_peers.begin();
        }
    }
    // 回调内可请求停止；最后一个关闭回调返回后再清除监听身份。
    if (m_stopping)
    {
        wipePrivateKey();
    }
}

bool NetSenderLocalState::poll()
{
    if (m_polling || !m_started || m_stopping || (m_listener == nullptr && m_rawListener == nullptr))
    {
        return m_started && !m_stopping && (m_listener != nullptr || m_rawListener != nullptr);
    }
    m_polling = true;
    try
    {
        for (uint32_t index = 0; index < m_policy.m_inputBudget; ++index)
        {
            NetSenderLocalInput input;
            const int32_t received = m_inbox->take(input);
            if (received < 0)
            {
                shutdown();
                break;
            }
            if (received != NI_READY)
            {
                break;
            }
            m_now = now();
            accept(input);
        }
        m_now = now();
        if (m_now - m_processCheckAt >= m_policy.m_processCheckMs)
        {
            m_processCheckAt = m_now;
            for (const auto& entry : m_peers)
            {
                if (entry.second->m_phase == NET_LOCAL_ACTIVE &&
                    CSystem::processDefinitelyExited(static_cast<uint32_t>(entry.second->m_pid)))
                {
                    entry.second->drain(now(), false);
                }
            }
        }
        if (!m_peers.empty() && !m_stopping)
        {
            NetExecution::deadline(m_policy.m_processCheckMs, now() - m_processCheckAt);
        }
        for (const auto& entry : m_peers)
        {
            try
            {
                m_now = now();
                pump(entry.first, *entry.second);
            }
            catch (...)
            {
                close(entry.first, NI_INVALID_STATE);
            }
        }
    }
    catch (...)
    {
        shutdown();
    }
    collect();
    m_polling = false;
    return m_started && !m_stopping;
}

void NetSenderLocalState::shutdown()
{
    if (m_started && !m_stopping)
    {
        m_inbox->stop();
    }
    m_stopping = true;
    for (const auto& entry : m_peers)
    {
        if (entry.second->m_endPending)
        {
            // 显式停止或析构后没有下一轮 poll，最后尝试一次便释放。
            if (entry.second->m_remoteKnown)
            {
                transmit(*entry.second, NET_LOCAL_END, 0, nullptr, 0);
            }
            entry.second->m_endPending = false;
        }
        else
        {
            close(entry.first, NI_CANCELLED);
        }
    }
    if (!m_polling)
    {
        m_polling = true;
        collect();
        m_polling = false;
    }
}