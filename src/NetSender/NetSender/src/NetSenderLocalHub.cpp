#include "NetSenderMacro.h"
#include "NetSenderLocalHub.h"
#include "NetSenderLocalPacket.h"
#include "CSystem/CSystemAPI.h"

/** CAS竞争时定期让出CPU，不把瞬时竞争变成生命周期失败
@param [in,out] retries 当前调用的失败次数
*/
static void NetLocalHubContention(uint32_t& retries)
{
    if (++retries == 64)
    {
        retries = 0;
        CSystem::Sleep(0);
    }
}

NetSenderLocalHubSlot::NetSenderLocalHubSlot() :
m_box(nullptr),
m_next(nullptr),
m_storage(nullptr),
m_readers(0xc0000000U)
{

}

bool NetSenderLocalHubSlot::acquire()
{
    uint32_t state = m_readers.load(std::memory_order_acquire);
    uint32_t retries = 0;
    while (state < 0x3fffffffU)
    {
        if (m_readers.compare_exchange_weak(state, state + 1, std::memory_order_acquire, std::memory_order_acquire))
        {
            return true;
        }
        NetLocalHubContention(retries);
    }
    return false;
}

void NetSenderLocalHubSlot::release()
{
    m_readers.fetch_sub(1, std::memory_order_release);
}

/** 默认只预热128个实际借用槽，最大存储按8MiB槽大小计算
@return 可由初始化配置替换的底层池参数
*/
static LockFreeHashMapPoolConfig NetLocalHubPool()
{
    LockFreeHashMapPoolConfig result;
    const bool lowMemory = NetSenderDesktopBackend::processWork().lowMemoryMode();
    result.initialCapacity = lowMemory ? 8 : 128;
    const size_t poolBytes = (lowMemory ? 2 : 8) * 1024 * 1024;
    result.maximumCapacity = poolBytes / sizeof(LockFreeHashMapPoolSlot<NetObjectPoolItem<NetSenderLocalHubSlot>>);
    result.directoryCapacity = 128;
    result.lookupCacheCapacity = 0;
    return result;
}

NetSenderLocalHub::NetSenderLocalHub() :
m_first(nullptr), m_ownership(NET_LOCAL_HUB_IDLE)
{

}

NetSenderLocalHub::~NetSenderLocalHub()
{
    NetSenderLocalHubSlot* slot = m_first.load();
    while (slot != nullptr)
    {
        NetSenderLocalHubSlot* next = slot->m_next;
        m_slots->release(slot->m_storage);
        slot = next;
    }
}

int32_t NetSenderLocalHub::configureReceiver(const NetSenderReceiverConfig& config)
{
    const uint64_t stage = m_ownership.load();
    if (stage != NET_LOCAL_HUB_IDLE && stage != NET_LOCAL_HUB_REGISTERED)
    {
        return NI_INVALID_STATE;
    }
    const int64_t maximum = static_cast<int64_t>(config.m_initial) +
        static_cast<int64_t>(config.m_increment) * config.m_rounds;
    if (config.m_bytes < kNetSenderLocalReceiveBytes || config.m_bytes == INT32_MAX ||
        config.m_initial < 1 || config.m_initial > 0xffffff || config.m_threshold < 0 ||
        config.m_increment < 0 || config.m_idleSeconds < 0 || config.m_rounds < -1 ||
        (config.m_increment == 0) != (config.m_rounds == 0) || maximum > 0xffffff)
    {
        return NI_INVALID_ARGUMENT;
    }
    uint64_t expected = stage;
    if (!m_ownership.compare_exchange_strong(expected, NET_LOCAL_HUB_STARTING))
    {
        return NI_INVALID_STATE;
    }
    m_receiver = config;
    m_ownership.store(stage);
    return NI_OK;
}

/** 在 Hub 独占启动期间缩减本代预算，保留宿主的接收块大小及增长上限。
@param [in,out] receiver 调整成功后使用的接收参数
@return NI_OK 或静止期配置错误
*/
static int32_t NetLocalClientMemory(NetSenderReceiverConfig& receiver)
try
{
    ProcessWork& work = ProcessWork::instance();
    if (!work.lowMemoryMode())
    {
        if (!ProcessWorkMemory::needsLowMemory(ProcessWorkMemory::Role::Client)) { return NI_OK; }
        if (!work.configureLowMemory()) { return NI_INVALID_STATE; }
    }
    receiver.useLowMemory();
    return NI_OK;
}
catch (...)
{
    return NI_NO_MEMORY;
}

int32_t NetSenderLocalHub::configureClientMemory()
{
    uint64_t stage = m_ownership.load();
    const uint64_t phase = stage & 7;
    if (phase == NET_LOCAL_HUB_MANAGED || phase == NET_LOCAL_HUB_EXTERNAL) { return NI_OK; }
    if ((stage != NET_LOCAL_HUB_IDLE && stage != NET_LOCAL_HUB_REGISTERED) ||
        !m_ownership.compare_exchange_strong(stage, NET_LOCAL_HUB_STARTING)) { return NI_INVALID_STATE; }
    const int32_t result = NetLocalClientMemory(m_receiver);
    m_ownership.store(stage);
    return result;
}

int32_t NetSenderLocalHub::configurePool(const LockFreeHashMapPoolConfig& config)
{
    uint64_t expected = NET_LOCAL_HUB_IDLE;
    if (!m_ownership.compare_exchange_strong(expected, NET_LOCAL_HUB_STARTING))
    {
        return NI_INVALID_STATE;
    }
    const int32_t result = replacePool(config);
    m_ownership.store(NET_LOCAL_HUB_IDLE);
    return result;
}

int32_t NetSenderLocalHub::replacePool(const LockFreeHashMapPoolConfig& config)
{
    try
    {
        std::unique_ptr<NetObjectPool<NetSenderLocalHubSlot>> prepared(new NetObjectPool<NetSenderLocalHubSlot>(config));
        if (prepared->status() != NI_OK) { return prepared->status(); }
        NetSenderLocalHubSlot* slot = m_first.exchange(nullptr);
        while (slot != nullptr)
        {
            NetSenderLocalHubSlot* next = slot->m_next;
            m_slots->release(slot->m_storage);
            slot = next;
        }
        m_slots.swap(prepared);
        return NI_OK;
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

NetSenderLocalHub& NetSenderLocalHub::instance()
{
    static NetSenderLocalHub s_hub;
    return s_hub;
}

int32_t NetSenderLocalHub::attach(NetSenderLocalInbox* inbox)
{
    if (inbox == nullptr) { return NI_INVALID_ARGUMENT; }
    // 同一个箱的生命周期仍由其owner串行，不同箱可并行。
    for (NetSenderLocalHubSlot* slot = m_first.load(); slot != nullptr; slot = slot->m_next)
    {
        if (slot->m_box.load() == inbox) { return NI_OK; }
    }
    uint64_t state = m_ownership.load();
    uint32_t retries = 0;
    for (;;)
    {
        const uint64_t phase = state & 7;
        if ((phase != NET_LOCAL_HUB_MANAGED && phase != NET_LOCAL_HUB_EXTERNAL) || ((state >> 3) & 0x1fffffffU) == 0)
        {
            return NI_INVALID_STATE;
        }
        if ((state >> 32) == UINT32_MAX) { return NI_LIMIT_EXCEEDED; }
        if (m_ownership.compare_exchange_weak(state, state + (UINT64_C(1) << 32))) { break; }
        NetLocalHubContention(retries);
    }
    for (NetSenderLocalHubSlot* slot = m_first.load(); slot != nullptr; slot = slot->m_next)
    {
        uint32_t empty = 0xc0000000U;
        if (slot->m_readers.compare_exchange_strong(empty, 0x40000000U))
        {
            slot->m_box.store(inbox, std::memory_order_relaxed);
            slot->m_readers.store(0, std::memory_order_release);
            return NI_OK;
        }
    }
    NetObjectReference<NetSenderLocalHubSlot> allocated;
    const int32_t result = m_slots->create(allocated);
    if (result == NI_OK)
    {
        allocated->m_storage = allocated.storage();
        allocated->m_box.store(inbox);
        allocated->m_readers.store(0);
        NetSenderLocalHubSlot* first = m_first.load();
        retries = 0;
        do
        {
            allocated->m_next = first;
            if (m_first.compare_exchange_weak(first, allocated.get(), std::memory_order_release, std::memory_order_relaxed))
            {
                allocated.release();
                return NI_OK;
            }
            NetLocalHubContention(retries);
        } while (true);
    }
    m_ownership.fetch_sub(UINT64_C(1) << 32);
    stopUnused();
    return result;
}

void NetSenderLocalHub::detach(NetSenderLocalInbox* inbox)
{
    if (inbox != nullptr)
    {
        for (NetSenderLocalHubSlot* current = m_first.load(); current != nullptr; current = current->m_next)
        {
            NetSenderLocalHubSlot& slot = *current;
            if (slot.m_box.load() != inbox)
            {
                continue;
            }
            slot.m_readers.fetch_or(0x80000000U, std::memory_order_acq_rel);
            while (slot.m_readers.load(std::memory_order_acquire) != 0x80000000U)
            {
                // 回收只能等已经取得的借用；从该箱自身回调调用detach仍属非法生命周期重入。
                CSystem::Sleep(1);
            }
            slot.m_box.store(nullptr);
            slot.m_readers.store(0xc0000000U, std::memory_order_release);
            m_ownership.fetch_sub(UINT64_C(1) << 32);
            break;
        }
    }
    stopUnused();
}

/** 在启动事务或有效租约保护下检查本进程接收器的实际单包上限
@return NI_OK、NI_INVALID_STATE 未就绪或 NI_BUFFER_TOO_SMALL 放不下最大 NIP2 包
*/
static int32_t NetLocalReceiverStatus()
{
    try
    {
        ProcessWork& work = ProcessWork::instance();
        if (work.receiveBufferCount() == 0)
        {
            return NI_INVALID_STATE;
        }
        return work.receivePayloadLimit() < kNetSenderLocalReceiveBytes - 12 ? NI_BUFFER_TOO_SMALL : NI_OK;
    }
    catch (...)
    {
        return NI_INVALID_STATE;
    }
}

int32_t NetSenderLocalHub::prepare(bool external, bool useMemoryProfile)
{
    uint64_t state = m_ownership.load();
    uint32_t retries = 0;
    bool registered = false;
    for (;;)
    {
        const uint64_t phase = state & 7;
        if (state == NET_LOCAL_HUB_STOP_RETRY)
        {
            if (!m_ownership.compare_exchange_strong(state, NET_LOCAL_HUB_STOPPING))
            {
                continue;
            }
            if (!stopManaged())
            {
                return NI_INVALID_STATE;
            }
            state = m_ownership.load();
            continue;
        }
        if (external && phase == NET_LOCAL_HUB_EXTERNAL)
        {
            return NI_OK;
        }
        if (!external && (phase == NET_LOCAL_HUB_MANAGED || phase == NET_LOCAL_HUB_EXTERNAL))
        {
            if (((state >> 3) & 0x1fffffffU) == 0x1fffffffU)
            {
                return NI_LIMIT_EXCEEDED;
            }
            if (m_ownership.compare_exchange_weak(state, state + 8))
            {
                // 先取得租约再读接收器，防止最后release并发uninit期间读取其配置。
                const int32_t checked = NetLocalReceiverStatus();
                if (checked != NI_OK)
                {
                    release();
                }
                return checked;
            }
            NetLocalHubContention(retries);
            continue;
        }
        if (state != NET_LOCAL_HUB_IDLE && state != NET_LOCAL_HUB_REGISTERED)
        {
            return NI_INVALID_STATE;
        }
        registered = state == NET_LOCAL_HUB_REGISTERED;
        if (m_ownership.compare_exchange_weak(state, NET_LOCAL_HUB_STARTING))
        {
            break;
        }
        NetLocalHubContention(retries);
    }
    NetSenderReceiverConfig receiver = m_receiver;
    if (useMemoryProfile)
    {
        const int32_t status = NetLocalClientMemory(receiver);
        if (status != NI_OK)
        {
            m_ownership.store(state);
            return status;
        }
    }
    if (!m_slots)
    {
        const int32_t prepared = replacePool(NetLocalHubPool());
        if (prepared != NI_OK)
        {
            m_ownership.store(state);
            return prepared;
        }
    }
    int32_t result = NI_INVALID_STATE;
    bool managedStart = false;
    try
    {
        if (ProcessWork::instance().receiveBufferCount() == 0)
        {
            if (!registered)
            {
                registered = ProcessWork::instance().addProcessReceiveCallback(this);
            }
            if (!registered)
            {
                result = NI_NO_MEMORY;
            }
            else if (external)
            {
                result = NI_OK;
            }
            else
            {
                managedStart = true;
                if (ProcessWork::instance().initReceive(receiver.m_bytes, receiver.m_initial,
                    receiver.m_threshold, receiver.m_increment, receiver.m_idleSeconds, receiver.m_rounds))
                {
                    result = NetLocalReceiverStatus();
                }
            }
        }
    }
    catch (...)
    {
        result = NI_NO_MEMORY;
    }
    if (managedStart && result != NI_OK)
    {
        // 自管初始化即使失败也可能仍持有接收区和线程，由同一归属负责延后回收。
        m_ownership.store(NET_LOCAL_HUB_STOPPING);
        stopManaged();
        return result;
    }
    // STARTING期间其他调用立即拒绝；只有本事务可以发布启动结果。
    m_ownership.store(result == NI_OK ? (external ? NET_LOCAL_HUB_EXTERNAL : NET_LOCAL_HUB_MANAGED + 8) :
        (registered ? NET_LOCAL_HUB_REGISTERED : NET_LOCAL_HUB_IDLE));
    return result;
}

int32_t NetSenderLocalHub::acquire(bool useMemoryProfile)
{
    return prepare(false, useMemoryProfile);
}

int32_t NetSenderLocalHub::prepareExternal()
{
    return prepare(true, false);
}

int32_t NetSenderLocalHub::externalStopped()
{
    uint64_t state = NET_LOCAL_HUB_EXTERNAL;
    if (!m_ownership.compare_exchange_strong(state, NET_LOCAL_HUB_STOPPING))
    {
        return NI_INVALID_STATE;
    }
    const bool stopped = ProcessWork::instance().receiveBufferCount() == 0;
    m_ownership.store(stopped ? NET_LOCAL_HUB_IDLE : NET_LOCAL_HUB_EXTERNAL);
    return stopped ? NI_OK : NI_INVALID_STATE;
}

void NetSenderLocalHub::release()
{
    uint64_t state = m_ownership.load();
    uint32_t retries = 0;
    while (((state >> 3) & 0x1fffffffU) != 0)
    {
        if (m_ownership.compare_exchange_weak(state, state - 8))
        {
            break;
        }
        NetLocalHubContention(retries);
    }
    stopUnused();
}

int32_t NetSenderLocalHub::pollCleanup()
{
    uint64_t state = m_ownership.load();
    if (state == NET_LOCAL_HUB_REGISTERED)
    {
        if (!m_ownership.compare_exchange_strong(state, NET_LOCAL_HUB_STOPPING)) { return NI_READY; }
        if (ProcessWork::instance().receiveBufferCount() != 0)
        {
            m_ownership.store(NET_LOCAL_HUB_REGISTERED);
            return NI_READY;
        }
        return stopManaged() ? NI_OK : NI_READY;
    }
    if (state == NET_LOCAL_HUB_STOP_RETRY || state == NET_LOCAL_HUB_MANAGED)
    {
        stopUnused();
        state = m_ownership.load();
    }
    return state == NET_LOCAL_HUB_STOP_RETRY || state == NET_LOCAL_HUB_STOPPING ? NI_READY : NI_OK;
}

void NetSenderLocalHub::stopUnused()
{
    uint64_t state = m_ownership.load();
    if (state != NET_LOCAL_HUB_MANAGED && state != NET_LOCAL_HUB_STOP_RETRY)
    {
        return;
    }
    if (!m_ownership.compare_exchange_strong(state, NET_LOCAL_HUB_STOPPING))
    {
        return;
    }
    stopManaged();
}

bool NetSenderLocalHub::stopManaged()
{
    bool stopped = false;
    try
    {
        stopped = ProcessWork::instance().uninitReceiveCallback(this);
    }
    catch (...)
    {
        // 保留接收器归属，交给后续生命周期调用重试。
    }
    m_ownership.store(stopped ? NET_LOCAL_HUB_IDLE : NET_LOCAL_HUB_STOP_RETRY);
    return stopped;
}

void NetSenderLocalHub::receive(int32_t sendPid, const char* bytes, int32_t size, MessageType type)
{
    if (static_cast<int32_t>(type) != NET_SENDER_LOCAL_MESSAGE || sendPid <= 0 || bytes == nullptr || size < 56 || size > 16440)
    {
        return;
    }
    for (NetSenderLocalHubSlot* current = m_first.load(); current != nullptr; current = current->m_next)
    {
        NetSenderLocalHubSlot& slot = *current;
        if (!slot.acquire())
        {
            continue;
        }
        try
        {
            slot.m_box.load(std::memory_order_relaxed)->receive(sendPid, bytes, size, type);
        }
        catch (...)
        {
            // 一个箱的错误不影响其他箱；无论成功失败都归还本次借用。
        }
        slot.release();
    }
}