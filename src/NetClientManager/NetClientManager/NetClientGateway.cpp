#include "NetClientGateway.h"
#include "CSystem/CSystemAPI.h"
#include <cstring>
#include <algorithm>

NetClientGatewayPeer::NetClientGatewayPeer(uint64_t deadline) :
m_deadline(deadline),
m_highest(0),
m_capabilities(0),
m_chunk(0),
m_ready(false),
m_closing(false),
m_closeReason(NI_OK)
{

}

NetClientGatewayFile::NetClientGatewayFile(uint64_t peer, uint32_t product, const NetInterfaceFileInfo& info) :
m_peer(peer),
m_product(product),
m_info(info)
{

}

NetClientGatewayFile::~NetClientGatewayFile()
{
    NetInterface::wipe(reinterpret_cast<uint8_t*>(&m_info), sizeof(m_info));
}

NetClientGatewayRequest::NetClientGatewayRequest() :
m_local(), m_peer(0), m_size(0), m_sent(false)
{

}

NetClientGatewayRequest::~NetClientGatewayRequest()
{
    NetInterface::wipe(m_body.data(), m_size);
}

NetClientSessionConfig NetClientGateway::sessionPools(const LockFreeHashMapPoolConfig& records, const NetBufferPoolConfig& bodies)
{
    NetClientSessionConfig config;
    config.m_bodies = bodies;
    config.m_peers = records;
    config.m_requests = records;
    config.m_files = records;
    config.m_cancels = records;
    config.m_products = records;
    config.m_fileCancels = records;
    return config;
}

NetClientGateway::NetClientGateway(const LockFreeHashMapPoolConfig& records, const NetBufferPoolConfig& bodies) :
NetClientGateway(sessionPools(records, bodies))
{

}

NetClientGateway::NetClientGateway(const NetClientSessionConfig& config, const NetWorkHostPools* common) :
m_config(config),
m_commonHostPools(common),
m_local(m_inbox),
m_bodies(config.m_bodies),
m_peerPool(config.m_peers),
m_requestPool(config.m_requests),
m_filePool(config.m_files),
m_cancelPool(config.m_cancels),
m_productPool(config.m_products),
m_fileCancelPool(config.m_fileCancels),
m_submittedThrough(0),
m_retry(0),
m_retryableDial(false),
m_remoteFailure(NI_OK),
m_remoteLimit(0),
m_remoteChunk(0),
m_receiving(false),
m_started(false),
m_stopping(false)
{
    std::memset(&m_options, 0, sizeof(m_options));
}

NetClientGateway::~NetClientGateway()
{
    shutdown();
    while (m_receiving)
    {
        // 回调仍借用收件箱时不能析构；只在退出路径等待临时登记额度恢复。
        CSystem::Sleep(1);
        shutdown();
    }
}

int32_t NetClientGateway::Entropy(void* context, uint8_t* output, uint32_t size)
{
    (void)context;
    return NetTransport::randomBytes(output, size) == NI_OK ? 0 : -1;
}

uint64_t NetClientGateway::Now()
{
    return NetInterface::monotonicMilliseconds();
}

int32_t NetClientGateway::init(const NetInterfaceTlsOptions& localTls, const NetWorkClientOptions& remote)
{
    if (m_started || m_stopping || remote.structSize != sizeof(remote) || remote.version != 1 || remote.platform != 1 ||
        remote.address == nullptr || remote.tls.hostname == nullptr || remote.tls.authority == nullptr || remote.tls.authoritySize == 0 ||
        remote.tls.authoritySize > 131072 || remote.tls.server != 0 || localTls.server != 1)
    {
        return NI_INVALID_ARGUMENT;
    }
    try
    {
        m_options = remote;
        m_address = remote.address;
        m_hostname = remote.tls.hostname;
        m_authority.assign(remote.tls.authority, remote.tls.authority + remote.tls.authoritySize);
        m_options.address = m_address.c_str();
        m_options.tls.hostname = m_hostname.c_str();
        m_options.tls.authority = m_authority.data();
        m_options.tls.entropy = &Entropy;
        m_options.tls.entropyContext = nullptr;
        auto tls = localTls;
        tls.entropy = &Entropy;
        tls.entropyContext = nullptr;
        ProcessWork& work = NetSenderDesktopBackend::processWork();
        if (!work.canStartExclusiveReceive())
        {
            return NI_INVALID_STATE;
        }
        const int32_t pools[] = {m_bodies.status(), m_peerPool.status(), m_requestPool.status(), m_filePool.status(),
            m_cancelPool.status(), m_productPool.status(), m_fileCancelPool.status()};
        for (const int32_t status : pools)
        {
            if (status != NI_OK)
            {
                return status;
            }
        }
        if (m_config.m_configureSession)
        {
            const int32_t status = m_config.m_configureSession(m_remote);
            if (status != NI_OK)
            {
                return status < 0 ? status : NI_INVALID_STATE;
            }
        }
        if (m_config.m_local.m_configure)
        {
            const int32_t status = m_config.m_local.m_configure(m_inbox, m_local);
            if (status != NI_OK)
            {
                return status < 0 ? status : NI_INVALID_STATE;
            }
        }
        if ((m_config.m_configureSession || m_config.m_local.m_configure) && !work.canStartExclusiveReceive())
        {
            return NI_INVALID_STATE;
        }
        if (!work.addProcessReceiveCallback(&m_inbox))
        {
            return NI_NO_MEMORY;
        }
        if (!m_config.m_local.startReceiver())
        {
            m_receiving = !work.uninitReceiveCallback(&m_inbox);
            m_local.shutdown();
            return NI_INVALID_STATE;
        }
        m_receiving = true;
        // 本地接收器先就绪，失败收敛只作用于刚取得的自有资源。
        const int32_t listening = m_local.listen(tls, this, m_config.m_local.m_reserve);
        if (listening != NI_OK)
        {
            shutdown();
            return listening;
        }
        m_started = true;
        const int32_t connected = connectRemote();
        if (connected != NI_OK)
        {
            if (!m_retryableDial)
            {
                shutdown();
                return connected;
            }
            const uint64_t now = Now();
            m_retry = now > UINT64_MAX - m_config.m_reconnectMs ? UINT64_MAX : now + m_config.m_reconnectMs;
        }
        return NI_OK;
    }
    catch (...)
    {
        shutdown();
        return NI_NO_MEMORY;
    }
}

int32_t NetClientGateway::connectRemote()
{
    m_retryableDial = false;
    NetInterfaceHandshakeOptions options = {};
    options.m_platform = 1;
    options.m_capabilities = m_options.capabilities;
    options.m_maxRequests = m_options.maxRequests;
    options.m_maxChunk = m_options.maxChunk;
    options.m_timeoutMs = m_options.handshakeTimeoutMs;
    std::memcpy(options.m_device, m_options.device, 16);
    const int32_t detached = m_remote.bindChannel(nullptr);
    if (detached != NI_OK)
    {
        return detached;
    }
    try
    {
        m_remoteTransport.reset(new NetTransport(m_config.m_transport));
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
    const int32_t bound = m_remote.bindChannel(m_remoteTransport.get());
    if (bound != NI_OK)
    {
        return bound;
    }
    const NetClientHostPoolOverride& bridge = m_config.m_dialHostPools;
    NetClientDialOperation dial(m_config.m_configureDialHost, bridge.m_enabled ? &bridge.m_pools : m_commonHostPools);
    const int32_t started = m_remote.connect(m_options.address, m_options.port, m_options.tls, options, this);
    const int32_t status = dial.result(started);
    m_retryableDial = started != NI_OK && dial.retryable();
    if (started == NI_OK && status != NI_OK)
    {
        m_remote.close(status);
    }
    return status;
}

bool NetClientGateway::poll()
{
    if (m_stopping)
    {
        if (m_receiving)
        {
            shutdown();
        }
        return m_receiving;
    }
    if (!m_started)
    {
        return false;
    }
    const bool running = m_remote.poll();
    const uint64_t now = Now();
    if (!running && m_remoteFailure == NI_OK)
    {
        if (now >= m_retry)
        {
            const int32_t connected = connectRemote();
            const uint64_t completed = Now();
            m_retry = completed > UINT64_MAX - m_config.m_reconnectMs ? UINT64_MAX : completed + m_config.m_reconnectMs;
            if (connected != NI_OK)
            {
                if (m_retryableDial)
                {
                    NetExecution::deadline(m_retry, completed);
                }
                else
                {
                    // 永久错误不再重试，但不能截断旧上游已接纳的尾输出。
                    m_remoteFailure = connected;
                    onSessionClosed(m_remote.generation(), connected, 0);
                }
            }
        }
        else
        {
            NetExecution::deadline(m_retry, now);
        }
    }
    // 正常路径仍只扫描一遍连接；仅旧代正在排空时才在推进后复核输出。
    bool draining = false;
    for (const auto& peer : m_peers)
    {
        if (peer.second->m_closing)
        {
            draining = true;
            if (Now() >= peer.second->m_deadline)
            {
                m_local.close(peer.first, NI_TIMEOUT);
            }
        }
        else if (!peer.second->m_ready)
        {
            const uint64_t current = Now();
            if (m_remoteFailure != NI_OK)
            {
                m_local.close(peer.first, m_remoteFailure);
            }
            else if (current >= peer.second->m_deadline)
            {
                m_local.close(peer.first, NI_TIMEOUT);
            }
            else
            {
                NetExecution::deadline(peer.second->m_deadline, current);
            }
        }
    }
    if (!m_local.poll())
    {
        shutdown();
        return false;
    }
    for (uint32_t index = 0; index < m_config.m_cancelBudget && !m_fileCancels.empty() && m_remote.ready(); ++index)
    {
        NetInterfaceFrame frame = {};
        frame.m_kind = NI_CANCEL;
        frame.m_messageType = NI_FILE_DATA_TYPE;
        frame.m_productId = m_fileCancels.front()->first;
        frame.m_requestId = m_fileCancels.front()->second;
        const int32_t result = m_remote.sendData(frame);
        if (result == NI_LIMIT_EXCEEDED)
        {
            break;
        }
        m_fileCancels.pop_front();
        if (result != NI_OK)
        {
            m_remote.close(result);
        }
    }
    if (draining)
    {
        for (const auto& peer : m_peers)
        {
            if (peer.second->m_closing)
            {
                // 本机 poll 或取消队列处理可能耗尽期限，不能沿用本轮开始的时间。
                const int32_t output = m_local.outputState(peer.first);
                const uint64_t current = Now();
                if (current >= peer.second->m_deadline)
                {
                    m_local.close(peer.first, NI_TIMEOUT);
                    continue;
                }
                if (output != NI_READY)
                {
                    m_local.close(peer.first, output == NI_OK ? peer.second->m_closeReason : output);
                }
                else
                {
                    NetExecution::deadline(peer.second->m_deadline, current);
                }
            }
        }
    }
    if (m_remoteFailure != NI_OK)
    {
        if (m_peers.empty()) { shutdown(); }
        return !m_stopping || m_receiving;
    }
    uint32_t attempts = 0;
    auto entry = m_requests.end();
    if (!m_requests.empty() && m_requests.rbegin()->first > m_submittedThrough)
    {
        entry = m_requests.upper_bound(m_submittedThrough);
    }
    bool contiguous = true;
    while (entry != m_requests.end() && attempts < m_config.m_requestBudget)
    {
        const uint64_t id = entry->first;
        auto current = entry++;
        if (current->second->m_sent)
        {
            if (contiguous)
            {
                m_submittedThrough = id;
            }
            continue;
        }
        ++attempts;
        const auto& body = current->second->m_body;
        const uint32_t bodySize = current->second->m_size;
        const int32_t sent = m_remote.sendRequest(id, body.data(), bodySize);
        if (sent == NI_LIMIT_EXCEEDED)
        {
            break;
        }
        if (sent == NI_OK)
        {
            if (contiguous)
            {
                m_submittedThrough = id;
            }
            current->second->m_sent = true;
            NetInterface::wipe(current->second->m_body.data(), current->second->m_size);
            current->second->m_body.reset();
            current->second->m_size = 0;
        }
        else
        {
            contiguous = false;
            if (sent != NI_TIMEOUT)
            {
                m_local.close(current->second->m_peer, sent);
                m_remote.cancel(id);
                // 关闭可能同步移除其他请求，从当前编号重新定位。
                entry = m_requests.upper_bound(id);
            }
        }
    }
    return !m_stopping;
}

void NetClientGateway::onLocalReady(uint64_t peer, int32_t pid)
{
    (void)pid;
    if (m_stopping || m_remoteFailure != NI_OK)
    {
        m_local.close(peer, NI_INVALID_STATE);
        return;
    }
    try
    {
        NetObjectReference<NetClientGatewayPeer> client;
        const int32_t created = m_peerPool.create(client, Now() + m_config.m_localHandshakeMs);
        if (created != NI_OK) { m_local.close(peer, created); return; }
        m_peers.insert(std::make_pair(peer, client));
    }
    catch (...)
    {
        m_local.close(peer, NI_NO_MEMORY);
    }
}

bool NetClientGateway::onLocalFrame(uint64_t peer, const NetInterfaceFrame& frame)
{
    const uint64_t now = Now();
    const auto found = m_peers.find(peer);
    if (found != m_peers.end() && found->second->m_closing)
    {
        // 旧上游已结算；丢弃此后入站业务，不能用立即关闭丢弃此前已接纳的响应。
        return true;
    }
    if (found == m_peers.end() || m_stopping || m_remoteFailure != NI_OK)
    {
        m_local.close(peer, NI_INVALID_STATE);
        return true;
    }
    auto& client = *found->second;
    if (!client.m_ready && now >= client.m_deadline)
    {
        m_local.close(peer, NI_TIMEOUT);
        return true;
    }
    if (!m_remote.ready())
    {
        // 尚未绑定上游的 HELLO 留在本机运输原有的有界输入缓存，原握手截止不延长。
        if (!client.m_handshake && !client.m_ready) { return false; }
        m_local.close(peer, NI_INVALID_STATE);
        return true;
    }
    if (!client.m_handshake)
    {
        NetInterfaceHandshakeOptions options = m_config.localHandshake(m_remote.negotiatedCapabilities(), m_remoteLimit, m_remoteChunk);
        if (NetTransport::randomBytes(options.m_nonce, 16) != NI_OK)
        {
            m_local.close(peer, NI_INVALID_STATE);
            return true;
        }
        client.m_handshake.reset(new NetInterfaceHandshake(options, now));
    }
    // 只有握手阶段刷新准备后的时刻；已就绪的收发路径复用入口采样。
    const int32_t accepted = client.m_handshake->accept(frame, client.m_ready ? now : Now());
    if (accepted < 0 || (!client.m_ready && Now() >= client.m_deadline))
    {
        m_local.close(peer, accepted < 0 ? accepted : NI_TIMEOUT);
        return true;
    }
    if (!client.m_ready)
    {
        NetInterfaceFrame reply = {};
        if (client.m_handshake->peekOutput(reply) == NI_READY)
        {
            const int32_t result = m_local.send(peer, reply);
            if (result != NI_OK)
            {
                m_local.close(peer, result);
                return true;
            }
            client.m_handshake->consumeOutput();
        }
        uint32_t fields[4] = {};
        uint8_t nonce[16] = {};
        uint8_t device[16] = {};
        if (client.m_handshake->peerInfo(fields, nonce, device) != NI_READY || fields[0] != 1)
        {
            m_local.close(peer, NI_PROTOCOL_ERROR);
            return true;
        }
        // 回复接纳也可能耗尽原期限，不能在返回后发布迟到就绪。
        if (Now() >= client.m_deadline)
        {
            m_local.close(peer, NI_TIMEOUT);
            return true;
        }
        client.m_capabilities = fields[1];
        client.m_chunk = fields[3];
        client.m_ready = true;
        return true;
    }
    if (frame.m_kind == NI_DATA || frame.m_kind == NI_DATA_ACK || (frame.m_kind == NI_CANCEL && frame.m_messageType == NI_FILE_DATA_TYPE))
    {
        if ((client.m_capabilities & 2U) == 0)
        {
            m_local.close(peer, NI_NOT_SUPPORTED);
            return true;
        }
        const auto file = m_files.find(frame.m_requestId);
        if (file == m_files.end())
        {
            return true;
        }
        if (file->second->m_peer != peer || file->second->m_product != frame.m_productId)
        {
            m_local.close(peer, NI_PROTOCOL_ERROR);
            return true;
        }
        bool valid = true;
        if (frame.m_kind == NI_DATA)
        {
            NetInterfaceFileData body = {};
            valid = file->second->m_info.direction == 1 && NetInterfaceFile::parseData(frame, body) == NI_OK &&
                    NetInterfaceFile::equal(body.token, file->second->m_info.token, 32) && body.size <= file->second->m_info.chunk &&
                    body.offset <= file->second->m_info.total && body.size <= file->second->m_info.total - body.offset;
        }
        else if (frame.m_kind == NI_DATA_ACK)
        {
            NetInterfaceFileAck ack = {};
            valid = file->second->m_info.direction == 2 && NetInterfaceFile::parseAck(frame, ack) == NI_OK &&
                    NetInterfaceFile::equal(ack.token, file->second->m_info.token, 32) && ack.offset <= file->second->m_info.total;
        }
        else
        {
            NetInterfaceFrame unused = {};
            valid = NetInterfaceRpc::control(frame, unused) == NI_OK;
        }
        if (!valid)
        {
            m_local.close(peer, NI_PROTOCOL_ERROR);
            return true;
        }
        const int32_t sent = m_remote.sendData(frame);
        if (sent == NI_LIMIT_EXCEEDED)
        {
            return false;
        }
        if (sent != NI_OK)
        {
            // 远端仍持有文件流，由本机关闭回调按产品和流号补发取消。
            m_local.close(peer, sent);
            return true;
        }
        if (frame.m_kind == NI_CANCEL || (frame.m_kind == NI_DATA_ACK && frame.m_payloadSize >= 8 && frame.m_payload[7] != 0))
        {
            m_files.erase(file);
        }
        return true;
    }
    if (frame.m_kind == NI_PING || frame.m_kind == NI_PONG)
    {
        NetInterfaceFrame reply = {};
        const int32_t status = NetInterfaceRpc::control(frame, reply);
        if (status == NI_READY)
        {
            const int32_t sent = m_local.send(peer, reply);
            if (sent == NI_LIMIT_EXCEEDED)
            {
                return false;
            }
            if (sent != NI_OK)
            {
                m_local.close(peer, sent);
            }
        }
        else if (status != NI_OK)
        {
            m_local.close(peer, status);
        }
        return true;
    }
    if (frame.m_kind == NI_CANCEL)
    {
        NetInterfaceFrame unused = {};
        if (NetInterfaceRpc::control(frame, unused) != NI_OK)
        {
            m_local.close(peer, NI_PROTOCOL_ERROR);
            return true;
        }
        for (const auto& entry : m_requests)
        {
            if (entry.second->m_peer == peer && entry.second->m_local.m_requestId == frame.m_requestId)
            {
                if (entry.second->m_local.m_productId != frame.m_productId || entry.second->m_local.m_messageType != frame.m_messageType)
                {
                    m_local.close(peer, NI_PROTOCOL_ERROR);
                }
                else
                {
                    m_remote.cancel(entry.first);
                }
                return true;
            }
        }
        if (frame.m_requestId > client.m_highest)
        {
            const auto existing = client.m_cancelled.find(frame.m_requestId);
            if (existing != client.m_cancelled.end())
            {
                if (*existing->second != std::make_pair(frame.m_productId, frame.m_messageType))
                {
                    m_local.close(peer, NI_PROTOCOL_ERROR);
                }
                return true;
            }
            NetObjectReference<std::pair<uint32_t, uint32_t>> cancel;
            const int32_t created = m_cancelPool.create(cancel, frame.m_productId, frame.m_messageType);
            if (created != NI_OK) { m_local.close(peer, created); }
            else { client.m_cancelled[frame.m_requestId] = cancel; }
        }
        return true;
    }
    NetInterfaceRpcView rpc = {};
    if (frame.m_kind != NI_REQUEST || NetInterfaceRpc::parse(frame, rpc) != NI_OK || rpc.m_parent != 0 ||
        frame.m_requestId <= client.m_highest)
    {
        m_local.close(peer, NI_PROTOCOL_ERROR);
        return true;
    }
    client.m_highest = frame.m_requestId;
    const auto cancelled = client.m_cancelled.find(frame.m_requestId);
    const bool skip = cancelled != client.m_cancelled.end();
    if (skip && *cancelled->second != std::make_pair(frame.m_productId, frame.m_messageType))
    {
        m_local.close(peer, NI_PROTOCOL_ERROR);
        return true;
    }
    while (!client.m_cancelled.empty() && client.m_cancelled.begin()->first <= frame.m_requestId)
    {
        client.m_cancelled.erase(client.m_cancelled.begin());
    }
    if (skip)
    {
        respond(peer, frame, NI_RPC_CANCELLED);
        return true;
    }
    if (client.m_products.find(frame.m_productId) == client.m_products.end())
    {
        NetObjectReference<uint32_t> product;
        if (m_productPool.create(product, frame.m_productId) != NI_OK)
        {
            respond(peer, frame, NI_RPC_BUSY);
            return true;
        }
        client.m_products.insert(std::make_pair(frame.m_productId, product));
    }
    if (NetInterfaceFile::isControl(frame.m_messageType) && (client.m_capabilities & 2U) == 0)
    {
        // 与路由器的文件绑定失败应答一致；不在共享上游创建无法交付的文件流。
        respond(peer, frame, NI_RPC_FAILED);
        return true;
    }
    uint64_t remoteId = 0;
    const int32_t begin = m_remote.beginForwardedRequest(frame.m_productId, frame.m_messageType, now, rpc.m_value, remoteId);
    if (begin != NI_OK)
    {
        const uint32_t status = begin == NI_TIMEOUT ? NI_RPC_TIMEOUT :
            (begin == NI_LIMIT_EXCEEDED ? NI_RPC_BUSY : NI_RPC_UNAVAILABLE);
        respond(peer, frame, status);
        return true;
    }
    try
    {
        NetObjectReference<NetClientGatewayRequest> request;
        int32_t prepared = m_requestPool.create(request);
        if (prepared == NI_OK) { prepared = m_bodies.allocate(rpc.m_size, request->m_body); }
        if (prepared != NI_OK)
        {
            m_remote.cancel(remoteId);
            respond(peer, frame, NI_RPC_BUSY);
            return true;
        }
        request->m_size = rpc.m_size;
        request->m_local = frame;
        request->m_local.m_payload = nullptr;
        request->m_local.m_payloadSize = 0;
        request->m_peer = peer;
        request->m_sent = false;
        if (rpc.m_size != 0)
        {
            std::memcpy(request->m_body.data(), rpc.m_data, rpc.m_size);
        }
        m_requests.insert(std::make_pair(remoteId, std::move(request)));
        if (remoteId <= m_submittedThrough)
        {
            // 新的远端代次可以重新从较小的非零请求号开始。
            m_submittedThrough = remoteId - 1;
        }
    }
    catch (...)
    {
        m_remote.cancel(remoteId);
        respond(peer, frame, NI_RPC_BUSY);
    }
    return true;
}

void NetClientGateway::respond(uint64_t peer, const NetInterfaceFrame& original, uint32_t status, const uint8_t* body, uint32_t size)
{
    try
    {
        std::vector<uint8_t> payload(size + 16);
        uint32_t required = 0;
        const int32_t result =
            NetInterfaceRpc::encode(NI_RESPONSE, status, 0, body, size, payload.data(), static_cast<uint32_t>(payload.size()), required);
        NetInterfaceFrame frame = original;
        frame.m_kind = NI_RESPONSE;
        frame.m_payload = payload.data();
        frame.m_payloadSize = required;
        const int32_t sent = result == NI_OK ? m_local.send(peer, frame) : result;
        NetInterface::wipe(payload.data(), static_cast<uint32_t>(payload.size()));
        if (sent != NI_OK)
        {
            m_local.close(peer, sent);
        }
    }
    catch (...)
    {
        m_local.close(peer, NI_NO_MEMORY);
    }
}

int32_t NetClientGateway::rememberFile(uint64_t peer, uint32_t product, const NetInterfaceFileInfo& info)
{
    try
    {
        NetObjectReference<NetClientGatewayFile> file;
        const int32_t result = m_filePool.create(file, peer, product, info);
        if (result == NI_OK)
        {
            m_files.insert(std::make_pair(info.stream, file));
        }
        return result;
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

int32_t NetClientGateway::queueFileCancel(uint32_t product, uint64_t stream)
{
    try
    {
        NetObjectReference<std::pair<uint32_t, uint64_t>> cancel;
        const int32_t result = m_fileCancelPool.create(cancel, product, stream);
        if (result == NI_OK)
        {
            m_fileCancels.push_back(cancel);
            NetExecution::progress();
        }
        return result;
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

void NetClientGateway::onLocalClosed(uint64_t peer, int32_t reason)
{
    (void)reason;
    int32_t cancelError = NI_OK;
    for (auto item = m_files.begin(); item != m_files.end();)
    {
        if (item->second->m_peer != peer)
        {
            ++item;
            continue;
        }
        if (cancelError == NI_OK)
        {
            cancelError = queueFileCancel(item->second->m_product, item->first);
        }
        item = m_files.erase(item);
    }
    for (auto entry = m_requests.begin(); entry != m_requests.end();)
    {
        if (entry->second->m_peer != peer)
        {
            ++entry;
            continue;
        }
        const uint64_t id = entry->first;
        entry = m_requests.erase(entry);
        m_remote.cancel(id);
    }
    m_peers.erase(peer);
    if (cancelError != NI_OK)
    {
        // 关闭可同步清空文件表，必须在遍历和请求结算结束后执行。
        m_remote.close(cancelError);
    }
}

void NetClientGateway::onSessionReady(uint64_t generation, uint32_t maxRequests, uint32_t maxChunk)
{
    (void)generation;
    m_remoteLimit = maxRequests;
    m_remoteChunk = maxChunk;
}

void NetClientGateway::onSessionResult(uint64_t generation, uint64_t requestId, uint32_t product, uint32_t type, uint32_t status,
                                       const uint8_t* data, uint32_t size)
{
    if (generation != m_remote.generation())
    {
        return;
    }
    const auto found = m_requests.find(requestId);
    if (found == m_requests.end())
    {
        return;
    }
    const auto request = found->second->m_local;
    const uint64_t peer = found->second->m_peer;
    m_requests.erase(found);
    const auto client = m_peers.find(peer);
    if (product != request.m_productId || type != request.m_messageType)
    {
        m_local.close(peer, NI_PROTOCOL_ERROR);
    }
    else
    {
        if (status == NI_RPC_SUCCESS && NetInterfaceFile::isControl(type))
        {
            NetInterfaceFileInfo info = {};
            if (NetInterfaceFile::parseInfo(data, size, info) != NI_OK)
            {
                // 上游报告成功却未给出有效流信息，无法可靠地单独取消该流。
                m_remote.close(NI_PROTOCOL_ERROR);
                return;
            }
            int32_t accepted = NI_OK;
            if (client == m_peers.end() || info.chunk > client->second->m_chunk)
            {
                accepted = NI_PROTOCOL_ERROR;
            }
            else if ((client->second->m_capabilities & 2U) == 0)
            {
                accepted = NI_NOT_SUPPORTED;
            }
            if (info.state == NI_FILE_TRANSFERRING)
            {
                const auto current = m_files.find(info.stream);
                if (current != m_files.end() && (current->second->m_peer != peer || current->second->m_product != product ||
                    !NetInterfaceFile::equal(current->second->m_info.token, info.token, 32)))
                {
                    m_remote.close(NI_PROTOCOL_ERROR);
                    return;
                }
                if (current == m_files.end())
                {
                    if (accepted == NI_OK)
                    {
                        accepted = rememberFile(peer, product, info);
                    }
                    if (accepted != NI_OK)
                    {
                        // 上游已创建资源，本机未建立索引；断开本机连接无法替这条流发出撤销。
                        const int32_t cancelled = queueFileCancel(product, info.stream);
                        if (cancelled != NI_OK)
                        {
                            m_remote.close(cancelled);
                            return;
                        }
                    }
                }
            }
            if (accepted != NI_OK)
            {
                if (accepted == NI_NOT_SUPPORTED)
                {
                    respond(peer, request, NI_RPC_FAILED);
                }
                else
                {
                    m_local.close(peer, accepted);
                }
                return;
            }
        }
        respond(peer, request, status, data, size);
    }
}

bool NetClientGateway::onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame)
{
    if (generation != m_remote.generation())
    {
        return true;
    }
    if (frame.m_kind == NI_DATA || frame.m_kind == NI_DATA_ACK || (frame.m_kind == NI_EVENT && frame.m_messageType == NI_FILE_CANCEL))
    {
        const auto file = m_files.find(frame.m_requestId);
        if (file == m_files.end())
        {
            return true;
        }
        if (file->second->m_product != frame.m_productId)
        {
            m_remote.close(NI_PROTOCOL_ERROR);
            return true;
        }
        const int32_t sent = m_local.send(file->second->m_peer, frame);
        if (sent == NI_LIMIT_EXCEEDED)
        {
            return false;
        }
        if (sent != NI_OK)
        {
            m_local.close(file->second->m_peer, sent);
        }
        if (frame.m_kind == NI_EVENT || (frame.m_kind == NI_DATA_ACK && frame.m_payloadSize >= 8 && frame.m_payload[7] != 0))
        {
            m_files.erase(file);
        }
        return true;
    }
    if (frame.m_kind != NI_EVENT)
    {
        m_remote.close(NI_PROTOCOL_ERROR);
        return true;
    }
    for (const auto& peer : m_peers)
    {
        if (peer.second->m_ready && !peer.second->m_closing &&
            (frame.m_productId == 0 || peer.second->m_products.find(frame.m_productId) != peer.second->m_products.end()))
        {
            const int32_t sent = m_local.send(peer.first, frame);
            if (sent != NI_OK)
            {
                m_local.close(peer.first, sent);
            }
        }
    }
    return true;
}

void NetClientGateway::onSessionClosed(uint64_t generation, int32_t reason, int32_t detail)
{
    (void)generation;
    (void)detail;
    m_remoteLimit = 0;
    m_remoteChunk = 0;
    m_files.clear();
    m_fileCancels.clear();
    const uint64_t now = Now();
    for (const auto& peer : m_peers)
    {
        if (!peer.second->m_closing && (peer.second->m_handshake || peer.second->m_ready))
        {
            peer.second->m_closing = true;
            peer.second->m_closeReason = reason == 0 ? NI_INVALID_STATE : reason;
            peer.second->m_deadline = now > UINT64_MAX - m_config.m_drainMs ? UINT64_MAX : now + m_config.m_drainMs;
            const int32_t limited = m_local.limitOutput(peer.first, peer.second->m_deadline);
            if (limited != NI_OK) { m_local.close(peer.first, limited); }
        }
    }
    m_retry = now > UINT64_MAX - m_config.m_reconnectMs ? UINT64_MAX : now + m_config.m_reconnectMs;
}

void NetClientGateway::shutdown()
{
    if (!m_stopping)
    {
        m_stopping = true;
        m_remote.shutdown();
        m_local.shutdown();
        m_started = false;
    }
    if (m_receiving)
    {
        m_receiving = !NetSenderDesktopBackend::processWork().uninitReceiveCallback(&m_inbox);
    }
}

bool NetClientGateway::ready() const
{
    return !m_stopping && m_remote.ready();
}