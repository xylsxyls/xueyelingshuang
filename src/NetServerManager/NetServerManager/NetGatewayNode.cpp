#include "NetGatewayNode.h"
#include "CSystem/CSystemAPI.h"
#include "NetInterface/NetInterfaceAPI.h"
#include "NetGatewayTask.h"
#include "ProtoMessageManager/ProtoMessageManagerAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <algorithm>
#include <new>
#include <set>
#include <cstring>
#include <cstdio>
#include "NetGatewayAuthority.h"
#include "NetServerEnrollment.h"
#include <sstream>
#include <vector>

/** 节点发现、快照、路由和控制队列期限共用同一单调时钟
@return 单调毫秒
*/
static uint64_t GatewayNodeNow()
{
    return NetInterface::monotonicMilliseconds();
}

/** 将管理消息写到网关分配的字符串中，缓冲由网关释放
@param [in] message 已组好的管理消息
@param [out] output 成功得到完整正文
@return 成功为 NI_OK，输出缓冲分配失败为 NI_NO_MEMORY，编码器未给出具体原因的失败为 NI_INVALID_STATE
*/
static int32_t GatewayNodeSerialize(const ProtoMessage& message, std::string& output)
{
    try
    {
        size_t size = 0, written = 0;
        if (!message.serializedSize(size))
        {
            return NI_INVALID_STATE;
        }
        std::string bytes(size, '\0');
        if (!message.serializeTo(size == 0 ? nullptr : &bytes[0], size, written) || written != size)
        {
            return NI_INVALID_STATE;
        }
        output.swap(bytes);
        return NI_OK;
    }
    catch (const std::bad_alloc&)
    {
        return NI_NO_MEMORY;
    }
    catch (...)
    {
        return NI_INVALID_STATE;
    }
}

/** 节点/服务身份仅使用系统强随机
@param [in] context 忽略
@param [out] output 输出
@param [in] size 字节数
@return 0成功，否则失败
*/
static int32_t GatewayNodeEntropy(void* context, uint8_t* output, uint32_t size)
{
    (void)context;
    return NetTransport::randomBytes(output, size) == NI_OK ? 0 : -1;
}

/** 仅本机管理监听安装；先验证服务凭证，随后才允许CA签发精确CSR身份
@param [in] context 忽略
@param [in] peer 管理层已验证的规范服务名/CSR
@param [in] statement 含双方新挑战的完整声明
@param [in] statementSize 声明长度
@param [in] proof 注册HMAC
@param [in] proofSize 必须32字节
@param [out] grant 公开叶证书
@param [in] capacity 输出容量
@param [out] grantSize 非空，报告复制的证书字节数。失败时为零
@return 成功为 NI_OK，grantSize 为空为 NI_INVALID_ARGUMENT；声明、证明、签发或输出容量检查失败为 NI_PROTOCOL_ERROR
*/
static int32_t GatewayNodeEnroll(void* context, const NetInterfaceLinkPeer* peer, const uint8_t* statement,
    uint32_t statementSize, const uint8_t* proof, uint32_t proofSize, uint8_t* grant, uint32_t capacity, uint32_t* grantSize)
{
    (void)context;
    if (grantSize == nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
    *grantSize = 0;
    if (peer == nullptr || peer->m_role != NI_LINK_SERVICE || peer->m_name == nullptr || peer->m_claims == nullptr ||
        peer->m_claimsSize == 0 || peer->m_claimsSize > 4096 || grant == nullptr ||
        NetServerEnrollment::verify(statement, statementSize, proof, proofSize) != NI_OK)
    {
        return NI_PROTOCOL_ERROR;
    }
    std::string certificate;
    const std::string request(reinterpret_cast<const char*>(peer->m_claims), peer->m_claimsSize);
    if (NetGatewayAuthority::issueLocalIdentity(peer->m_name, request, GatewayNodeEntropy, nullptr, certificate) != NI_OK ||
        certificate.size() > capacity)
    {
        return NI_PROTOCOL_ERROR;
    }
    std::memcpy(grant, certificate.data(), certificate.size());
    *grantSize = static_cast<uint32_t>(certificate.size());
    return NI_OK;
}

NetGatewayNode::NetGatewayNode(const std::string& name, const std::string& certificate, const std::string& privateKey) :
NetGatewayNode(name, certificate, privateKey, NetGatewayNodeConfig(), NetGatewayReceiveConfig())
{

}

NetGatewayNode::NetGatewayNode(const std::string& name, const std::string& certificate, const std::string& privateKey,
    const NetGatewayNodeConfig& config, const NetGatewayReceiveConfig& receive) :
m_policy(config.m_policy),
m_outboundConfig(config.m_outbound),
m_receiveConfig(receive),
m_listenHandshakeMs(config.m_listenHandshakeMs),
m_localHandshakeMs(config.m_localHandshakeMs == -1 ? config.m_listenHandshakeMs : static_cast<uint32_t>(config.m_localHandshakeMs)),
m_dialHandshakeMs(config.m_dialHandshakeMs),
m_localPeers(config.m_localPeers),
m_configureLocal(config.m_configureLocal),
m_localListener(*this, m_local),
m_local(m_inbox),
m_publicListener(*this, m_transport),
m_transport(config.m_listener),
m_name(name),
m_certificate(certificate),
m_boot(0),
m_snapshotRevision(0),
m_snapshotAt(0),
m_nextMeshPeer(0),
m_lastOutbound(0),
m_meshDirty(true),
m_snapshotRetry(false),
m_capacity(0),
m_lastRoute(0),
m_recordBytes(0),
m_flushNext(0),
m_flushLast(0),
m_flushSecond(false),
m_flushDeadline(UINT64_MAX),
m_receiving(false),
m_stopping(false),
m_routePool(new NetObjectPool<NetGatewayNodeRoute>(config.m_routes)),
m_recordPool(new NetGatewayNodeRecordPool(config.m_recordBytes, config.m_records)),
m_controlBodies(new NetBufferPool(config.m_controlBytes)),
m_controlRecords(new NetObjectPool<NetGatewayNodeControl>(config.m_controls)),
m_outboundPool(new NetObjectPool<NetGatewayNodeConnection>(config.m_outboundRecords)),
m_memberPool(new NetObjectPool<NetGatewayNodeMember>(config.m_members)),
m_retiredBootPool(new NetObjectPool<uint64_t>(config.m_retiredBoots)),
m_memberExpiry(0),
m_candidatePool(new NetObjectPool<NetGatewayNodeCandidate>(config.m_candidates)),
m_cache(config.m_cacheWriteMs),
m_cacheEnabled(false),
m_cacheDirty(true),
m_cacheFailed(false),
m_cacheAttempted(false),
m_cacheQueued(0)
{
    m_expiryEndpoint.first.reserve(39);
    m_nextDialEndpoint.first.reserve(39);
    // 先完成所有可能抛出的资源分配，确保成功复制的私钥始终由完整节点析构擦除。
    m_privateKey = privateKey;
}

NetGatewayNode::NetGatewayNode(const std::string& name, const std::string& certificate, const std::string& privateKey,
    const NetServerResourceConfig& resources, bool useHostPools) :
NetGatewayNode(name, certificate, privateKey, resources.m_node, resources.m_receive)
{
    m_configureListenHost = resources.m_configureListenHost;
    m_configureDialHost = resources.m_configureDialHost;
    if (useHostPools)
    {
        m_listenHostPools.reset(new NetWorkHostPools(resources.m_listenHostPools.m_enabled ? resources.m_listenHostPools.m_pools : resources.m_hostPools));
        m_dialHostPools.reset(new NetWorkHostPools(resources.m_dialHostPools.m_enabled ? resources.m_dialHostPools.m_pools : resources.m_hostPools));
    }
}

NetGatewayNode::~NetGatewayNode()
{
    shutdown();
    // 接收回调仍借用收件箱；登记器短暂耗尽时必须等注销成功后才能释放成员。
    while (m_receiving)
    {
        CSystem::Sleep(1);
        shutdown();
    }
    if (!m_privateKey.empty())
    {
        NetInterface::wipe(reinterpret_cast<uint8_t*>(&m_privateKey[0]), static_cast<uint32_t>(m_privateKey.size()));
    }
}

int32_t NetGatewayNode::configureDiscoveryPools(const LockFreeHashMapPoolConfig& config)
{
    if (m_stopping || m_receiving || m_capacity != 0 || !m_candidates.empty() || !m_members.empty())
    {
        return NI_INVALID_STATE;
    }
    try
    {
        std::unique_ptr<NetObjectPool<NetGatewayNodeCandidate>> candidates(new NetObjectPool<NetGatewayNodeCandidate>(config));
        std::unique_ptr<NetObjectPool<NetGatewayNodeMember>> members(new NetObjectPool<NetGatewayNodeMember>(config));
        std::unique_ptr<NetObjectPool<NetGatewayNodeConnection>> outbound(new NetObjectPool<NetGatewayNodeConnection>(config));
        if (candidates->status() != NI_OK)
        {
            return candidates->status();
        }
        if (members->status() != NI_OK)
        {
            return members->status();
        }
        if (outbound->status() != NI_OK)
        {
            return outbound->status();
        }
        m_candidatePool.swap(candidates);
        m_memberPool.swap(members);
        m_outboundPool.swap(outbound);
        return NI_OK;
    }
    catch (...) { return NI_NO_MEMORY; }
}

int32_t NetGatewayNode::configureRoutePool(const LockFreeHashMapPoolConfig& config)
{
    if (m_stopping || m_receiving || m_capacity != 0 || !m_routes.empty())
    {
        return NI_INVALID_STATE;
    }
    try
    {
        std::unique_ptr<NetObjectPool<NetGatewayNodeRoute>> pool(new NetObjectPool<NetGatewayNodeRoute>(config));
        if (pool->status() != NI_OK)
        {
            return pool->status();
        }
        m_routePool.swap(pool);
        return NI_OK;
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

int32_t NetGatewayNode::configureRecordPools(const NetBufferPoolConfig& bodies, const LockFreeHashMapPoolConfig& records)
{
    if (m_stopping || m_receiving || m_capacity != 0 || !m_routes.empty())
    {
        return NI_INVALID_STATE;
    }
    try
    {
        std::unique_ptr<NetGatewayNodeRecordPool> pool(new NetGatewayNodeRecordPool(bodies, records));
        if (pool->status() != NI_OK)
        {
            return pool->status();
        }
        m_recordPool.swap(pool);
        return NI_OK;
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

int32_t NetGatewayNode::configureControlPools(const NetBufferPoolConfig& bodies, const LockFreeHashMapPoolConfig& records)
{
    if (m_stopping || m_receiving || m_capacity != 0 || !m_peers.empty() || !m_routes.empty())
    {
        return NI_INVALID_STATE;
    }
    try
    {
        std::unique_ptr<NetBufferPool> newBodies(new NetBufferPool(bodies));
        if (newBodies->status() != NI_OK)
        {
            return newBodies->status();
        }
        std::unique_ptr<NetObjectPool<NetGatewayNodeControl>> newRecords(new NetObjectPool<NetGatewayNodeControl>(records));
        if (newRecords->status() != NI_OK)
        {
            return newRecords->status();
        }
        m_controlBodies.swap(newBodies);
        m_controlRecords.swap(newRecords);
        return NI_OK;
    }
    catch (...) { return NI_NO_MEMORY; }
}

int32_t NetGatewayNode::listen(const char* address, uint32_t port, const std::string& advertise, uint32_t capacity)
{
    if (m_stopping || m_receiving || !m_policy.valid() || !NetInterfaceDirectory::address(advertise) || capacity == 0 ||
        m_localPeers == 0 || !m_receiveConfig.valid() ||
        m_name.size() != 37 || m_name.compare(0, 5, "node.") != 0 ||
        m_name.find_first_not_of("0123456789abcdef", 5) != std::string::npos)
    {
        return NI_INVALID_ARGUMENT;
    }
    if (m_routePool->status() != NI_OK)
    {
        return m_routePool->status();
    }
    if (m_outboundPool->status() != NI_OK)
    {
        return m_outboundPool->status();
    }
    if (m_candidatePool->status() != NI_OK)
    {
        return m_candidatePool->status();
    }
    if (m_memberPool->status() != NI_OK)
    {
        return m_memberPool->status();
    }
    if (m_retiredBootPool->status() != NI_OK)
    {
        return m_retiredBootPool->status();
    }
    if (m_recordPool->status() != NI_OK)
    {
        return m_recordPool->status();
    }
    if (m_controlBodies->status() != NI_OK)
    {
        return m_controlBodies->status();
    }
    if (m_controlRecords->status() != NI_OK)
    {
        return m_controlRecords->status();
    }
    m_advertise = NetGatewaySeeds::canonicalAddress(advertise);
    if (m_configureLocal)
    {
        if (!NetSenderDesktopBackend::processWork().canStartExclusiveReceive())
        {
            return NI_INVALID_STATE;
        }
        const int32_t configured = m_configureLocal(m_inbox, m_local);
        if (configured != NI_OK)
        {
            return configured < 0 ? configured : NI_INVALID_STATE;
        }
    }
    if (GatewayNodeEntropy(nullptr, reinterpret_cast<uint8_t*>(&m_boot), sizeof(m_boot)) != 0 || m_boot == 0)
    {
        return NI_INVALID_STATE;
    }
    NetInterfaceLinkOptions options = {};
    options.m_version = 3;
    options.m_role = NI_LINK_NODE;
    options.m_name = m_name.c_str();
    options.m_peerRoles = 1U << NI_LINK_SERVICE;
    options.m_serviceVerify = GatewayNodeEnroll;
    options.m_tls.server = 1;
    options.m_tls.certificate = reinterpret_cast<const uint8_t*>(m_certificate.c_str());
    options.m_tls.certificateSize = static_cast<uint32_t>(m_certificate.size() + 1);
    options.m_tls.privateKey = reinterpret_cast<const uint8_t*>(m_privateKey.c_str());
    options.m_tls.privateKeySize = static_cast<uint32_t>(m_privateKey.size() + 1);
    if (!options.m_tls.setHandshakeTimeout(m_listenHandshakeMs) || !options.m_tls.setHandshakeTimeout(m_localHandshakeMs))
    {
        return NI_INVALID_ARGUMENT;
    }
    if (!NetSenderDesktopBackend::processWork().canStartExclusiveReceive())
    {
        return NI_INVALID_STATE;
    }
    if (!NetSenderDesktopBackend::processWork().addProcessReceiveCallback(&m_inbox))
    {
        return NI_NO_MEMORY;
    }
    if (!m_receiveConfig.start())
    {
        m_receiving = !NetSenderDesktopBackend::processWork().uninitReceiveCallback(&m_inbox);
        m_local.shutdown();
        return NI_INVALID_STATE;
    }
    m_receiving = true;
    // 先确认接收声明，再开放服务注册；后续错误均回收本节点的接收器。
    int32_t started = m_local.listen(options, &m_localListener, m_localPeers);
    if (started != NI_OK)
    {
        shutdown(); return started;
    }
    options.m_peerRoles = (1U << NI_LINK_CLIENT) | (1U << NI_LINK_NODE);
    options.m_serviceVerify = nullptr;
    options.m_tls.handshakeTimeoutMs = m_listenHandshakeMs;
    NetGatewayHostOperation host(address, m_configureListenHost, m_listenHostPools.get());
    started = host.result(m_transport.listen(host.address(), port, options, &m_publicListener, capacity));
    if (started != NI_OK)
    {
        shutdown();
    }
    else
    {
        m_capacity = capacity;
    }
    return started;
}

bool NetGatewayNode::poll()
{
    if (m_stopping)
    {
        if (m_receiving)
        {
            shutdown();
        }
        m_cache.poll();
        return m_receiving || !m_cache.stopped();
    }
    if (!m_receiving)
    {
        return false;
    }
    // 任一监听意外结束即通知监督者，随后由 shutdown 和停止态 poll 排空缓存。
    if (!m_local.poll() || !m_transport.poll())
    {
        return false;
    }
    pollMesh();
    flushControls();
    flushRecords();
    flushClosingRoutes();
    return !m_stopping;
}

void NetGatewayNode::shutdown()
{
    if (!m_stopping)
    {
        m_stopping = true;
        m_cache.shutdown();
        m_local.shutdown();
        m_transport.shutdown();
        for (auto& connection : m_outbound)
        {
            connection.second->shutdown();
        }
        m_outbound.clear();
        m_routes.clear();
        m_closingRoutes.clear();
        m_recordBytes = 0;
        m_channels.clear();
        m_peers.clear();
        m_pendingOpens.clear();
    }
    if (m_receiving)
    {
        m_receiving = !NetSenderDesktopBackend::processWork().uninitReceiveCallback(&m_inbox);
    }
}

uint32_t NetGatewayNode::localPort() const
{
    return m_transport.localPort();
}

void NetGatewayNode::onLinkReady(uint64_t peer, const NetInterfaceLinkPeer& identity)
{
    const bool local = (peer & kGatewayLocalPeer) != 0;
    if (m_stopping || peer == 0 || identity.m_name == nullptr ||
        (local ? identity.m_role != NI_LINK_SERVICE : identity.m_role == NI_LINK_SERVICE))
    {
        close(peer, NI_PROTOCOL_ERROR);
        return;
    }
    if (identity.m_role == NI_LINK_NODE && (m_name == identity.m_name || std::strlen(identity.m_name) != 37 ||
        std::string(identity.m_name).compare(0, 5, "node.") != 0 ||
        std::string(identity.m_name).find_first_not_of("0123456789abcdef", 5) != std::string::npos))
    {
        close(peer, NI_PROTOCOL_ERROR);
        return;
    }
    NetGatewayNodePeer entry;
    entry.m_role = identity.m_role;
    entry.m_name = identity.m_name;
    if (local)
    {
        // Link核心已校验service.<规范uint32>，这里仅转换，不接受另一个产品声明。
        uint64_t product = 0;
        for (size_t index = 8; index < entry.m_name.size(); ++index)
        {
            product = product * 10 + entry.m_name[index] - '0';
        }
        if (product > UINT32_MAX)
        {
            close(peer, NI_PROTOCOL_ERROR);
            return;
        }
        entry.m_product = static_cast<uint32_t>(product);
    }
    if (!m_peers.insert(std::make_pair(peer, entry)).second)
    {
        close(peer, NI_PROTOCOL_ERROR);
    }
    else if (!local && (peer & kGatewayOutboundPeer) != 0)
    {
        const auto connection = m_outbound.find(peer);
        if (connection != m_outbound.end())
        {
            const auto candidate = m_candidates.find(std::make_pair(connection->second->m_address, connection->second->m_port));
            if (candidate != m_candidates.end())
            {
                candidate->second->m_delay = m_policy.m_retryInitialMs;
                candidate->second->m_retryAt = 0;
            }
        }
    }
}

int32_t NetGatewayNode::prepareControl(const NetInterfaceFrame& frame, const std::string& bytes,
    NetObjectReference<NetGatewayNodeControl>& output)
{
    if (output || bytes.size() > 16384)
    {
        return NI_INVALID_ARGUMENT;
    }
    NetObjectReference<NetGatewayNodeControl> record;
    int32_t result = m_controlRecords->create(record);
    if (result == NI_OK)
    {
        result = m_controlBodies->allocate(static_cast<uint32_t>(bytes.size()), record->m_payload);
    }
    if (result != NI_OK)
    {
        return result;
    }
    if (!bytes.empty())
    {
        std::memcpy(record->m_payload.data(), bytes.data(), bytes.size());
    }
    record->m_frame = frame;
    record->m_frame.m_payload = nullptr;
    record->m_frame.m_payloadSize = static_cast<uint32_t>(bytes.size());
    output = std::move(record);
    return NI_OK;
}

int32_t NetGatewayNode::queueControl(uint64_t peer, const NetInterfaceFrame& frame, const std::string& bytes)
{
    auto target = m_peers.find(peer);
    if (target == m_peers.end() || target->second.m_closing)
    {
        return NI_NOT_FOUND;
    }
    NetObjectReference<NetGatewayNodeControl> record;
    const int32_t result = prepareControl(frame, bytes, record);
    if (result != NI_OK)
    {
        return result;
    }
    try
    {
        target->second.m_controls.push_back(record);
        return NI_OK;
    }
    catch (...) { return NI_NO_MEMORY; }
}

void NetGatewayNode::flushControls()
{
    for (auto& item : m_peers)
    {
        NetGatewayNodePeer& peer = item.second;
        uint32_t submitted = 0;
        for (; submitted < m_policy.m_controlFramesPerPeer && !peer.m_closing && !peer.m_controls.empty(); ++submitted)
        {
            // 首次拒绝后保留同一队首的期限；恢复可写不能接纳已经过期的控制帧。
            if (peer.m_controlBlocked && GatewayNodeNow() - peer.m_blockedSince >= m_policy.m_controlStallMs)
            {
                close(item.first, NI_TIMEOUT);
                break;
            }
            NetGatewayNodeControl& pending = *peer.m_controls.front();
            NetInterfaceFrame frame = pending.m_frame;
            if (frame.m_kind == NI_REQUEST && frame.m_messageType == NI_GATEWAY_MESH_OPEN)
            {
                // 本次轮询可能已推进其他连接；在第一次被运输接纳之前，OPEN 仍受原期限约束。
                const auto route = m_routes.find(pending.m_openRoute);
                if (route == m_routes.end())
                {
                    peer.m_controls.pop_front();
                    peer.m_controlBlocked = false;
                    peer.m_blockedSince = 0;
                    continue;
                }
                if (GatewayNodeNow() >= route->second->m_deadline)
                {
                    retire(route->first, 0, NI_TIMEOUT);
                    NetExecution::progress();
                    continue;
                }
            }
            frame.m_payload = reinterpret_cast<const uint8_t*>(pending.m_payload.data());
            const int32_t sent = sendControl(item.first, frame);
            if (sent == NI_LIMIT_EXCEEDED)
            {
                const uint64_t now = GatewayNodeNow();
                if (!peer.m_controlBlocked)
                {
                    peer.m_controlBlocked = true;
                    peer.m_blockedSince = now;
                }
                const uint64_t elapsed = now - peer.m_blockedSince;
                if (elapsed >= m_policy.m_controlStallMs)
                {
                    close(item.first, NI_TIMEOUT);
                }
                else
                {
                    NetExecution::deadline(m_policy.m_controlStallMs, elapsed);
                }
                break;
            }
            if (sent != NI_OK)
            {
                close(item.first, sent);
                break;
            }
            if (peer.m_discoverQueued && frame.m_kind == NI_REQUEST && frame.m_messageType == NI_GATEWAY_DISCOVER &&
                frame.m_requestId == peer.m_discoverRequest)
            {
                peer.m_discoverQueued = false;
                peer.m_discoverySent = true;
                peer.m_discoverAt = GatewayNodeNow();
                NetExecution::deadline(m_policy.m_discoveryTimeoutMs, 0);
            }
            if (pending.m_openRoute != 0)
            {
                const auto route = m_routes.find(pending.m_openRoute);
                if (route != m_routes.end())
                {
                    const bool toClient = route->second->m_client == item.first;
                    bool& opening = toClient ? route->second->m_clientOpening : route->second->m_serviceOpening;
                    uint64_t& blocked = toClient ? route->second->m_reverseBlocked : route->second->m_forwardBlocked;
                    if (!(toClient ? route->second->m_reverseQueue : route->second->m_forwardQueue).empty())
                    {
                        blocked = GatewayNodeNow();
                        m_flushDeadline = 0;
                    }
                    opening = false;
                }
            }
            peer.m_controlBlocked = false;
            peer.m_blockedSince = 0;
            peer.m_controls.pop_front();
            if (m_nextMeshPeer != 0)
            {
                // 本轮有节点未取得槽位，实际归还后立即让它再试；运输持续背压时仍可等待。
                NetExecution::progress();
            }
        }
        if (submitted == m_policy.m_controlFramesPerPeer && !peer.m_controls.empty())
        {
            NetExecution::progress();
        }
    }
}

int32_t NetGatewayNode::reply(uint64_t peer, const NetInterfaceFrame& original, int32_t status)
{
    ProtoMessage response;
    response.setCode(status);
    std::string encoded;
    const int32_t serialized = GatewayNodeSerialize(response, encoded);
    if (serialized != NI_OK)
    {
        return serialized;
    }
    NetInterfaceFrame frame = original;
    frame.m_kind = NI_RESPONSE;
    return queueControl(peer, frame, encoded);
}

/** 精确比较拟接纳下一条路由后的加权负载，相等时保留先遍历的目标
@param [in] next,bestNext 两个实例拟接纳后的占用数，分别在 1 到自身 32 位容量之间
@param [in] capacity,bestCapacity 两个实例的容量与权重的 64 位乘积
@return 前一实例的占用占比严格较小时为 true
*/
static bool GatewayNodeLowerLoad(uint32_t next, uint64_t capacity, uint32_t bestNext, uint64_t bestCapacity)
{
    // 比较倒数。整数部分相同时，仅对小于各自 32 位除数的余数交叉相乘。
    const uint64_t whole = capacity / next;
    const uint64_t bestWhole = bestCapacity / bestNext;
    if (whole != bestWhole)
    {
        return whole > bestWhole;
    }
    return (capacity % next) * bestNext > (bestCapacity % bestNext) * next;
}

bool NetGatewayNode::select(uint64_t peer, uint32_t product, uint64_t instance, uint64_t now,
    NetGatewayNodeSelection& output) const
{
    NetGatewayNodeSelection best = {};
    uint32_t bestNext = 0;
    uint64_t bestCapacity = 0;
    // 同一认证节点可能同时拥有主动、被动链路。每个启动代次采用最新全量快照；
    // 相同修订选择编号靠前的物理连接，已建立的路由仍属于原连接。
    typedef std::map<uint64_t, NetGatewayNodePeer>::const_iterator PeerPosition;
    // select 在业务线程内只读 m_peers。临时索引借用节点名称，按内容和启动代次比较。
    typedef std::pair<const std::string&, uint64_t> SnapshotKey;
    std::map<SnapshotKey, PeerPosition> snapshots;
    std::map<std::pair<uint64_t, uint64_t>, uint64_t> reservations;
    if (instance == 0)
    {
        for (auto item = m_peers.begin(); item != m_peers.end(); ++item)
        {
            const NetGatewayNodePeer& candidate = item->second;
            if (item->first == peer || candidate.m_closing || candidate.m_role != NI_LINK_NODE ||
                candidate.m_snapshotRevision == 0 || candidate.m_snapshotRevision < candidate.m_revisionFloor ||
                now < candidate.m_snapshotReceived ||
                now - candidate.m_snapshotReceived >= m_policy.m_snapshotLifetimeMs)
            {
                continue;
            }
            const auto result = snapshots.emplace(SnapshotKey(candidate.m_name, candidate.m_node.m_boot), item);
            PeerPosition& newest = result.first->second;
            if (newest->second.m_snapshotRevision < candidate.m_snapshotRevision)
            {
                newest = item;
            }
        }
    }
    if (!snapshots.empty())
    {
        for (const auto& route : m_routes)
        {
            const auto target = m_peers.find(route.second->m_service);
            if (target == m_peers.end() || target->second.m_role != NI_LINK_NODE)
            {
                continue;
            }
            const auto snapshot = snapshots.find(SnapshotKey(target->second.m_name, route.second->m_boot));
            if (snapshot == snapshots.end())
            {
                continue;
            }
            const auto current = snapshot->second;
            if (route.second->m_pending || route.second->m_loadRevision > current->second.m_snapshotRevision)
            {
                ++reservations[std::make_pair(current->first, route.second->m_instance)];
            }
        }
    }
    for (const auto& item : m_peers)
    {
        const NetGatewayNodePeer& candidate = item.second;
        if (item.first == peer || candidate.m_closing)
        {
            continue;
        }
        if (candidate.m_serviceReady && candidate.m_product == product && candidate.m_active < candidate.m_capacity &&
            (instance == 0 || (item.first & ~kGatewayLocalPeer) == instance))
        {
            const uint32_t next = candidate.m_active + 1;
            const uint64_t capacity = static_cast<uint64_t>(candidate.m_capacity) * candidate.m_weight;
            if (best.m_peer == 0 || GatewayNodeLowerLoad(next, capacity, bestNext, bestCapacity))
            {
                bestNext = next;
                bestCapacity = capacity;
                best.m_peer = item.first;
                best.m_instance = item.first & ~kGatewayLocalPeer;
                best.m_boot = m_boot;
                best.m_window = candidate.m_window;
            }
        }
        if (instance != 0 || candidate.m_role != NI_LINK_NODE)
        {
            continue;
        }
        const auto snapshot = snapshots.find(SnapshotKey(candidate.m_name, candidate.m_node.m_boot));
        if (snapshot == snapshots.end() || snapshot->second->first != item.first)
        {
            continue;
        }
        for (const auto& service : candidate.m_remoteServices)
        {
            if (service.m_product != product)
            {
                continue;
            }
            const auto reservation = reservations.find(std::make_pair(item.first, service.m_instance));
            const uint64_t active = static_cast<uint64_t>(service.m_active) +
                (reservation == reservations.end() ? 0 : reservation->second);
            if (active >= service.m_capacity)
            {
                continue;
            }
            const uint32_t next = static_cast<uint32_t>(active) + 1;
            const uint64_t capacity = static_cast<uint64_t>(service.m_capacity) * service.m_weight;
            if (best.m_peer == 0 || GatewayNodeLowerLoad(next, capacity, bestNext, bestCapacity))
            {
                bestNext = next;
                bestCapacity = capacity;
                best.m_peer = item.first;
                best.m_instance = service.m_instance;
                best.m_boot = candidate.m_node.m_boot;
                best.m_window = service.m_window;
            }
        }
    }
    if (best.m_peer == 0)
    {
        return false;
    }
    output = best;
    return true;
}

int32_t NetGatewayNode::open(uint64_t peer, const NetInterfaceFrame& frame, bool mesh)
{
    NetGatewayNodePeer& source = m_peers.find(peer)->second;
    ProtoMessage request;
    uint64_t product = 0;
    uint64_t channel = 0;
    if (frame.m_payloadSize == 0 || !request.from(frame.m_payload, frame.m_payloadSize) ||
        !NetInterfaceDirectory::number(request, NI_GATEWAY_TARGET_PRODUCT, product) || product > UINT32_MAX ||
        !NetInterfaceDirectory::number(request, NI_GATEWAY_CHANNEL, channel) || channel == 0 || channel >= kGatewayLocalPeer ||
        channel <= source.m_highestChannel)
    {
        return reply(peer, frame, NI_INVALID_ARGUMENT);
    }
    uint64_t sourceRole = source.m_role;
    /** 回复 OPEN 拒绝；仅接纳回复后记录本代编号水位，防止异步 CLOSE 或编号重用混淆
    @param [in] reason 对本次 OPEN 的拒绝原因
    @return 回复实际接纳状态；背压或失败时不提交编号水位
    */
    const auto rejectOpen = [&](int32_t reason) -> int32_t
    {
        const int32_t sent = reply(peer, frame, reason);
        if (sent == NI_OK)
        {
            source.m_highestChannel = channel;
            source.m_channelHistory.remember(channel);
        }
        return sent;
    };
    uint64_t requestedInstance = 0;
    uint64_t requestedBoot = 0;
    if (mesh)
    {
        if (source.m_role != NI_LINK_NODE || !NetInterfaceDirectory::number(request, NI_GATEWAY_SOURCE_ROLE, sourceRole) ||
            (sourceRole != NI_LINK_CLIENT && sourceRole != NI_LINK_SERVICE) ||
            !NetInterfaceDirectory::number(request, NI_GATEWAY_INSTANCE, requestedInstance) || requestedInstance == 0 ||
            !NetInterfaceDirectory::number(request, NI_GATEWAY_BOOT, requestedBoot) || requestedBoot != m_boot ||
            ((channel & kGatewayOutboundPeer) != 0) != (source.m_name > m_name))
        {
            return rejectOpen(NI_PROTOCOL_ERROR);
        }
    }
    else if (source.m_role == NI_LINK_NODE)
    {
        return rejectOpen(NI_NOT_SUPPORTED);
    }
    if (product == 0 && sourceRole != NI_LINK_SERVICE)
    {
        return rejectOpen(NI_NOT_SUPPORTED);
    }
    if (m_lastRoute == kGatewayLocalPeer - 1)
    {
        return rejectOpen(NI_LIMIT_EXCEEDED);
    }
    uint32_t requestedWindow = 0;
    if (NetInterfaceCredit::window(request, requestedWindow) != NI_OK)
    {
        return rejectOpen(NI_PROTOCOL_ERROR);
    }
    const uint64_t now = GatewayNodeNow();
    NetGatewayNodeSelection choice = {};
    if ((mesh && m_snapshotRevision == UINT64_MAX) || !select(peer, static_cast<uint32_t>(product),
        requestedInstance, now, choice)) { return rejectOpen(NI_NOT_FOUND); }
    const uint64_t selected = choice.m_peer;
    const uint64_t instance = choice.m_instance;
    const uint64_t boot = choice.m_boot;
    const uint32_t selectedWindow = (std::min)(requestedWindow, choice.m_window);
    const uint64_t routeId = m_lastRoute + 1;
    NetObjectReference<NetGatewayNodeRoute> ownedRoute;
    const int32_t allocated = m_routePool->create(ownedRoute);
    if (allocated != NI_OK)
    {
        return rejectOpen(allocated);
    }
    NetGatewayNodeRoute& route = *ownedRoute;
    route.m_clientWindow.configure(selectedWindow);
    route.m_serviceWindow.configure(selectedWindow);
    route.m_client = peer;
    route.m_clientChannel = channel;
    route.m_service = selected;
    route.m_serviceChannel = routeId | kGatewayLocalPeer;
    route.m_product = static_cast<uint32_t>(product);
    route.m_instance = instance;
    route.m_boot = boot;
    route.m_original = frame;
    route.m_original.m_payload = nullptr;
    route.m_original.m_payloadSize = 0;
    NetGatewayNodePeer& destination = m_peers.find(selected)->second;
    ProtoMessage notice;
    notice.setKeyValue(NI_GATEWAY_WINDOW, Variant(littleEndian(static_cast<int32_t>(selectedWindow))));
    notice.setKeyValue(NI_GATEWAY_TARGET_PRODUCT, Variant(littleEndian(product)));
    notice.setKeyValue(NI_GATEWAY_CHANNEL, Variant(littleEndian(route.m_serviceChannel)));
    notice.setKeyValue(NI_GATEWAY_SOURCE_ROLE, Variant(littleEndian(static_cast<int32_t>(sourceRole))));
    NetInterfaceFrame event = {};
    event.m_kind = NI_EVENT;
    event.m_messageType = NI_GATEWAY_SERVICE_OPEN;
    if (destination.m_role == NI_LINK_NODE)
    {
        if (destination.m_outRequest == UINT64_MAX || destination.m_outChannel >= kGatewayOutboundPeer - 1)
        {
            return rejectOpen(NI_LIMIT_EXCEEDED);
        }
        route.m_serviceChannel = destination.m_outChannel + 1;
        if (m_name > destination.m_name)
        {
            route.m_serviceChannel |= kGatewayOutboundPeer;
        }
        route.m_remoteRequest = destination.m_outRequest + 1;
        route.m_pending = true;
        route.m_deadline = now + m_policy.m_openTimeoutMs;
        event.m_kind = NI_REQUEST;
        event.m_messageType = NI_GATEWAY_MESH_OPEN;
        event.m_requestId = route.m_remoteRequest;
        notice.setKeyValue(NI_GATEWAY_CHANNEL, Variant(littleEndian(route.m_serviceChannel)));
        notice.setKeyValue(NI_GATEWAY_INSTANCE, Variant(littleEndian(instance)));
        notice.setKeyValue(NI_GATEWAY_BOOT, Variant(littleEndian(boot)));
    }
    std::string payload;
    const int32_t serialized = GatewayNodeSerialize(notice, payload);
    if (serialized != NI_OK)
    {
        return serialized;
    }
    NetObjectReference<NetGatewayNodeControl> serviceNotice;
    NetObjectReference<NetGatewayNodeControl> clientReply;
    int32_t prepared = prepareControl(event, payload, serviceNotice);
    if (prepared != NI_OK)
    {
        return prepared;
    }
    if (!route.m_pending)
    {
        ProtoMessage accepted;
        accepted.setKeyValue(NI_GATEWAY_WINDOW, Variant(littleEndian(static_cast<int32_t>(selectedWindow))));
        accepted.setKeyValue(NI_GATEWAY_CHANNEL, Variant(littleEndian(channel)));
        accepted.setKeyValue(NI_GATEWAY_INSTANCE, Variant(littleEndian(instance)));
        accepted.setKeyValue(NI_GATEWAY_BOOT, Variant(littleEndian(boot)));
        if (!accepted.setBytes(NI_GATEWAY_NODE_ID, m_name.data(), m_name.size(), Variant::STRING))
        {
            return NI_NO_MEMORY;
        }
        // 本执行者之后产生的快照才包含本次接纳；OPEN回应之前的旧快照不能解除预留。
        if (mesh)
        {
            accepted.setKeyValue(NI_GATEWAY_LOAD_REVISION, Variant(littleEndian(m_snapshotRevision + 1)));
        }
        std::string response;
        accepted.setCode(NI_OK);
        const int32_t encoded = GatewayNodeSerialize(accepted, response);
        if (encoded != NI_OK)
        {
            return encoded;
        }
        NetInterfaceFrame responseFrame = frame;
        responseFrame.m_kind = NI_RESPONSE;
        prepared = prepareControl(responseFrame, response, clientReply);
        if (prepared == NI_LIMIT_EXCEEDED)
        {
            // 两端均未发布。归还服务通知的控制槽和正文，用可用资源回复此次 OPEN。
            serviceNotice.reset();
            return rejectOpen(NI_LIMIT_EXCEEDED);
        }
        if (prepared != NI_OK)
        {
            return prepared;
        }
    }
    // 先完整登记路由及全部索引，再提交水位和容量；部分分配失败不能留下孤儿索引，
    // 也不能让随后关闭未完成的路由错误扣减同服务上其他连接的容量。
    const auto clientKey = std::make_pair(peer, channel);
    const auto serviceKey = std::make_pair(selected, route.m_serviceChannel);
    const auto pendingKey = std::make_pair(selected, route.m_remoteRequest);
    bool insertedRoute = false;
    bool insertedClient = false;
    bool insertedService = false;
    bool insertedPending = false;
    bool queuedService = false;
    bool queuedClient = false;
    int32_t registration = NI_INVALID_STATE;
    try
    {
        insertedRoute = m_routes.insert(std::make_pair(routeId, ownedRoute)).second;
        if (insertedRoute)
        {
            insertedClient = m_channels.insert(std::make_pair(clientKey, routeId)).second;
        }
        if (insertedClient)
        {
            insertedService = m_channels.insert(std::make_pair(serviceKey, routeId)).second;
        }
        if (insertedService && route.m_pending)
        {
            insertedPending = m_pendingOpens.insert(std::make_pair(pendingKey, routeId)).second;
        }
        if (insertedService && (!route.m_pending || insertedPending))
        {
            destination.m_controls.push_back(serviceNotice);
            queuedService = true;
            if (!route.m_pending)
            {
                source.m_controls.push_back(clientReply);
                queuedClient = true;
            }
            registration = NI_OK;
        }
    }
    catch (...)
    {
        registration = NI_NO_MEMORY;
    }
    if (registration != NI_OK)
    {
        if (queuedClient)
        {
            source.m_controls.pop_back();
        }
        if (queuedService)
        {
            destination.m_controls.pop_back();
        }
        if (insertedPending)
        {
            m_pendingOpens.erase(pendingKey);
        }
        if (insertedService)
        {
            m_channels.erase(serviceKey);
        }
        if (insertedClient)
        {
            m_channels.erase(clientKey);
        }
        if (insertedRoute)
        {
            m_routes.erase(routeId);
        }
        return registration;
    }
    // 两侧输出已经持有实际池租约并入队；全部索引成功后才提交水位和负载。
    route.m_clientOpening = true;
    route.m_serviceOpening = true;
    serviceNotice->m_openRoute = routeId;
    if (clientReply)
    {
        clientReply->m_openRoute = routeId;
    }
    m_lastRoute = routeId;
    source.m_highestChannel = channel;
    source.m_channelHistory.remember(channel);
    destination.m_channelHistory.remember(route.m_serviceChannel);
    ++destination.m_active;
    if (route.m_pending)
    {
        ++destination.m_outChannel;
        destination.m_outRequest = route.m_remoteRequest;
    }
    if (destination.m_serviceReady)
    {
        m_meshDirty = true;
    }
    return NI_OK;
}

bool NetGatewayNode::onLinkControl(uint64_t peer, const NetInterfaceFrame& frame)
{
    if (frame.m_kind == NI_EVENT && frame.m_messageType == NI_GATEWAY_NODE_SNAPSHOT)
    {
        return snapshot(peer, frame);
    }
    if (frame.m_kind == NI_EVENT && frame.m_messageType == NI_GATEWAY_CHANNEL_CLOSE)
    {
        return meshClose(peer, frame);
    }
    if (frame.m_kind == NI_RESPONSE)
    {
        return meshResponse(peer, frame, GatewayNodeNow());
    }
    if (frame.m_kind == NI_EVENT && frame.m_messageType == NI_GATEWAY_CREDIT)
    {
        return credit(peer, frame);
    }
    auto source = m_peers.find(peer);
    if (source == m_peers.end() || source->second.m_closing || frame.m_productId != 0 || frame.m_kind != NI_REQUEST ||
        frame.m_requestId == 0 || frame.m_requestId <= source->second.m_request)
    {
        close(peer, NI_PROTOCOL_ERROR);
        return true;
    }
    int32_t sent = NI_OK;
    if (frame.m_messageType == NI_GATEWAY_DISCOVER && frame.m_payloadSize == 0)
    {
        sent = publishDirectory(self(), source->second.m_directoryAfter, peer, &frame);
    }
    else if (frame.m_messageType == NI_GATEWAY_SERVICE_READY)
    {
        ProtoMessage ready;
        uint64_t capacity = 0;
        uint64_t weight = 0;
        uint32_t window = 0;
        if (source->second.m_role != NI_LINK_SERVICE || source->second.m_serviceReady || frame.m_payloadSize == 0 ||
            !ready.from(frame.m_payload, frame.m_payloadSize) ||
            !NetInterfaceDirectory::number(ready, NI_GATEWAY_CAPACITY, capacity) || capacity == 0 || capacity > UINT32_MAX ||
            NetInterfaceCredit::window(ready, window) != NI_OK || !NetInterfaceDirectory::number(ready, NI_GATEWAY_WEIGHT, weight) || weight == 0 || weight > 1000)
        {
            sent = reply(peer, frame, NI_INVALID_ARGUMENT);
        }
        else
        {
            NetGatewayNodeService service;
            service.m_capacity = static_cast<uint32_t>(capacity);
            service.m_window = window;
            service.m_weight = static_cast<uint32_t>(weight);
            sent = registerService(self(), peer, frame, service);
        }
    }
    else if (frame.m_messageType == NI_GATEWAY_OPEN)
    {
        sent = open(peer, frame);
    }
    else if (frame.m_messageType == NI_GATEWAY_MESH_OPEN)
    {
        sent = source->second.m_role == NI_LINK_NODE ? open(peer, frame, true) : reply(peer, frame, NI_NOT_SUPPORTED);
    }
    else
    {
        sent = reply(peer, frame, NI_NOT_SUPPORTED);
    }
    if (sent == NI_LIMIT_EXCEEDED)
    {
        return false;
    }
    if (sent != NI_OK)
    {
        close(peer, sent);
    }
    else
    {
        source->second.m_request = frame.m_requestId;
    }
    return true;
}

bool NetGatewayNode::credit(uint64_t peer, const NetInterfaceFrame& frame)
{
    ProtoMessage message;
    uint64_t channel = 0;
    uint64_t amount = 0;
    if (m_peers.count(peer) == 0 || frame.m_productId != 0 || frame.m_requestId != 0 || frame.m_payloadSize == 0 ||
        !message.from(frame.m_payload, frame.m_payloadSize) ||
        !NetInterfaceDirectory::number(message, NI_GATEWAY_CHANNEL, channel) || !NetInterfaceDirectory::number(message, NI_GATEWAY_CREDIT_BYTES, amount))
    {
        close(peer, NI_PROTOCOL_ERROR);
        return true;
    }
    const auto indexed = m_channels.find(std::make_pair(peer, channel));
    if (indexed == m_channels.end())
    {
        if (!retired(peer, channel))
        {
            close(peer, NI_PROTOCOL_ERROR);
        }
        return true;
    }
    NetGatewayNodeRoute& route = *m_routes.find(indexed->second)->second;
    const bool fromService = route.m_service == peer;
    NetInterfaceCredit& window = fromService ? route.m_clientWindow : route.m_serviceWindow;
    if (amount == 0 || amount > window.capacity() - window.available())
    {
        close(peer, NI_PROTOCOL_ERROR);
        return true;
    }
    if (route.m_closeSender != 0)
    {
        // 关闭的一侧不再接收新额度；对端确认的末尾字节仍推进本路由排空。
        window.grant(static_cast<uint32_t>(amount));
        pollClosingRoute(indexed->second, route);
        NetExecution::progress();
        return true;
    }
    const uint64_t destination = fromService ? route.m_client : route.m_service;
    message.setKeyValue(NI_GATEWAY_CHANNEL, Variant(littleEndian(fromService ? route.m_clientChannel : route.m_serviceChannel)));
    std::string bytes;
    const int32_t encoded = GatewayNodeSerialize(message, bytes);
    const int32_t queued = encoded == NI_OK ? queueControl(destination, frame, bytes) : encoded;
    if (queued == NI_LIMIT_EXCEEDED)
    {
        return false;
    }
    const int32_t status = queued == NI_OK ? window.grant(static_cast<uint32_t>(amount)) : queued;
    if (status != NI_OK)
    {
        close(peer, status);
    }
    return true;
}

int32_t NetGatewayNode::sendRecord(uint64_t peer, const NetInterfaceTunnelRecord& record)
{
    if ((peer & kGatewayLocalPeer) != 0)
    {
        return m_local.sendRecord(peer & ~kGatewayLocalPeer, record);
    }
    if ((peer & kGatewayOutboundPeer) != 0)
    {
        const auto found = m_outbound.find(peer);
        return found == m_outbound.end() ? NI_NOT_FOUND : found->second->sendRecord(record);
    }
    return m_transport.sendRecord(peer, record);
}

int32_t NetGatewayNode::sendControl(uint64_t peer, const NetInterfaceFrame& frame)
{
    if ((peer & kGatewayLocalPeer) != 0)
    {
        return m_local.sendControl(peer & ~kGatewayLocalPeer, frame);
    }
    if ((peer & kGatewayOutboundPeer) != 0)
    {
        const auto found = m_outbound.find(peer);
        return found == m_outbound.end() ? NI_NOT_FOUND : found->second->sendControl(frame);
    }
    return m_transport.sendControl(peer, frame);
}

void NetGatewayNode::close(uint64_t peer, int32_t reason)
{
    auto found = m_peers.find(peer);
    if (found != m_peers.end())
    {
        if (!found->second.m_closing && found->second.m_serviceReady)
        {
            m_meshDirty = true;
        }
        found->second.m_closing = true;
    }
    if ((peer & kGatewayLocalPeer) != 0)
    {
        m_local.close(peer & ~kGatewayLocalPeer, reason);
    }
    else if ((peer & kGatewayOutboundPeer) != 0)
    {
        const auto connection = m_outbound.find(peer);
        if (connection != m_outbound.end())
        {
            connection->second->close(reason);
        }
    }
    else
    {
        m_transport.close(peer, reason);
    }
}

bool NetGatewayNode::retired(uint64_t peer, uint64_t channel) const
{
    const auto found = m_peers.find(peer);
    return found != m_peers.end() && found->second.m_channelHistory.obsolete(channel);
}

bool NetGatewayNode::onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& record)
{
    auto indexed = m_channels.find(std::make_pair(peer, record.m_channel));
    if (indexed == m_channels.end())
    {
        // 活跃索引优先；只丢弃无法再次分配的旧编号，不给它建立路由或授予额度。
        if (!retired(peer, record.m_channel))
        {
            close(peer, NI_PROTOCOL_ERROR);
        }
        return true;
    }
    auto routed = m_routes.find(indexed->second);
    if (routed == m_routes.end() || routed->second->m_product != record.m_product)
    {
        close(peer, NI_PROTOCOL_ERROR);
        return true;
    }
    if (routed->second->m_pending)
    {
        close(peer, NI_PROTOCOL_ERROR);
        return true;
    }
    NetGatewayNodeRoute& route = *routed->second;
    const bool forward = route.m_client == peer;
    const uint64_t destination = forward ? route.m_service : route.m_client;
    NetInterfaceTunnelRecord outgoing = record;
    outgoing.m_channel = forward ? route.m_serviceChannel : route.m_clientChannel;
    NetInterfaceCredit& window = forward ? routed->second->m_clientWindow : routed->second->m_serviceWindow;
    if (record.m_kind == NI_TUNNEL_CLOSE)
    {
        if (record.m_data == nullptr || record.m_size != 4)
        {
            close(peer, NI_PROTOCOL_ERROR);
            return true;
        }
        const uint8_t* bytes = record.m_data;
        const uint32_t bits = (static_cast<uint32_t>(bytes[0]) << 24) | (static_cast<uint32_t>(bytes[1]) << 16) |
            (static_cast<uint32_t>(bytes[2]) << 8) | bytes[3];
        const int32_t reason = bits <= INT32_MAX ? static_cast<int32_t>(bits) : -1 - static_cast<int32_t>(UINT32_MAX - bits);
        if (reason > 0)
        {
            close(peer, NI_PROTOCOL_ERROR);
            return true;
        }
        endRouteInput(indexed->second, peer, reason);
        return true;
    }
    if (route.m_closeSender != 0)
    {
        return true;
    }
    if (record.m_size > window.available())
    {
        close(peer, NI_PROTOCOL_ERROR);
        return true;
    }
    std::deque<NetObjectReference<NetGatewayNodeRecord>>& queue = forward ? route.m_forwardQueue : route.m_reverseQueue;
    const bool opening = forward ? route.m_serviceOpening : route.m_clientOpening;
    const int32_t sent = queue.empty() && !opening ? sendRecord(destination, outgoing) : NI_LIMIT_EXCEEDED;
    if (sent == NI_LIMIT_EXCEEDED)
    {
        NetObjectReference<NetGatewayNodeRecord> pending;
        const int32_t copied = m_recordPool->copy(record.m_data, record.m_size, pending);
        if (copied == NI_LIMIT_EXCEEDED)
        {
            // 仅实际池耗尽产生可重试背压；保留原运输队首，不消耗信用。
            return false;
        }
        if (copied != NI_OK)
        {
            retire(indexed->second, 0, copied);
            return true;
        }
        try
        {
            queue.push_back(std::move(pending));
        }
        catch (...)
        {
            retire(indexed->second, 0, NI_NO_MEMORY);
            return true;
        }
        m_recordBytes += record.m_size;
        // 新队首从首次入队计时，并在执行者休眠前获得一次提交机会。
        if (queue.size() == 1)
        {
            uint64_t& blocked = forward ? route.m_forwardBlocked : route.m_reverseBlocked;
            blocked = GatewayNodeNow();
            m_flushDeadline = 0;
        }
    }
    else if (sent != NI_OK)
    {
        retire(indexed->second, 0, sent);
        return true;
    }
    if (record.m_kind == NI_TUNNEL_BYTES && window.sent(record.m_size) != NI_OK)
    {
        close(peer, NI_PROTOCOL_ERROR);
        return true;
    }
    return true;
}

void NetGatewayNode::flushRecords()
{
    // 无积压不扫描；每方向和整轮的发送预算独立限制。
    if (m_recordBytes == 0 || m_routes.empty())
    {
        m_flushNext = 0;
        return;
    }
    uint32_t budget = m_policy.m_recordsPerPoll;
    auto item = m_flushNext ? m_routes.lower_bound(m_flushNext) : m_routes.begin();
    if (!m_flushNext)
    {
        m_flushDeadline = UINT64_MAX;
        m_flushLast = m_routes.rbegin()->first;
    }
    while (item != m_routes.end() && item->first <= m_flushLast)
    {
        const uint64_t id = item->first;
        NetGatewayNodeRoute& route = *(item++)->second;
        bool removed = false;
        const uint32_t firstDirection = route.m_reverseFirst ? 1 : 0;
        const uint32_t firstPass = id == m_flushNext && m_flushSecond ? 1 : 0;
        for (uint32_t pass = firstPass; pass < 2 && !removed; ++pass)
        {
            const uint32_t direction = (firstDirection + pass) % 2;
            auto& queue = direction == 0 ? route.m_forwardQueue : route.m_reverseQueue;
            uint64_t& blocked = direction == 0 ? route.m_forwardBlocked : route.m_reverseBlocked;
            if (queue.empty())
            {
                blocked = 0;
                continue;
            }
            if (direction == 0 ? route.m_serviceOpening : route.m_clientOpening)
            {
                // 对端尚未获知该通道。其 OPEN 帧在独立的控制输出队列中推进并检查超时。
                continue;
            }
            if (budget == 0)
            {
                m_flushNext = id;
                m_flushSecond = pass != 0;
                NetExecution::progress();
                return;
            }
            for (uint32_t batch = 0; batch < m_policy.m_recordsPerDirection && budget != 0 && !queue.empty(); ++batch)
            {
                // 同轮其他连接的输出也会消耗时间，每次提交已关闭方向的前缀前检查总期限。
                if (route.m_closeSender != 0 && GatewayNodeNow() - route.m_closeStarted >= m_policy.m_closeDrainMs)
                {
                    break;
                }
                // 背压期限在再次调用下层之前生效，关闭源先前的错误仍优先保留。
                if (GatewayNodeNow() - blocked >= m_policy.m_recordStallMs)
                {
                    retire(id, route.m_closeSender, route.m_closeReason < 0 ? route.m_closeReason : NI_TIMEOUT);
                    removed = true;
                    break;
                }
                --budget;
                NetInterfaceTunnelRecord record = {};
                record.m_kind = NI_TUNNEL_BYTES;
                record.m_product = route.m_product;
                record.m_channel = direction == 0 ? route.m_serviceChannel : route.m_clientChannel;
                record.m_data = queue.front()->m_bytes.data();
                record.m_size = queue.front()->m_size;
                const int32_t sent = sendRecord(direction == 0 ? route.m_service : route.m_client, record);
                if (sent == NI_OK)
                {
                    m_recordBytes -= record.m_size;
                    queue.pop_front();
                    // 新队首从前一条被运输接纳时开始单独计时。
                    blocked = queue.empty() ? 0 : GatewayNodeNow();
                    if (!queue.empty())
                    {
                        m_flushDeadline = 0;
                    }
                    // 已释放本地容量，重试上层尚未消费的队首，不等待新的网络字节。
                    NetExecution::progress();
                }
                else
                {
                    if (sent != NI_LIMIT_EXCEEDED || GatewayNodeNow() - blocked >= m_policy.m_recordStallMs)
                    {
                        const int32_t failure = sent == NI_LIMIT_EXCEEDED ? NI_TIMEOUT : sent;
                        retire(id, route.m_closeSender, route.m_closeReason < 0 ? route.m_closeReason : failure);
                        removed = true;
                    }
                    else
                    {
                        m_flushDeadline = (std::min)(m_flushDeadline, blocked + m_policy.m_recordStallMs);
                    }
                    break;
                }
            }
        }
        if (!removed)
        {
            route.m_reverseFirst = firstDirection == 0;
        }
        if (m_recordBytes == 0)
        {
            break;
        }
    }
    m_flushNext = 0;
    if (m_recordBytes != 0 && m_flushDeadline != UINT64_MAX)
    {
        if (m_flushDeadline == 0)
        {
            NetExecution::progress();
        }
        else
        {
            NetExecution::deadline(m_flushDeadline, GatewayNodeNow());
        }
    }
}

int32_t NetGatewayNode::drainState(const NetGatewayNodeRoute& route, uint64_t sender) const
{
    const bool forward = sender == route.m_client;
    if (!(forward ? route.m_forwardQueue : route.m_reverseQueue).empty())
    {
        return NI_READY;
    }
    const NetInterfaceCredit& window = forward ? route.m_clientWindow : route.m_serviceWindow;
    if (window.available() == window.capacity())
    {
        return NI_OK;
    }
    // 共享 NODE 可能还有其他通道，目标已确认本通道的全部字节时无需等待整条运输。
    const uint64_t target = forward ? route.m_service : route.m_client;
    if ((target & kGatewayLocalPeer) != 0)
    {
        return m_local.outputState(target & ~kGatewayLocalPeer);
    }
    if ((target & kGatewayOutboundPeer) != 0)
    {
        const auto connection = m_outbound.find(target);
        return connection == m_outbound.end() ? NI_NOT_FOUND : connection->second->outputState();
    }
    return m_transport.outputState(target);
}

void NetGatewayNode::endRouteInput(uint64_t id, uint64_t sender, int32_t reason)
{
    const auto found = m_routes.find(id);
    if (found == m_routes.end())
    {
        return;
    }
    NetGatewayNodeRoute& route = *found->second;
    if (route.m_closeSender != 0)
    {
        if (route.m_closeSender != sender)
        {
            retire(id, UINT64_MAX, reason);
        }
        return;
    }
    const int32_t state = route.m_pending || m_stopping ? NI_OK : drainState(route, sender);
    if (state == NI_OK || state < 0)
    {
        retire(id, sender, reason < 0 ? reason : state);
        return;
    }
    try
    {
        m_closingRoutes.insert(id);
    }
    catch (...)
    {
        retire(id, sender, reason < 0 ? reason : NI_NO_MEMORY);
        return;
    }
    route.m_closeSender = sender;
    route.m_closeReason = reason;
    route.m_closeStarted = GatewayNodeNow();
    // 对方已经结束，发往该端的缓冲无法继续交付；发自该端的另一队列按 FIFO 排空。
    auto& undeliverable = sender == route.m_client ? route.m_reverseQueue : route.m_forwardQueue;
    for (const auto& record : undeliverable)
    {
        m_recordBytes -= record->m_size;
    }
    undeliverable.clear();
    NetExecution::progress();
}

void NetGatewayNode::pollClosingRoute(uint64_t id, const NetGatewayNodeRoute& route)
{
    const uint64_t elapsed = GatewayNodeNow() - route.m_closeStarted;
    const int32_t state = elapsed >= m_policy.m_closeDrainMs ? NI_TIMEOUT : drainState(route, route.m_closeSender);
    if (state <= NI_OK)
    {
        retire(id, route.m_closeSender, route.m_closeReason < 0 ? route.m_closeReason : state);
    }
    else
    {
        NetExecution::deadline(m_policy.m_closeDrainMs, elapsed);
    }
}

void NetGatewayNode::flushClosingRoutes()
{
    for (auto item = m_closingRoutes.begin(); item != m_closingRoutes.end();)
    {
        const uint64_t id = *item++;
        pollClosingRoute(id, *m_routes.find(id)->second);
    }
}

void NetGatewayNode::retire(uint64_t id, uint64_t sender, int32_t reason)
{
    const auto found = m_routes.find(id);
    if (found == m_routes.end())
    {
        return;
    }
    // 只快照通知需要的标量，不能为关闭操作复制含正文的deque或依赖其移动分配。
    const NetGatewayNodeRoute& route = *found->second;
    const uint64_t peers[2] = {route.m_client, route.m_service};
    const uint64_t channels[2] = {route.m_clientChannel, route.m_serviceChannel};
    const bool pending = route.m_pending;
    const bool unsentOpen = pending && route.m_serviceOpening;
    const uint64_t remoteRequest = route.m_remoteRequest;
    const NetInterfaceFrame original = route.m_original;
    for (const auto& bytes : route.m_forwardQueue)
    {
        m_recordBytes -= bytes->m_size;
    }
    for (const auto& bytes : route.m_reverseQueue)
    {
        m_recordBytes -= bytes->m_size;
    }
    m_routes.erase(found);
    m_closingRoutes.erase(id);
    m_channels.erase(std::make_pair(peers[0], channels[0]));
    m_channels.erase(std::make_pair(peers[1], channels[1]));
    if (pending)
    {
        m_pendingOpens.erase(std::make_pair(peers[1], remoteRequest));
    }
    const auto service = m_peers.find(peers[1]);
    if (unsentOpen && service != m_peers.end())
    {
        // 取消本地 FIFO 内的 OPEN，先让出槽位供请求方的失败回执使用。仅未提交的开通收尾走此路径。
        auto& controls = service->second.m_controls;
        /** 在控制队列中匹配本次尚未提交的 OPEN
        @param [in] control 队列持有的有效控制记录
        @return 记录归属被关闭路由 id 时为 true
        */
        const auto queued = std::find_if(controls.begin(), controls.end(), [id](const NetObjectReference<NetGatewayNodeControl>& control)
        {
            return control->m_openRoute == id;
        });
        if (queued != controls.end())
        {
            if (queued == controls.begin())
            {
                service->second.m_controlBlocked = false;
                service->second.m_blockedSince = 0;
                controls.pop_front();
            }
            else
            {
                controls.erase(queued);
            }
        }
    }
    if (service != m_peers.end() && service->second.m_active != 0)
    {
        --service->second.m_active;
        if (service->second.m_serviceReady && !service->second.m_closing)
        {
            m_meshDirty = true;
        }
    }
    // 所有内部资源与额度先无分配归还。通知无法分配时关闭对应物理代次，
    // 不得从终态回调抛出后留下半清理路由或让另一侧继续使用旧通道。
    if (pending && !m_stopping && sender != peers[0] && sender != UINT64_MAX)
    {
        const auto client = m_peers.find(peers[0]);
        if (client != m_peers.end() && !client->second.m_closing)
        {
            try
            {
                const int32_t sent = reply(peers[0], original, reason < 0 ? reason : NI_TRUNCATED);
                if (sent != NI_OK)
                {
                    close(peers[0], sent);
                }
            }
            catch (const std::bad_alloc&)
            {
                close(peers[0], NI_NO_MEMORY);
            }
            catch (...)
            {
                close(peers[0], NI_INVALID_STATE);
            }
        }
    }
    if (unsentOpen)
    {
        return;
    } // 对端尚未获知该通道。
    for (uint32_t index = 0; index < 2; ++index)
    {
        if (m_stopping || sender == UINT64_MAX || peers[index] == sender || (pending && index == 0))
        {
            continue;
        }
        const auto peer = m_peers.find(peers[index]);
        if (peer == m_peers.end() || peer->second.m_closing)
        {
            continue;
        }
        try
        {
            ProtoMessage message;
            message.setKeyValue(NI_GATEWAY_CHANNEL, Variant(littleEndian(channels[index])));
            message.setKeyValue(NI_GATEWAY_REASON, Variant(littleEndian(reason)));
            std::string bytes;
            NetInterfaceFrame event = {};
            event.m_kind = NI_EVENT;
            event.m_messageType = NI_GATEWAY_CHANNEL_CLOSE;
            const int32_t encoded = GatewayNodeSerialize(message, bytes);
            const int32_t sent = encoded == NI_OK ? queueControl(peers[index], event, bytes) : encoded;
            if (sent != NI_OK)
            {
                close(peers[index], sent);
            }
        }
        catch (const std::bad_alloc&)
        {
            close(peers[index], NI_NO_MEMORY);
        }
        catch (...)
        {
            close(peers[index], NI_INVALID_STATE);
        }
    }
}

void NetGatewayNode::onLinkClosed(uint64_t peer, int32_t reason)
{
    const auto owner = m_peers.find(peer);
    if (owner != m_peers.end())
    {
        if (!owner->second.m_closing && owner->second.m_serviceReady)
        {
            m_meshDirty = true;
        }
        owner->second.m_closing = true;
    }
    const auto end = m_channels.end();
    auto low = m_channels.lower_bound(std::make_pair(peer, UINT64_C(0)));
    if (low != end && low->first.first == peer)
    {
        // open 按创建次序分配通道。本机服务承接的通道带最高位；节点的两个方向按名称分用次高位。
        // 公网客户端只发起通道，编号也严格递增。按路由号归并两个各自有序的区间，保留通知顺序。
        const uint64_t split = (peer & kGatewayLocalPeer) != 0 ? kGatewayLocalPeer : kGatewayOutboundPeer;
        auto high = low;
        if (low->first.second >= split)
        {
            low = end;
        }
        else
        {
            high = m_channels.lower_bound(std::make_pair(peer, split));
            if (high != end && high->first.first != peer)
            {
                high = end;
            }
        }
        while (low != end || high != end)
        {
            const bool fromLow = high == end || (low != end && low->second < high->second);
            auto& channel = fromLow ? low : high;
            const uint64_t routeId = channel->second;
            ++channel;
            // 收尾可能删除当前路由的两端索引，也可能延后排空。越界游标在回调前即归为 end。
            if (channel != end && (channel->first.first != peer || (fromLow && channel->first.second >= split)))
            {
                channel = end;
            }
            endRouteInput(routeId, peer, reason);
        }
    }
    m_peers.erase(peer);
}

NetInterfaceDirectoryPoint NetGatewayNode::self() const
{
    NetInterfaceDirectoryPoint point;
    point.m_name = m_name;
    point.m_address = m_advertise;
    point.m_port = localPort();
    point.m_capacity = m_capacity;
    point.m_boot = m_boot;
    return point;
}

int32_t NetGatewayNode::addSeed(const std::string& address, uint32_t port)
{
    if (m_stopping || !m_policy.valid() || port == 0 || port > 65535)
    {
        return NI_INVALID_ARGUMENT;
    }
    try
    {
        const std::string normalized = NetGatewaySeeds::canonicalAddress(address);
        return normalized.empty() ? NI_INVALID_ARGUMENT : addCanonicalSeed(std::make_pair(normalized, port));
    }
    catch (...) { return NI_NO_MEMORY; }
}

int32_t NetGatewayNode::addSeeds(const NetGatewaySeeds& seeds)
{
    if (m_stopping || !m_policy.valid())
    {
        return NI_INVALID_ARGUMENT;
    }
    for (const auto& key : seeds.endpoints())
    {
        const int32_t status = addCanonicalSeed(key);
        if (status != NI_OK)
        {
            return status;
        }
    }
    return NI_OK;
}

int32_t NetGatewayNode::addCanonicalSeed(const std::pair<std::string, uint32_t>& key)
{
    try
    {
        auto candidate = m_candidates.find(key);
        if (candidate == m_candidates.end())
        {
            NetObjectReference<NetGatewayNodeCandidate> record;
            const int32_t allocated = m_candidatePool->create(record, m_policy.m_retryInitialMs);
            if (allocated != NI_OK)
            {
                return allocated;
            }
            candidate = m_candidates.insert(std::make_pair(key, record)).first;
        }
        // 允许将已学习的候选提升为固定种子，重复配置不创建额外条目。
        candidate->second->m_seed = true;
        return NI_OK;
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

int32_t NetGatewayNode::configureCache(const std::string& path)
{
    if (m_stopping || !m_receiving || m_cacheEnabled)
    {
        return NI_INVALID_STATE;
    }
    if (path.size() > kNetGatewayCacheWritablePathBytes)
    {
        return NI_INVALID_ARGUMENT;
    }
    const int32_t opened = m_cache.open(path);
    m_cacheEnabled = opened == NI_OK;
    return opened;
}

/** 计算成员或退役代次到期时刻
@param [in] seen,lifetime 最近出现的单调毫秒及有效的非零保留期
@return 可表示的到期毫秒，超出单调时钟范围时返回零
*/
static uint64_t GatewayNodeMemberExpiry(uint64_t seen, uint32_t lifetime)
{
    return lifetime > UINT64_MAX - seen ? 0 : seen + lifetime;
}

/** 比较可达期限，零表示不安排唤醒
@param [in] until,current 候选期限及当前安排的期限
@return 候选期限可达且应先于当前安排时为 true
*/
static bool GatewayNodeEarlierExpiry(uint64_t until, uint64_t current)
{
    return until != 0 && (current == 0 || until < current);
}

void NetGatewayNode::scheduleMemberExpiry(uint64_t until, uint64_t now)
{
    if (GatewayNodeEarlierExpiry(until, m_memberExpiry))
    {
        m_memberExpiry = until;
        NetExecution::deadline(until, now);
    }
}

void NetGatewayNode::refreshMember(NetGatewayNodeMember& member, const NetInterfaceDirectoryPoint& point, bool verified)
{
    const bool identityChanged = member.m_point.m_boot != point.m_boot || member.m_point.m_name != point.m_name;
    if (identityChanged || member.m_point.m_capacity != point.m_capacity)
    {
        m_cacheDirty = true;
    }
    if (identityChanged)
    {
        member.m_revision = 0;
    }
    member.m_point.m_port = point.m_port;
    member.m_point.m_boot = point.m_boot;
    member.m_point.m_capacity = point.m_capacity;
    member.m_verified = verified;
    member.m_seen = GatewayNodeNow();
    scheduleMemberExpiry(GatewayNodeMemberExpiry(member.m_seen, m_policy.m_memberLifetimeMs), member.m_seen);
}

int32_t NetGatewayNode::remember(const NetInterfaceDirectoryPoint& point, bool verified)
{
    if (!NetInterfaceDirectory::valid(point))
    {
        return NI_PROTOCOL_ERROR;
    }
    if (point.m_name == m_name)
    {
        return NI_OK;
    }
    try
    {
        auto found = m_members.find(point.m_name);
        const bool knownAddress = found != m_members.end() && point.m_address == found->second->m_point.m_address;
        std::string normalized;
        if (!knownAddress)
        {
            normalized = NetGatewaySeeds::canonicalAddress(point.m_address);
        }
        const std::string& address = knownAddress ? point.m_address : normalized;
        if (address == m_advertise && point.m_port == localPort())
        {
            return verified ? NI_PROTOCOL_ERROR : NI_OK;
        }
        if (found != m_members.end() && !verified)
        {
            return NI_OK;
        }
        if (found != m_members.end() && found->second->m_point.m_port == point.m_port && found->second->m_point.m_address == address)
        {
            // 已登记的同名同端点保有唯一候选，只刷新快照状态和期限。
            refreshMember(*found->second, point, verified);
            return NI_OK;
        }
        auto displaced = m_members.end();
        for (auto item = m_members.begin(); item != m_members.end(); ++item)
        {
            if (item->first != point.m_name && item->second->m_point.m_address == address &&
                item->second->m_point.m_port == point.m_port)
            {
                if (!verified)
                {
                    return NI_OK;
                }
                displaced = item;
                break;
            }
        }
        // 两个物理池和两个索引都准备成功后才发布身份，失败不删除旧身份或留下半条成员。
        NetInterfaceDirectoryPoint prepared = point;
        prepared.m_address = address;
        std::string expectedName = point.m_name;
        const auto key = std::make_pair(address, point.m_port);
        auto candidate = m_candidates.find(key);
        NetObjectReference<NetGatewayNodeMember> memberRecord;
        NetObjectReference<NetGatewayNodeCandidate> candidateRecord;
        const bool insertedMember = found == m_members.end();
        auto oldCandidate = m_candidates.end();
        if (!insertedMember)
        {
            oldCandidate = m_candidates.find(std::make_pair(found->second->m_point.m_address, found->second->m_point.m_port));
            if (oldCandidate != m_candidates.end() && oldCandidate->second->m_seed)
            {
                oldCandidate = m_candidates.end();
            }
        }
        if (insertedMember && displaced != m_members.end())
        {
            memberRecord = displaced->second;
        }
        else if (insertedMember)
        {
            const int32_t allocated = m_memberPool->create(memberRecord);
            if (allocated != NI_OK)
            {
                return allocated;
            }
        }
        if (candidate == m_candidates.end() && oldCandidate != m_candidates.end())
        {
            candidateRecord = oldCandidate->second;
        }
        else if (candidate == m_candidates.end())
        {
            const int32_t allocated = m_candidatePool->create(candidateRecord, m_policy.m_retryInitialMs);
            if (allocated != NI_OK)
            {
                return allocated;
            }
        }
        if (insertedMember)
        {
            found = m_members.insert(std::make_pair(point.m_name, memberRecord)).first;
        }
        try
        {
            if (candidate == m_candidates.end())
            {
                candidate = m_candidates.insert(std::make_pair(key, candidateRecord)).first;
            }
        }
        catch (...)
        {
            if (insertedMember)
            {
                m_members.erase(found);
            }
            return NI_NO_MEMORY;
        }
        NetInterfaceDirectoryPoint& previous = found->second->m_point;
        if (previous.m_address != address || previous.m_port != point.m_port)
        {
            m_cacheDirty = true;
        }
        refreshMember(*found->second, point, verified);
        previous.m_name.swap(prepared.m_name);
        previous.m_address.swap(prepared.m_address);
        candidate->second->m_expectedName.swap(expectedName);
        if (displaced != m_members.end())
        {
            m_members.erase(displaced);
        }
        if (oldCandidate != m_candidates.end())
        {
            if (oldCandidate->second.get() == candidate->second.get())
            {
                candidate->second->m_retryAt = 0;
                candidate->second->m_delay = m_policy.m_retryInitialMs;
            }
            m_candidates.erase(oldCandidate);
        }
        return NI_OK;
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

/** 将节点转换成 SDK 值记录，保留固定字符串的边界及原始字段
@param [in] point 网关持有的节点
@param [out] record 成功得到一项 v1 节点值
@return 文本可无损表达时为 true
*/
static bool GatewayNodeDirectoryRecord(const NetInterfaceDirectoryPoint& point, NetInterfaceDirectoryNodeData& record)
{
    if (point.m_name.size() >= sizeof(record.m_name) || point.m_address.size() >= sizeof(record.m_address) ||
        point.m_name.find('\0') != std::string::npos || point.m_address.find('\0') != std::string::npos)
    {
        return false;
    }
    record.m_structSize = sizeof(record);
    record.m_version = 1;
    std::memcpy(record.m_name, point.m_name.c_str(), point.m_name.size() + 1);
    std::memcpy(record.m_address, point.m_address.c_str(), point.m_address.size() + 1);
    record.m_port = point.m_port;
    record.m_capacity = point.m_capacity;
    record.m_boot = point.m_boot;
    return true;
}

/** 使用 SDK 的固定缓冲接口编码节点发现表
@param [in] records,count v1 值数组和条数
@param [out] output 成功取得不超过单帧预算的正文
@return SDK 编码状态，输出分配失败为 NI_NO_MEMORY
*/
static int32_t GatewayNodeEncodeDirectory(const NetInterfaceDirectoryNodeData* records, uint32_t count, std::string& output)
{
    uint8_t bytes[NET_INTERFACE_DIRECTORY_BYTES];
    uint32_t size = 0;
    const int32_t encoded = NetInterface::directoryEncodeNodes(records, count, bytes, sizeof(bytes), &size);
    if (encoded == NI_OK)
    {
        try { output.assign(reinterpret_cast<const char*>(bytes), size); }
        catch (...) { return NI_NO_MEMORY; }
    }
    return encoded;
}

/** 解析完整发现帧；SDK 持有解析句柄，网关持有节点和字符串
@param [in] frame 回调期间借用的完整管理帧
@param [out] points 成功取得完整候选表
@return SDK 解析结果或本地分配错误
*/
static int32_t GatewayNodeParseDirectory(const NetInterfaceFrame& frame, std::vector<NetInterfaceDirectoryPoint>& points)
{
    NetInterfaceDirectoryHandle handle = nullptr;
    const int32_t opened = NetInterface::directoryCreate(frame.m_payload, frame.m_payloadSize, &handle);
    if (opened != NI_OK)
    {
        return opened;
    }
    std::unique_ptr<NetInterfaceDirectoryOpaque, decltype(&NetInterface::directoryDestroy)> owner(handle, NetInterface::directoryDestroy);
    uint32_t count = 0;
    const int32_t measured = NetInterface::directoryCount(handle, &count);
    if (measured != NI_OK)
    {
        return measured;
    }
    try
    {
        std::vector<NetInterfaceDirectoryPoint> parsed(count);
        for (uint32_t index = 0; index < count; ++index)
        {
            NetInterfaceDirectoryNodeData node = {};
            uint32_t fields[4];
            const int32_t copied = NetInterface::directoryNode(handle, index, node.m_name, sizeof(node.m_name),
                node.m_address, sizeof(node.m_address), fields);
            if (copied != NI_OK)
            {
                return copied;
            }
            parsed[index].m_name = node.m_name;
            parsed[index].m_address = node.m_address;
            parsed[index].m_port = fields[0];
            parsed[index].m_capacity = fields[1];
            parsed[index].m_boot = (static_cast<uint64_t>(fields[3]) << 32) | fields[2];
        }
        points.swap(parsed);
        return NI_OK;
    }
    catch (...) { return NI_NO_MEMORY; }
}

int32_t NetGatewayNode::publishDirectory(const NetInterfaceDirectoryPoint& own, std::string& after,
    uint64_t peer, const NetInterfaceFrame* request)
try
{
    // 单凭定宽节点名即可给候选数量设上界。一次请求不会复制整个大型拓扑。
    const size_t limit = NET_INTERFACE_DIRECTORY_BYTES / NET_INTERFACE_DIRECTORY_NAME_BYTES;
    const size_t count = (std::min)(m_members.size(), limit - 1);
    std::vector<NetInterfaceDirectoryNodeData> points(count + 1);
    if (!GatewayNodeDirectoryRecord(own, points[0]))
    {
        return NI_INVALID_ARGUMENT;
    }
    auto item = m_members.upper_bound(after);
    for (size_t index = 0; index < count; ++index)
    {
        if (item == m_members.end())
        {
            item = m_members.begin();
        }
        if (!GatewayNodeDirectoryRecord(item->second->m_point, points[index + 1]))
        {
            return NI_INVALID_ARGUMENT;
        }
        ++item;
    }
    std::string next;
    for (;;)
    {
        const uint32_t size = static_cast<uint32_t>(points.size());
        // 先准备游标，接纳后的提交只交换已有字符串。
        if (size > 1)
        {
            next.assign(points.back().m_name);
        }
        int32_t result;
        if (request)
        {
            std::string bytes;
            result = GatewayNodeEncodeDirectory(points.data(), size, bytes);
            if (result == NI_OK)
            {
                // 目录编码器已经写入成功状态。控制池背压须重试同一页，不能缩短目录。
                NetInterfaceFrame response = *request;
                response.m_kind = NI_RESPONSE;
                const int32_t queued = queueControl(peer, response, bytes);
                if (queued != NI_OK)
                {
                    return queued;
                }
            }
        }
        else
        {
            // 缓存入口校验同一目录正文上限，再封装时间戳和摘要。
            result = m_cache.queue(points.data(), size);
        }
        if (result == NI_OK && size > 1)
        {
            after.swap(next);
        }
        if (result != NI_LIMIT_EXCEEDED || size == 1)
        {
            return result;
        }
        // 从末尾折半仍保留连续顺序，下次从本次实际收录的末项继续。
        points.resize(1 + (points.size() - 1) / 2);
    }
}
catch (...)
{
    return NI_NO_MEMORY;
}

int32_t NetGatewayNode::registerService(const NetInterfaceDirectoryPoint& own, uint64_t peer,
    const NetInterfaceFrame& frame, const NetGatewayNodeService& service)
{
    std::string bytes;
    const int32_t encoded = encodeSnapshot(own, peer, &service, bytes);
    const int32_t queued = reply(peer, frame, encoded);
    if (encoded == NI_OK && queued == NI_OK)
    {
        NetGatewayNodePeer& target = m_peers.find(peer)->second;
        target.m_capacity = service.m_capacity;
        target.m_window = service.m_window;
        target.m_weight = service.m_weight;
        target.m_serviceReady = true;
        m_meshDirty = true;
    }
    return queued;
}

int32_t NetGatewayNode::encodeSnapshot(const NetInterfaceDirectoryPoint& own, uint64_t registering,
    const NetGatewayNodeService* service, std::string& bytes) const
try
{
    NetInterfaceDirectoryNodeData record = {};
    if (!GatewayNodeDirectoryRecord(own, record))
    {
        return NI_INVALID_ARGUMENT;
    }
    const int32_t directoryResult = GatewayNodeEncodeDirectory(&record, 1, bytes);
    if (directoryResult != NI_OK)
    {
        return directoryResult;
    }
    ProtoMessage message;
    if (!message.from(bytes))
    {
        return NI_PROTOCOL_ERROR;
    }
    uint32_t count = 0;
    for (const auto& item : m_peers)
    {
        const NetGatewayNodePeer& peer = item.second;
        const bool adding = item.first == registering && service != nullptr;
        if ((!peer.m_serviceReady && !adding) || peer.m_closing || (item.first & kGatewayLocalPeer) == 0)
        {
            continue;
        }
        if (++count >= INT32_MAX)
        {
            return NI_LIMIT_EXCEEDED;
        }
        const int32_t group = static_cast<int32_t>(count + 1);
        message.setKeyValue(NI_GATEWAY_INSTANCE, Variant(littleEndian(item.first & ~kGatewayLocalPeer)), group);
        message.setKeyValue(NI_GATEWAY_TARGET_PRODUCT, Variant(littleEndian(static_cast<uint64_t>(peer.m_product))), group);
        message.setKeyValue(NI_GATEWAY_WINDOW, Variant(littleEndian(static_cast<int32_t>(adding ? service->m_window : peer.m_window))), group);
        message.setKeyValue(NI_GATEWAY_CAPACITY, Variant(littleEndian(static_cast<uint64_t>(adding ? service->m_capacity : peer.m_capacity))), group);
        message.setKeyValue(NI_GATEWAY_WEIGHT, Variant(littleEndian(static_cast<int32_t>(adding ? service->m_weight : peer.m_weight))), group);
        message.setKeyValue(NI_GATEWAY_ACTIVE, Variant(littleEndian(static_cast<uint64_t>(peer.m_active))), group);
    }
    message.setKeyValue(NI_GATEWAY_SERVICE_COUNT, Variant(littleEndian(static_cast<int32_t>(count))));
    const int32_t serialized = GatewayNodeSerialize(message, bytes);
    if (serialized != NI_OK)
    {
        return serialized;
    }
    return bytes.size() > NET_INTERFACE_DIRECTORY_BYTES || m_snapshotRevision == UINT64_MAX ? NI_LIMIT_EXCEEDED : NI_OK;
}
catch (...)
{
    return NI_NO_MEMORY;
}

int32_t NetGatewayNode::buildSnapshot()
try
{
    if (m_snapshotRevision == UINT64_MAX)
    {
        return NI_LIMIT_EXCEEDED;
    }
    if (m_meshDirty || m_snapshotRetry || m_snapshot.empty())
    {
        std::string bytes;
        const int32_t result = encodeSnapshot(self(), 0, nullptr, bytes);
        if (result != NI_OK)
        {
            return result;
        }
        m_snapshot.swap(bytes);
    }
    ++m_snapshotRevision;
    m_snapshotAt = GatewayNodeNow();
    return NI_OK;
}
catch (...)
{
    return NI_NO_MEMORY;
}

bool NetGatewayNode::snapshot(uint64_t peer, const NetInterfaceFrame& frame)
{
    auto source = m_peers.find(peer);
    NetInterfaceDirectoryNodeData record = {};
    record.m_structSize = sizeof(record);
    record.m_version = 1;
    ProtoMessage message;
    uint64_t count = 0;
    if (source == m_peers.end() || source->second.m_role != NI_LINK_NODE || frame.m_kind != NI_EVENT || frame.m_productId != 0 ||
        frame.m_requestId == 0 || frame.m_requestId <= source->second.m_snapshotRevision || frame.m_payloadSize == 0 ||
        frame.m_payload == nullptr || frame.m_payloadSize > NET_INTERFACE_DIRECTORY_BYTES ||
        !message.from(frame.m_payload, frame.m_payloadSize))
    {
        close(peer, NI_PROTOCOL_ERROR);
        return true;
    }
    const int32_t decoded = NetInterfaceDirectory::readSingleNode(message, record);
    if (decoded != NI_OK ||
        record.m_name != source->second.m_name || record.m_name == m_name ||
        !NetInterfaceDirectory::number(message, NI_GATEWAY_SERVICE_COUNT, count) || count > frame.m_payloadSize)
    {
        close(peer, decoded == NI_NO_MEMORY ? NI_NO_MEMORY : NI_PROTOCOL_ERROR);
        return true;
    }
    if (source->second.m_closing)
    {
        return true;
    }
    NetInterfaceDirectoryPoint point;
    point.m_name = record.m_name;
    point.m_address = NetGatewaySeeds::canonicalAddress(record.m_address);
    point.m_port = record.m_port;
    point.m_capacity = record.m_capacity;
    point.m_boot = record.m_boot;
    if (source->second.m_knownBoot != 0 && source->second.m_knownBoot != point.m_boot)
    {
        close(peer, NI_PROTOCOL_ERROR);
        return true;
    }
    const uint64_t now = GatewayNodeNow();
    const auto retired = m_retiredBoots.find(std::make_pair(point.m_name, point.m_boot));
    if (retired != m_retiredBoots.end())
    {
        if (*retired->second == 0 || now < *retired->second)
        {
            close(peer, NI_CANCELLED);
            return true;
        }
        m_retiredBoots.erase(retired);
    }
    const auto previous = m_members.find(point.m_name);
    uint64_t previousBoot = 0;
    uint64_t floor = source->second.m_revisionFloor;
    if (previous != m_members.end() && previous->second->m_verified)
    {
        previousBoot = previous->second->m_point.m_boot;
        if (previousBoot == point.m_boot)
        {
            floor = (std::max)(floor, previous->second->m_revision);
        }
    }
    else
    {
        // 成员可比服务快照更早到期，已经认证且还在场的连接仍约束新来的同名链路。
        for (const auto& entry : m_peers)
        {
            const NetGatewayNodePeer& link = entry.second;
            if (link.m_role == NI_LINK_NODE && !link.m_closing && link.m_name == point.m_name && link.m_knownBoot != 0)
            {
                previousBoot = link.m_knownBoot;
                if (link.m_knownBoot == point.m_boot)
                {
                    floor = (std::max)(floor, link.m_revisionFloor);
                }
            }
        }
    }
    const bool sameBoot = previousBoot == point.m_boot;
    if (frame.m_requestId < floor)
    {
        // 迟到的同代快照只消耗本连接上的序号，不续期成员、服务或缓存。
        source->second.m_snapshotRevision = frame.m_requestId;
        source->second.m_knownBoot = point.m_boot;
        source->second.m_revisionFloor = floor;
        return true;
    }
    std::vector<NetGatewayNodeService> services;
    std::set<uint64_t> instances;
    for (int32_t group = 2; group < static_cast<int32_t>(count + 2); ++group)
    {
        NetGatewayNodeService service;
        uint64_t product = 0;
        uint64_t capacity = 0;
        uint64_t weight = 0;
        uint64_t active = 0;
        if (!NetInterfaceDirectory::number(message, NI_GATEWAY_INSTANCE, service.m_instance, group) || service.m_instance == 0 ||
            service.m_instance >= kGatewayOutboundPeer || !instances.insert(service.m_instance).second ||
            !NetInterfaceDirectory::number(message, NI_GATEWAY_TARGET_PRODUCT, product, group) || product > UINT32_MAX ||
            !NetInterfaceDirectory::number(message, NI_GATEWAY_CAPACITY, capacity, group) || capacity == 0 || capacity > UINT32_MAX ||
            NetInterfaceCredit::window(message, service.m_window, group) != NI_OK || !NetInterfaceDirectory::number(message, NI_GATEWAY_WEIGHT, weight, group) || weight == 0 || weight > 1000 ||
            !NetInterfaceDirectory::number(message, NI_GATEWAY_ACTIVE, active, group) || active > capacity)
        {
            close(peer, NI_PROTOCOL_ERROR);
            return true;
        }
        service.m_product = static_cast<uint32_t>(product);
        service.m_capacity = static_cast<uint32_t>(capacity);
        service.m_weight = static_cast<uint32_t>(weight);
        service.m_active = static_cast<uint32_t>(active);
        services.push_back(service);
    }
    auto retirement = m_retiredBoots.end();
    if (!sameBoot && previousBoot != 0)
    {
        NetObjectReference<uint64_t> until;
        const int32_t allocated = m_retiredBootPool->create(until, GatewayNodeMemberExpiry(now, m_policy.m_memberLifetimeMs));
        if (allocated != NI_OK)
        {
            close(peer, allocated);
            return true;
        }
        const auto inserted = m_retiredBoots.emplace(std::make_pair(point.m_name, previousBoot), until);
        if (inserted.second)
        {
            retirement = inserted.first;
        }
    }
    const int32_t remembered = remember(point, true);
    if (remembered != NI_OK)
    {
        if (retirement != m_retiredBoots.end())
        {
            m_retiredBoots.erase(retirement);
        }
        close(peer, remembered);
        return true;
    }
    if (retirement != m_retiredBoots.end())
    {
        scheduleMemberExpiry(*retirement->second, now);
    }
    NetGatewayNodeMember& member = *m_members.find(point.m_name)->second;
    member.m_revision = frame.m_requestId;
    // 一个认证物理连接只属于一次启动。将看到的新下限同步给当前连接，成员到期也不能复活旧消息。
    for (auto& entry : m_peers)
    {
        NetGatewayNodePeer& link = entry.second;
        if (link.m_role != NI_LINK_NODE || link.m_name != point.m_name || link.m_closing)
        {
            continue;
        }
        if (link.m_knownBoot != 0 && link.m_knownBoot != point.m_boot)
        {
            close(entry.first, NI_CANCELLED);
            continue;
        }
        if (!sameBoot || entry.first == peer || link.m_snapshotRevision != 0)
        {
            link.m_knownBoot = point.m_boot;
            link.m_revisionFloor = frame.m_requestId;
        }
        if (link.m_snapshotRevision < frame.m_requestId)
        {
            link.m_remoteServices.clear();
            link.m_snapshotReceived = 0;
        }
    }
    NetInterfaceDirectoryPoint& owner = source->second.m_node;
    owner.m_name.swap(point.m_name);
    owner.m_address.swap(point.m_address);
    owner.m_port = point.m_port;
    owner.m_capacity = point.m_capacity;
    owner.m_boot = point.m_boot;
    source->second.m_remoteServices.swap(services);
    source->second.m_snapshotReceived = GatewayNodeNow();
    source->second.m_snapshotRevision = frame.m_requestId;
    return true;
}

bool NetGatewayNode::meshResponse(uint64_t peer, const NetInterfaceFrame& frame, uint64_t now)
{
    auto source = m_peers.find(peer);
    if (source == m_peers.end() || source->second.m_role != NI_LINK_NODE || frame.m_kind != NI_RESPONSE ||
        frame.m_productId != 0 || frame.m_requestId == 0) { close(peer, NI_PROTOCOL_ERROR); return true; }
    const auto key = std::make_pair(peer, frame.m_requestId);
    if (frame.m_requestId == source->second.m_discoverRequest)
    {
        if (source->second.m_discoverQueued || frame.m_messageType != NI_GATEWAY_DISCOVER)
        {
            close(peer, NI_PROTOCOL_ERROR);
            return true;
        }
        // 本轮先分派运输输入，再扫描超时。迟到回应不能导入目录或清除等待项。
        if (now - source->second.m_discoverAt >= m_policy.m_discoveryTimeoutMs)
        {
            close(peer, NI_TIMEOUT);
            return true;
        }
        std::vector<NetInterfaceDirectoryPoint> points;
        const int32_t parsed = GatewayNodeParseDirectory(frame, points);
        if (parsed != NI_OK)
        {
            close(peer, parsed == NI_NO_MEMORY ? NI_NO_MEMORY : NI_PROTOCOL_ERROR);
            return true;
        }
        for (const auto& point : points)
        {
            const int32_t result = remember(point, false);
            if (result != NI_OK && result != NI_LIMIT_EXCEEDED)
            {
                close(peer, result);
                return true;
            }
        }
        source->second.m_discoverRequest = 0;
        return true;
    }
    const auto pending = m_pendingOpens.find(key);
    if (pending == m_pendingOpens.end() && frame.m_requestId <= source->second.m_outRequest &&
        (frame.m_messageType == NI_GATEWAY_DISCOVER || frame.m_messageType == NI_GATEWAY_MESH_OPEN))
    {
        // 只丢弃本代次已过期的管理回应；活跃关联、未来号和命令仍严格核验。
        return true;
    }
    if (frame.m_messageType != NI_GATEWAY_MESH_OPEN || pending == m_pendingOpens.end())
    {
        close(peer, NI_PROTOCOL_ERROR);
        return true;
    }
    auto found = m_routes.find(pending->second);
    if (found == m_routes.end() || !found->second->m_pending)
    {
        close(peer, NI_PROTOCOL_ERROR);
        return true;
    }
    NetGatewayNodeRoute& route = *found->second;
    if (now >= route.m_deadline)
    {
        retire(found->first, 0, NI_TIMEOUT);
        return true;
    }
    ProtoMessage response;
    uint64_t channel = 0;
    uint64_t instance = 0;
    uint64_t boot = 0;
    uint64_t loadRevision = 0;
    if (frame.m_payloadSize == 0 || !response.from(frame.m_payload, frame.m_payloadSize) ||
        !response.hasResponseStatus())
    {
        close(peer, NI_PROTOCOL_ERROR);
        return true;
    }
    const Variant* nodeName = response.findValue(NI_GATEWAY_NODE_ID);
    if (response.getCode() == NI_OK &&
        (!NetInterfaceDirectory::number(response, NI_GATEWAY_CHANNEL, channel) || channel != route.m_serviceChannel ||
         !NetInterfaceDirectory::number(response, NI_GATEWAY_INSTANCE, instance) || instance != route.m_instance ||
         !NetInterfaceDirectory::number(response, NI_GATEWAY_BOOT, boot) || boot != route.m_boot ||
         !NetInterfaceDirectory::number(response, NI_GATEWAY_LOAD_REVISION, loadRevision) || loadRevision == 0 ||
         nodeName == nullptr || nodeName->type() != Variant::STRING || nodeName->size() != source->second.m_name.size() ||
         std::memcmp(nodeName->data(), source->second.m_name.data(), nodeName->size()) != 0))
    {
        close(peer, NI_PROTOCOL_ERROR);
        return true;
    }
    uint32_t window = 0;
    if (response.getCode() == NI_OK && (NetInterfaceCredit::window(response, window) != NI_OK ||
        window > route.m_clientWindow.capacity() || route.m_clientWindow.configure(window) != NI_OK ||
        route.m_serviceWindow.configure(window) != NI_OK)) { close(peer, NI_PROTOCOL_ERROR); return true; }
    response.setKeyValue(NI_GATEWAY_CHANNEL, Variant(littleEndian(route.m_clientChannel)));
    std::string bytes;
    const int32_t serialized = GatewayNodeSerialize(response, bytes);
    if (serialized != NI_OK)
    {
        close(peer, serialized);
        return true;
    }
    NetInterfaceFrame forwarded = route.m_original;
    forwarded.m_kind = NI_RESPONSE;
    const int32_t sent = queueControl(route.m_client, forwarded, bytes);
    if (sent == NI_LIMIT_EXCEEDED)
    {
        return false;
    }
    if (sent != NI_OK)
    {
        close(route.m_client, sent);
        return true;
    }
    m_pendingOpens.erase(pending);
    if (response.getCode() == NI_OK)
    {
        m_peers.find(route.m_client)->second.m_controls.back()->m_openRoute = found->first;
        route.m_loadRevision = loadRevision;
        route.m_pending = false;
    }
    else
    {
        retire(found->first, UINT64_MAX, response.getCode());
    }
    return true;
}

bool NetGatewayNode::meshClose(uint64_t peer, const NetInterfaceFrame& frame)
{
    const auto source = m_peers.find(peer);
    ProtoMessage message;
    uint64_t channel = 0;
    Variant reason;
    if (source == m_peers.end() || frame.m_productId != 0 || frame.m_requestId != 0 ||
        frame.m_payloadSize == 0 || !message.from(frame.m_payload, frame.m_payloadSize) ||
        !NetInterfaceDirectory::number(message, NI_GATEWAY_CHANNEL, channel) ||
        !message.getKeyValue(NI_GATEWAY_REASON, reason) || reason.type() != Variant::INT32 ||
        littleEndian(static_cast<int32_t>(reason)) > 0)
    {
        close(peer, NI_PROTOCOL_ERROR);
        return true;
    }
    const auto index = m_channels.find(std::make_pair(peer, channel));
    if (index == m_channels.end())
    {
        if (!retired(peer, channel))
        {
            close(peer, NI_PROTOCOL_ERROR);
        }
    }
    else
    {
        endRouteInput(index->second, peer, littleEndian(static_cast<int32_t>(reason)));
    }
    return true;
}

void NetGatewayNode::retryCandidate(NetGatewayNodeCandidate& candidate, uint64_t now)
{
    uint32_t random = 0;
    if (NetTransport::randomBytes(reinterpret_cast<uint8_t*>(&random), sizeof(random)) != NI_OK)
    {
        random = 0;
    }
    const uint64_t delay = candidate.m_delay;
    const uint64_t jitter = (std::max)(UINT64_C(1), delay / 2 + random % delay);
    candidate.m_retryAt = now + (std::min<uint64_t>)(jitter, m_policy.m_retryMaxMs);
    candidate.m_delay = static_cast<uint32_t>((std::min<uint64_t>)(delay * 2, m_policy.m_retryMaxMs));
    NetExecution::deadline(candidate.m_retryAt, now);
}

void NetGatewayNode::updateCache(uint64_t now, int32_t storeStatus)
{
    const uint32_t interval = m_cacheFailed || storeStatus < 0 ? m_policy.m_cacheRetryMs : m_cacheDirty ?
        (std::min)(m_policy.m_cacheRefreshMs, m_policy.m_cacheCoalesceMs) : m_policy.m_cacheRefreshMs;
    if (m_cacheAttempted && now - m_cacheQueued < interval)
    {
        NetExecution::deadline(interval, now - m_cacheQueued);
        return;
    }
    m_cacheAttempted = true;
    m_cacheQueued = now;
    m_cacheFailed = true;
    try
    {
        if (publishDirectory(self(), m_cacheAfter, 0, nullptr) == NI_OK)
        {
            m_cacheFailed = false;
            m_cacheDirty = false;
        }
    }
    catch (...)
    {
        /* 构造本机目录项失败时保留原游标并按失败间隔重试。 */
    }
    NetExecution::deadline(m_cacheFailed || storeStatus < 0 ? m_policy.m_cacheRetryMs : m_policy.m_cacheRefreshMs, 0);
}

bool NetGatewayNode::candidateConnected(const std::pair<std::string, uint32_t>& endpoint,
    NetGatewayNodeCandidate& candidate) const
{
    /** 检查当前候选是否已有到同一地址和端口的拨号
    @param [in] dial 本节点持有的拨号连接
    @return 数值地址及端口均匹配时为 true
    */
    const auto matchesDial = [&](const NetGatewayNodeConnection& dial) -> bool
    {
        return dial.m_port == endpoint.second && dial.m_address == endpoint.first;
    };
    /** 核对远端认证名称或公布端点
    @param [in] peer 已登记的远端连接
    @return 存活节点链路与当前候选匹配时为 true
    */
    const auto matchesNode = [&](const NetGatewayNodePeer& peer) -> bool
    {
        return peer.m_role == NI_LINK_NODE && !peer.m_closing &&
            ((!candidate.m_expectedName.empty() && peer.m_name == candidate.m_expectedName) ||
             (peer.m_node.m_port == endpoint.second && peer.m_node.m_address == endpoint.first));
    };
    const uint64_t previous = candidate.m_matchedPeer;
    if (previous != 0)
    {
        if ((previous & kGatewayOutboundPeer) != 0)
        {
            const auto dial = m_outbound.find(previous);
            if (dial != m_outbound.end() && matchesDial(*dial->second))
            {
                return true;
            }
        }
        const auto peer = m_peers.find(previous);
        if (peer != m_peers.end() && matchesNode(peer->second))
        {
            return true;
        }
        candidate.m_matchedPeer = 0;
    }
    for (const auto& dial : m_outbound)
    {
        if (matchesDial(*dial.second))
        {
            candidate.m_matchedPeer = dial.first; return true;
        }
    }
    for (const auto& peer : m_peers)
    {
        if (matchesNode(peer.second))
        {
            candidate.m_matchedPeer = peer.first; return true;
        }
    }
    return false;
}

void NetGatewayNode::pollMeshControls(uint64_t now)
{
    auto next = m_nextMeshPeer ? m_peers.lower_bound(m_nextMeshPeer) : m_peers.begin();
    uint64_t resume = m_nextMeshPeer;
    bool blocked = false;
    for (size_t remaining = m_peers.size(); remaining != 0; --remaining)
    {
        if (next == m_peers.end())
        {
            next = m_peers.begin();
        }
        auto& item = *next++;
        NetGatewayNodePeer& peer = item.second;
        if (peer.m_role != NI_LINK_NODE || peer.m_closing)
        {
            continue;
        }
        bool discover = false;
        if (peer.m_discoverRequest != 0)
        {
            if (!peer.m_discoverQueued)
            {
                const uint64_t elapsed = now - peer.m_discoverAt;
                if (elapsed >= m_policy.m_discoveryTimeoutMs)
                {
                    close(item.first, NI_TIMEOUT);
                    continue;
                }
                NetExecution::deadline(m_policy.m_discoveryTimeoutMs, elapsed);
            }
        }
        else if (!peer.m_discoverySent || now - peer.m_discoverAt >= m_policy.m_discoveryIntervalMs)
        {
            discover = true;
        }
        else
        {
            NetExecution::deadline(m_policy.m_discoveryIntervalMs, now - peer.m_discoverAt);
        }
        const bool snapshot = !m_snapshot.empty() && peer.m_snapshotSent != m_snapshotRevision;
        if (!snapshot && !discover)
        {
            continue;
        }
        const bool discoveryFirst = peer.m_discoveryFirst;
        for (unsigned pass = 0; pass < 2; ++pass)
        {
            const bool request = pass == 0 ? discoveryFirst : !discoveryFirst;
            if (request ? !discover : !snapshot)
            {
                continue;
            }
            if (request && peer.m_outRequest == UINT64_MAX)
            {
                close(item.first, NI_LIMIT_EXCEEDED);
                break;
            }
            NetInterfaceFrame frame = {};
            frame.m_kind = request ? NI_REQUEST : NI_EVENT;
            frame.m_messageType = request ? NI_GATEWAY_DISCOVER : NI_GATEWAY_NODE_SNAPSHOT;
            frame.m_requestId = request ? peer.m_outRequest + 1 : m_snapshotRevision;
            const int32_t queued = request ? queueControl(item.first, frame, "") : queueControl(item.first, frame, m_snapshot);
            if (queued != NI_OK)
            {
                blocked = blocked || queued == NI_LIMIT_EXCEEDED;
                continue;
            }
            if (request)
            {
                peer.m_outRequest = frame.m_requestId;
                peer.m_discoverRequest = frame.m_requestId;
                peer.m_discoverQueued = true;
            }
            else
            {
                peer.m_snapshotSent = m_snapshotRevision;
            }
            peer.m_discoveryFirst = !request;
            resume = (next == m_peers.end() ? m_peers.begin() : next)->first;
        }
    }
    // 接纳才轮转。整轮没有空槽时保留起点，故障检测仍覆盖所有在途发现。
    m_nextMeshPeer = blocked ? (resume ? resume : m_peers.begin()->first) : 0;
}

void NetGatewayNode::pollMesh()
{
    for (auto& item : m_outbound)
    {
        item.second->poll();
    }
    const uint64_t now = GatewayNodeNow();
    for (auto item = m_outbound.begin(); item != m_outbound.end();)
    {
        if (!item->second->m_closed)
        {
            ++item;
            continue;
        }
        const auto candidate = m_candidates.find(std::make_pair(item->second->m_address, item->second->m_port));
        if (candidate != m_candidates.end())
        {
            retryCandidate(*candidate->second, now);
        }
        item->second->shutdown();
        item = m_outbound.erase(item);
    }
    expireMembers(now);
    if (m_cacheEnabled)
    {
        const int32_t storeStatus = m_cache.poll();
        uint32_t cachedCount = 0;
        if (m_cache.takeLoaded(nullptr, 0, cachedCount) == NI_BUFFER_TOO_SMALL && cachedCount > 0)
        {
            std::vector<NetInterfaceDirectoryNodeData> cached(cachedCount);
            for (auto& record : cached)
            {
                record.m_structSize = sizeof(record);
                record.m_version = 1;
            }
            if (m_cache.takeLoaded(cached.data(), cachedCount, cachedCount) == NI_READY)
            {
                for (const auto& record : cached)
                {
                    NetInterfaceDirectoryPoint point;
                    point.m_name = record.m_name;
                    point.m_address = record.m_address;
                    point.m_port = record.m_port;
                    point.m_capacity = record.m_capacity;
                    point.m_boot = record.m_boot;
                    if (point.m_name == m_name || m_members.count(point.m_name) != 0 ||
                        (point.m_address == m_advertise && point.m_port == localPort()))
                    {
                        continue;
                    }
                    // 迟到缓存只补充候选，不能覆盖本轮已有的认证成员或授予可信身份。
                    if (remember(point, false) == NI_LIMIT_EXCEEDED)
                    {
                        break;
                    }
                }
            }
        }
        if (m_cache.stopped())
        {
            CSystem::writeTextOutput("Cannot update nodes.cache; live authenticated discovery remains available\n", stderr);
            m_cacheEnabled = false;
        }
        else
        {
            updateCache(now, storeStatus);
        }
    }
    uint32_t snapshotInterval = m_meshDirty ?
        (std::min)(m_policy.m_snapshotRefreshMs, m_policy.m_snapshotCoalesceMs) : m_policy.m_snapshotRefreshMs;
    if ((m_snapshotRevision == 0 && !m_snapshotRetry) || now - m_snapshotAt >= snapshotInterval)
    {
        // 编码失败仍推进发现和在途 OPEN，并按下一次刷新时间重试。
        m_snapshotRetry = buildSnapshot() != NI_OK;
        m_meshDirty = false;
        if (m_snapshotRetry)
        {
            m_snapshotAt = now;
        }
        snapshotInterval = m_policy.m_snapshotRefreshMs;
    }
    NetExecution::deadline(snapshotInterval, now > m_snapshotAt ? now - m_snapshotAt : 0);
    pollMeshControls(now);
    // OPEN已有精确关联索引，只检查仍等待回应的路由；不逐轮遍历全部已建立通道。
    // retire会删除当前关联，先推进迭代器，避免连续超时时失效或跳项。
    for (auto pending = m_pendingOpens.begin(); pending != m_pendingOpens.end();)
    {
        const auto current = pending++;
        const auto route = m_routes.find(current->second);
        if (route == m_routes.end() || !route->second->m_pending)
        {
            m_pendingOpens.erase(current);
            continue;
        }
        if (now >= route->second->m_deadline)
        {
            retire(route->first, 0, NI_TIMEOUT);
        }
        else
        {
            NetExecution::deadline(route->second->m_deadline, now);
        }
    }
    uint32_t dials = 0;
    // 到期回收或改址可能已移除旧端点。按键继续，超过末项时从头轮转，每轮最多检查一圈。
    auto next = m_nextDialEndpoint.second ? m_candidates.lower_bound(m_nextDialEndpoint) : m_candidates.begin();
    m_nextDialEndpoint.second = 0;
    const std::pair<std::string, uint32_t>* deferred = nullptr;
    for (size_t remaining = m_candidates.size(); remaining != 0; --remaining)
    {
        if (next == m_candidates.end())
        {
            next = m_candidates.begin();
        }
        auto& item = *next++;
        if (m_lastOutbound >= kGatewayOutboundPeer - 1)
        {
            break;
        }
        if (now < item.second->m_retryAt)
        {
            NetExecution::deadline(item.second->m_retryAt, now);
            continue;
        }
        if (item.first.first == m_advertise && item.first.second == localPort())
        {
            continue;
        }
        if (candidateConnected(item.first, *item.second))
        {
            continue;
        }
        if (dials == m_policy.m_dialsPerPoll)
        {
            deferred = &item.first;
            NetExecution::progress();
            break;
        }
        NetInterfaceLinkOptions options = {};
        options.m_version = 3;
        options.m_role = NI_LINK_NODE;
        options.m_name = m_name.c_str();
        options.m_tls.certificate = reinterpret_cast<const uint8_t*>(m_certificate.c_str());
        options.m_tls.certificateSize = static_cast<uint32_t>(m_certificate.size() + 1);
        options.m_tls.privateKey = reinterpret_cast<const uint8_t*>(m_privateKey.c_str());
        options.m_tls.privateKeySize = static_cast<uint32_t>(m_privateKey.size() + 1);
        options.m_tls.handshakeTimeoutMs = m_dialHandshakeMs;
        const uint64_t id = kGatewayOutboundPeer | (m_lastOutbound + 1);
        NetObjectReference<NetGatewayNodeConnection> connection;
        const int32_t allocated = m_outboundPool->create(connection, static_cast<NetLinkTransportListener&>(*this),
            m_outboundConfig, id, item.first.first, item.first.second);
        if (allocated != NI_OK)
        {
            deferred = &item.first; break;
        }
        ++m_lastOutbound;
        NetGatewayHostOperation host(connection->m_address.c_str(), m_configureDialHost, m_dialHostPools.get());
        const int32_t started = host.result(connection->connect(host.address(), options));
        if (started == NI_OK)
        {
            m_outbound.insert(std::make_pair(id, std::move(connection)));
            item.second->m_matchedPeer = id;
        }
        else
        {
            retryCandidate(*item.second, now);
        }
        ++dials;
    }
    if (deferred)
    {
        m_nextDialEndpoint.first.assign(deferred->first.data(), deferred->first.size());
        m_nextDialEndpoint.second = deferred->second;
    }
}

void NetGatewayNode::expireMembers(uint64_t now)
{
    if (m_memberExpiry == 0)
    {
        return;
    }
    if (now < m_memberExpiry)
    {
        NetExecution::deadline(m_memberExpiry, now);
        return;
    }
    uint64_t earliest = 0;
    for (auto entry = m_retiredBoots.begin(); entry != m_retiredBoots.end();)
    {
        const uint64_t until = *entry->second;
        if (until != 0 && now >= until)
        {
            entry = m_retiredBoots.erase(entry);
        }
        else
        {
            if (GatewayNodeEarlierExpiry(until, earliest))
            {
                earliest = until;
            }
            ++entry;
        }
    }
    for (auto member = m_members.begin(); member != m_members.end();)
    {
        const uint64_t until = GatewayNodeMemberExpiry(member->second->m_seen, m_policy.m_memberLifetimeMs);
        if (until != 0 && now >= until)
        {
            // remember 保证每个规范端点至多有一个当前成员。固定种子独立于成员生存。
            const NetInterfaceDirectoryPoint& point = member->second->m_point;
            m_expiryEndpoint.first.assign(point.m_address.data(), point.m_address.size());
            m_expiryEndpoint.second = point.m_port;
            const auto candidate = m_candidates.find(m_expiryEndpoint);
            if (candidate != m_candidates.end() && !candidate->second->m_seed)
            {
                m_candidates.erase(candidate);
            }
            member = m_members.erase(member);
            m_cacheDirty = true;
        }
        else
        {
            if (GatewayNodeEarlierExpiry(until, earliest))
            {
                earliest = until;
            }
            ++member;
        }
    }
    m_memberExpiry = earliest;
    if (earliest != 0)
    {
        NetExecution::deadline(earliest, now);
    }
}