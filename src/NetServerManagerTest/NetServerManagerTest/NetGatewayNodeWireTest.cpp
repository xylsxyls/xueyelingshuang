#include "NetGatewayNodeWireTest.h"
#include "NetGatewayNodeTestAccess.h"
#include "ProtoMessageManager/ProtoMessageManagerAPI.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <set>
#include <thread>

#ifdef _MSC_VER
static __declspec(thread) NetGatewayWireReceiver* s_wireReceiver = nullptr;
static __declspec(thread) NetGatewayDiscoveryProbe* s_discoveryProbe = nullptr;
static __declspec(thread) uint32_t s_candidateComparisons = 0;
static __declspec(thread) uint32_t s_memberVisits = 0;
static __declspec(thread) uint32_t s_expiryCandidateLookups = 0;
#else
static thread_local NetGatewayWireReceiver* s_wireReceiver = nullptr;
static thread_local NetGatewayDiscoveryProbe* s_discoveryProbe = nullptr;
static thread_local uint32_t s_candidateComparisons = 0;
static thread_local uint32_t s_memberVisits = 0;
static thread_local uint32_t s_expiryCandidateLookups = 0;
#endif
template struct NetNodeTestMember<GatewayWireOutboundAccess, &NetGatewayNode::m_outbound>;
template struct NetNodeTestMember<GatewayWireOutboundPoolAccess, &NetGatewayNode::m_outboundPool>;
template struct NetNodeTestMember<GatewayWireCacheDirtyAccess, &NetGatewayNode::m_cacheDirty>;
template struct NetNodeTestMember<GatewayWireCloseAccess, &NetGatewayNode::close>;
template struct NetNodeTestMember<NetGatewayFlushControlsAccess, &NetGatewayNode::flushControls>;
template struct NetNodeTestMember<NetGatewayReceiveControlAccess, &NetGatewayNode::onLinkControl>;
template struct NetNodeTestMember<NetGatewayMeshResponseAccess, &NetGatewayNode::meshResponse>;
template struct NetNodeTestMember<NetGatewayNodeOnSnapshotAccess, &NetGatewayNode::snapshot>;
template struct NetNodeTestMember<NetGatewayNodeDrainTestAccess, &NetGatewayNode::flushClosingRoutes>;
template struct NetNodeTestMember<NetGatewayNodeDirectoryAccess, &NetGatewayNode::publishDirectory>;
template struct NetNodeTestMember<NetGatewayNodeCacheStoreAccess, &NetGatewayNode::m_cache>;
template struct NetNodeTestMember<NetGatewayNodeRegisterAccess, &NetGatewayNode::registerService>;
template struct NetNodeTestMember<NetGatewayNodeSnapshotAccess, &NetGatewayNode::encodeSnapshot>;
template struct NetNodeTestMember<NetGatewayNodeCacheUpdateAccess, &NetGatewayNode::updateCache>;
template struct NetNodeTestMember<NetGatewayNodeCacheTimeAccess, &NetGatewayNode::m_cacheQueued>;
template struct NetNodeTestMember<NetGatewayNodeCacheCursorAccess, &NetGatewayNode::m_cacheAfter>;
template struct NetNodeTestMember<NetGatewayNodeReceivingAccess, &NetGatewayNode::m_receiving>;

void NetGatewayNodeWireTest::comparedCandidate()
{
    ++s_candidateComparisons;
}

void NetGatewayNodeWireTest::visitedMemberRecord()
{
    ++s_memberVisits;
}

void NetGatewayNodeWireTest::lookedUpExpiredCandidate()
{
    ++s_expiryCandidateLookups;
}

NetGatewayDiscoveryProbe::NetGatewayDiscoveryProbe(NetGatewayNode& node) :
m_blocked(true),
m_failRead(false),
m_failEncode(false),
m_controlFault(NetGatewayControlNormal),
m_closeReason(NI_OK),
m_snapshotEncodes(0),
m_disconnectVisits(0),
m_endpoint(nullptr),
m_node(node)
{
    s_discoveryProbe = this;
}

NetGatewayDiscoveryProbe::~NetGatewayDiscoveryProbe()
{
    s_discoveryProbe = nullptr;
}

bool NetGatewayDiscoveryProbe::takeFault(NetGatewayControlFault fault)
{
    if (!s_discoveryProbe || s_discoveryProbe->m_controlFault != fault)
    {
        return false;
    }
    s_discoveryProbe->m_controlFault = NetGatewayControlNormal;
    return true;
}

NetGatewayDiscoveryProbe* NetGatewayDiscoveryProbe::current(const NetGatewayNode& node)
{
    return s_discoveryProbe && &s_discoveryProbe->m_node == &node ? s_discoveryProbe : nullptr;
}

int32_t NetGatewayDiscoveryProbe::readResult(const NetGatewayNode& node, int32_t result)
{
    const NetGatewayDiscoveryProbe* probe = current(node);
    if (probe && probe->m_afterRead && result == NI_OK)
    {
        probe->m_afterRead();
    }
    return probe && probe->m_failRead && result == NI_OK ? NI_NO_MEMORY : result;
}

bool NetGatewayDiscoveryProbe::observe(NetGatewayNode& node, uint64_t peer, const NetInterfaceFrame& frame, int32_t& result)
{
    if (s_discoveryProbe == nullptr || &s_discoveryProbe->m_node != &node)
    {
        return false;
    }
    if (s_discoveryProbe->m_submit)
    {
        result = s_discoveryProbe->m_submit(peer, frame);
        return true;
    }
    if (peer == 3 && frame.m_kind == NI_RESPONSE && frame.m_messageType == NI_GATEWAY_DISCOVER && frame.m_requestId == 1)
    {
        result = NI_OK;
        return true;
    }
    if (peer != 3 || frame.m_kind != NI_REQUEST || frame.m_messageType != NI_GATEWAY_DISCOVER)
    {
        result = NI_PROTOCOL_ERROR;
        return true;
    }
    s_discoveryProbe->m_attempts.push_back(frame.m_requestId);
    result = s_discoveryProbe->m_blocked ? NI_LIMIT_EXCEEDED : NI_OK;
    return true;
}

/** 在测试进程自己的缓冲区中编码一帧管理正文
@param [in] message 待提交的管理消息
@param [out] bytes 成功得到实际编码正文
@return 正文在单帧限制内且编码成功时返回 true
*/
static bool GatewayWireSerialize(const ProtoMessage& message, std::string& bytes)
{
    char output[NET_INTERFACE_DIRECTORY_BYTES];
    size_t written = 0;
    if (!message.serializeTo(output, sizeof(output), written))
    {
        return false;
    }
    bytes.assign(output, written);
    return true;
}

/** 对比已解码管理消息中的原始 Variant 类型和定宽线路字节
@param [in] message 正式网关输出的消息
@param [in] field 管理字段号
@param [in] type 预期线路类型
@param [in] expected 独立的固定字节样例，借用至返回
@param [in] size 样例字节数
@param [in] group 字段所属的消息组
@return 字段、类型和全部字节吻合
*/
static bool GatewayWireMatches(const ProtoMessage& message, int32_t field, Variant::VariantType type,
    const uint8_t* expected, size_t size, int32_t group = PROTO_GLOBAL)
{
    const Variant* value = message.findValue(field, group);
    return value != nullptr && value->type() == type && value->size() == size &&
        std::memcmp(value->data(), expected, size) == 0;
}

/** 用公开种子入口和认证成员核对地址合并，并检查发现响应中三组端点的实际字节
@return 种子、提示、成员替换和发现报文的地址类型、字节及端口端序均符合预期
*/
bool NetGatewayNodeWireTest::discovery()
{
    NetInterfaceDirectoryPoint own;
    own.m_name = "node." + std::string(32, '0');
    own.m_address = "192.0.2.19";
    own.m_port = 43981;
    own.m_boot = 1;
    own.m_capacity = 2;
    NetGatewayNode node(own.m_name, "", "");
    auto& candidates = node.*netNodeTestMember(NetNodeTestCandidates());
    auto& members = node.*netNodeTestMember(NetNodeTestMembers());
    if (node.addSeed("2001:db8::1", 5100) != NI_OK ||
        node.addSeed("2001:0DB8:0:0:0:0:0:1", 5100) != NI_OK || candidates.size() != 1 ||
        node.addSeed("::ffff:7f00:1", 5100) != NI_OK || node.addSeed("127.0.0.1", 5100) != NI_OK ||
        candidates.size() != 2 || node.addSeed("2001:db8::1", 5101) != NI_OK || candidates.size() != 3)
    {
        return false;
    }
    NetInterfaceDirectoryPoint point;
    point.m_name = "node." + std::string(32, '1');
    point.m_address = "2001:db8::1";
    point.m_port = 5100;
    point.m_boot = 1;
    point.m_capacity = 2;
    if ((node.*netNodeTestMember(NetNodeTestRemember()))(point, true) != NI_OK || members.size() != 1)
    {
        return false;
    }
    point.m_name = "node." + std::string(32, '2');
    point.m_address = "2001:DB8:0:0:0:0:0:1";
    if ((node.*netNodeTestMember(NetNodeTestRemember()))(point, false) != NI_OK ||
        members.size() != 1 || members.count(point.m_name) != 0)
    {
        return false;
    }
    if ((node.*netNodeTestMember(NetNodeTestRemember()))(point, true) != NI_OK ||
        members.size() != 1 || members.count(point.m_name) != 1 || candidates.size() != 3)
    {
        return false;
    }
    point.m_name = "node." + std::string(32, '3');
    point.m_address = "::ffff:7f00:1";
    point.m_port = 48879;
    if ((node.*netNodeTestMember(NetNodeTestRemember()))(point, true) != NI_OK)
    {
        return false;
    }

    const uint64_t peer = 3;
    NetGatewayNodePeer& source = (node.*netNodeTestMember(NetNodeTestPeers()))[peer];
    NetInterfaceFrame request = {};
    request.m_kind = NI_REQUEST;
    request.m_messageType = NI_GATEWAY_DISCOVER;
    request.m_requestId = 17;
    if ((node.*netNodeTestMember(NetGatewayNodeDirectoryAccess()))(own, source.m_directoryAfter, peer, &request) != NI_OK ||
        source.m_controls.size() != 1) { return false; }
    const NetGatewayNodeControl& reply = *source.m_controls.front();
    ProtoMessage response;
    if (reply.m_frame.m_kind != NI_RESPONSE || reply.m_frame.m_messageType != NI_GATEWAY_DISCOVER ||
        reply.m_frame.m_requestId != request.m_requestId || !response.from(reply.m_payload.data(), reply.m_frame.m_payloadSize) ||
        !response.hasResponseStatus() || response.getCode() != NI_OK) { return false; }

    // 直接核对发现回包的 Variant 字节。地址不含字符串终止符，端口占四字节，低位在前。
    const uint8_t count[] = {3, 0, 0, 0};
    const uint8_t selfAddress[] = "192.0.2.19", selfPort[] = {0xcd, 0xab, 0x00, 0x00};
    const uint8_t ipv6[] = "2001:0db8:0000:0000:0000:0000:0000:0001", ipv6Port[] = {0xec, 0x13, 0x00, 0x00};
    const uint8_t mapped[] = "127.0.0.1", mappedPort[] = {0xef, 0xbe, 0x00, 0x00};
    return GatewayWireMatches(response, NI_GATEWAY_NODE_COUNT, Variant::INT32, count, sizeof(count)) &&
        GatewayWireMatches(response, NI_GATEWAY_ADDRESS, Variant::STRING, selfAddress, sizeof(selfAddress) - 1, 1) &&
        GatewayWireMatches(response, NI_GATEWAY_PORT, Variant::INT32, selfPort, sizeof(selfPort), 1) &&
        GatewayWireMatches(response, NI_GATEWAY_ADDRESS, Variant::STRING, ipv6, sizeof(ipv6) - 1, 2) &&
        GatewayWireMatches(response, NI_GATEWAY_PORT, Variant::INT32, ipv6Port, sizeof(ipv6Port), 2) &&
        GatewayWireMatches(response, NI_GATEWAY_ADDRESS, Variant::STRING, mapped, sizeof(mapped) - 1, 3) &&
        GatewayWireMatches(response, NI_GATEWAY_PORT, Variant::INT32, mappedPort, sizeof(mappedPort), 3);
}

/** 验证两侧通知无法同时入队时只拒绝本次 OPEN，全部槽位正被占用时保留原请求
@return 回执与原请求关联，物理连接保持可用，路由及服务容量未被占用
*/
bool NetGatewayNodeWireTest::openCapacity()
{
    NetGatewayNodeConfig config;
    config.m_controls.initialCapacity = 1;
    config.m_controls.maximumCapacity = 1;
    NetGatewayNode node("node." + std::string(32, '8'), "", "", config, NetGatewayReceiveConfig());
    NetGatewayNodeListener& listener = node.*netNodeTestMember(NetNodeTestLocalListener());
    auto& peers = node.*netNodeTestMember(NetNodeTestPeers());
    const uint64_t local = UINT64_C(0x8000000000000000);
    NetGatewayNodePeer& source = peers[local | 1];
    NetGatewayNodePeer& service = peers[local | 2];
    source.m_role = service.m_role = NI_LINK_SERVICE;
    service.m_serviceReady = true;
    service.m_product = 7;
    service.m_capacity = 1;

    const uint8_t productBytes[4] = {7, 0, 0, 0};
    const uint8_t channelBytes[8] = {1, 0, 0, 0, 0, 0, 0, 0};
    const uint8_t windowBytes[4] = {0, 0, 1, 0};
    Variant product, channel, window;
    if (!product.assignBytes(productBytes, sizeof(productBytes), Variant::INT32) ||
        !channel.assignBytes(channelBytes, sizeof(channelBytes), Variant::UINT64) ||
        !window.assignBytes(windowBytes, sizeof(windowBytes), Variant::INT32))
    {
        return false;
    }
    ProtoMessage open;
    open.setKeyValue(NI_GATEWAY_TARGET_PRODUCT, product);
    open.setKeyValue(NI_GATEWAY_CHANNEL, channel);
    open.setKeyValue(NI_GATEWAY_WINDOW, window);
    std::string body;
    if (!GatewayWireSerialize(open, body))
    {
        return false;
    }
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_REQUEST;
    frame.m_messageType = NI_GATEWAY_OPEN;
    frame.m_requestId = 11;
    frame.m_payload = reinterpret_cast<const uint8_t*>(body.data());
    frame.m_payloadSize = static_cast<uint32_t>(body.size());
    // 先用已有输出占满唯一的槽，运输稍后应能用同一请求号和通道重试。
    if ((node.*netNodeTestMember(NetNodeTestQueueControl()))(local | 2, frame, body) != NI_OK ||
        listener.onLinkControl(1, frame) || source.m_request != 0 || source.m_highestChannel != 0 ||
        !source.m_controls.empty() || service.m_controls.size() != 1)
    {
        return false;
    }
    service.m_controls.clear();
    if (!listener.onLinkControl(1, frame) || source.m_controls.size() != 1 || source.m_request != 11 ||
        source.m_highestChannel != 1 || source.m_closing || service.m_closing || service.m_active != 0 ||
        !service.m_controls.empty() ||
        !(node.*netNodeTestMember(NetNodeTestRoutes())).empty() ||
        !(node.*netNodeTestMember(NetNodeTestChannels())).empty())
    {
        return false;
    }
    const NetGatewayNodeControl& reply = *source.m_controls.front();
    ProtoMessage response;
    return reply.m_frame.m_kind == NI_RESPONSE && reply.m_frame.m_messageType == NI_GATEWAY_OPEN &&
        reply.m_frame.m_requestId == 11 && response.from(reply.m_payload.data(), reply.m_frame.m_payloadSize) &&
        response.hasResponseStatus() && response.getCode() == NI_LIMIT_EXCEEDED;
}

/** 从固定小端 OPEN 请求进入正式路由，再从服务发送大端隧道 CLOSE
@param [in] reason 隧道关闭原因的大端四字节
@param [in] expected 管理关闭通知中的小端四字节
@return 开通、线路字段、关闭结果和容量回收都与样例一致
*/
static bool GatewayWireOpenClose(const uint8_t* reason, const uint8_t* expected)
{
    NetGatewayNode node("node." + std::string(32, '8'), "", "");
    const uint64_t local = UINT64_C(0x8000000000000007);
    auto& peers = node.*netNodeTestMember(NetNodeTestPeers());
    auto& routes = node.*netNodeTestMember(NetNodeTestRoutes());
    peers[1].m_role = NI_LINK_CLIENT;
    NetGatewayNodePeer& service = peers[local];
    service.m_role = NI_LINK_SERVICE;
    service.m_serviceReady = true;
    service.m_product = 0x123456;
    service.m_capacity = 4;
    service.m_window = 131072;
    node.*netNodeTestMember(NetNodeTestBoot()) = UINT64_C(0x0102030405060708);
    const uint8_t productBytes[4] = {0x56, 0x34, 0x12, 0};
    const uint8_t channelBytes[8] = {6, 5, 4, 3, 2, 1, 0, 0};
    const uint8_t windowBytes[4] = {0, 0, 2, 0};
    Variant product, channel, window;
    if (!product.assignBytes(productBytes, sizeof(productBytes), Variant::INT32) ||
        !channel.assignBytes(channelBytes, sizeof(channelBytes), Variant::UINT64) ||
        !window.assignBytes(windowBytes, sizeof(windowBytes), Variant::INT32))
    {
        return false;
    }
    ProtoMessage open;
    open.setKeyValue(NI_GATEWAY_TARGET_PRODUCT, product);
    open.setKeyValue(NI_GATEWAY_CHANNEL, channel);
    open.setKeyValue(NI_GATEWAY_WINDOW, window);
    std::string bytes;
    if (!GatewayWireSerialize(open, bytes))
    {
        return false;
    }
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_REQUEST;
    frame.m_messageType = NI_GATEWAY_OPEN;
    frame.m_requestId = 1;
    frame.m_payload = reinterpret_cast<const uint8_t*>(bytes.data());
    frame.m_payloadSize = static_cast<uint32_t>(bytes.size());
    if ((node.*netNodeTestMember(NetNodeTestOpen()))(1, frame, false) != NI_OK ||
        routes.size() != 1 || service.m_active != 1 || peers[1].m_controls.size() != 1)
    {
        return false;
    }
    const uint8_t boot[8] = {8, 7, 6, 5, 4, 3, 2, 1};
    const NetGatewayNodeControl& accepted = *peers[1].m_controls.front();
    ProtoMessage response;
    if (accepted.m_frame.m_kind != NI_RESPONSE || !response.from(accepted.m_payload.data(), accepted.m_frame.m_payloadSize) ||
        !response.hasResponseStatus() || response.getCode() != NI_OK ||
        !GatewayWireMatches(response, NI_GATEWAY_BOOT, Variant::UINT64, boot, sizeof(boot)) ||
        !GatewayWireMatches(response, NI_GATEWAY_WINDOW, Variant::INT32, windowBytes, sizeof(windowBytes)) ||
        !GatewayWireMatches(response, NI_GATEWAY_CHANNEL, Variant::UINT64, channelBytes, sizeof(channelBytes)))
    {
        return false;
    }
    // 两端的 OPEN 通知已排队但尚未提交运输。任一方向的业务首段须等待自己的通知。
    auto& route = *routes.begin()->second;
    const uint8_t firstByte[] = {0xab};
    NetInterfaceTunnelRecord firstRecord = {};
    firstRecord.m_kind = NI_TUNNEL_BYTES;
    firstRecord.m_product = service.m_product;
    firstRecord.m_data = firstByte;
    firstRecord.m_size = sizeof(firstByte);
    firstRecord.m_channel = route.m_clientChannel;
    if (accepted.m_openRoute != routes.begin()->first || service.m_controls.empty() ||
        service.m_controls.front()->m_openRoute != routes.begin()->first ||
        !(node.*netNodeTestMember(NetNodeTestOnLinkRecord()))(1, firstRecord) || routes.empty())
    {
        return false;
    }
    firstRecord.m_channel = route.m_serviceChannel;
    if (!(node.*netNodeTestMember(NetNodeTestOnLinkRecord()))(local, firstRecord))
    {
        return false;
    }
    (node.*netNodeTestMember(NetNodeTestFlushRecords()))();
    if (routes.empty() || route.m_forwardQueue.size() != 1 || route.m_reverseQueue.size() != 1 ||
        route.m_forwardQueue.front()->m_bytes.data()[0] != firstByte[0] ||
        route.m_reverseQueue.front()->m_bytes.data()[0] != firstByte[0])
    {
        return false;
    }
    // 构造两个接收者均已确认该字节的状态，独立验证随后关闭原因的线路表示。
    route.m_forwardQueue.clear();
    route.m_reverseQueue.clear();
    route.m_clientWindow.grant(1);
    route.m_serviceWindow.grant(1);
    node.*netNodeTestMember(NetNodeTestRecordBytes()) = 0;
    NetInterfaceTunnelRecord close = {};
    close.m_kind = NI_TUNNEL_CLOSE;
    close.m_product = 0x123456;
    close.m_channel = UINT64_C(0x8000000000000001);
    close.m_data = reason;
    close.m_size = 4;
    if (!(node.*netNodeTestMember(NetNodeTestOnLinkRecord()))(local, close) || !routes.empty() ||
        service.m_active != 0 || peers[1].m_controls.size() != 2)
    {
        return false;
    }
    const NetGatewayNodeControl& notice = *peers[1].m_controls.back();
    return notice.m_frame.m_messageType == NI_GATEWAY_CHANNEL_CLOSE &&
        response.from(notice.m_payload.data(), notice.m_frame.m_payloadSize) &&
        GatewayWireMatches(response, NI_GATEWAY_CHANNEL, Variant::UINT64, channelBytes, sizeof(channelBytes)) &&
        GatewayWireMatches(response, NI_GATEWAY_REASON, Variant::INT32, expected, 4);
}

/** 向待开通路由提交完整成功回执，从请求方输出核对到期前后结果
@param [in] now 回执处理时的单调毫秒，路由期限固定为 100
@param [in] expected 请求方应当获得的状态
@param [in] preparedAt 非零时在真实控制记录池扩容回调中推进到的单调毫秒
@return 原请求收到预期结果，待处理关联及路由状态正确时返回 true
*/
static bool GatewayWireOpenResponse(uint64_t now, int32_t expected, uint64_t preparedAt = 0)
{
    NetGatewayWireReceiver* clockPointer = nullptr;
    NetGatewayNodeConfig config;
    config.m_controls.initialCapacity = 0;
    // 实际池扩容完成后仅推进同域时钟，不修改被测路由或控制队列
    config.m_controls.m_onGrowth = [&clockPointer, preparedAt](size_t, uint64_t)
    {
        if (clockPointer && preparedAt != 0)
        {
            clockPointer->advanceClock(preparedAt);
        }
    };
    NetGatewayNode node("node." + std::string(32, '9'), "", "", config, NetGatewayReceiveConfig());
    NetGatewayWireReceiver clock(node, 0, 0, now);
    if (!clock.observe([](uint64_t, const NetInterfaceTunnelRecord&) { return NI_OK; }))
    {
        return false;
    }
    clockPointer = &clock;
    auto& peers = node.*netNodeTestMember(NetNodeTestPeers());
    auto& routes = node.*netNodeTestMember(NetNodeTestRoutes());
    auto& pending = node.*netNodeTestMember(NetNodeTestPendingOpens());
    NetGatewayNodePeer& neighbor = peers[2];
    neighbor.m_role = NI_LINK_NODE;
    neighbor.m_name = "node." + std::string(32, '8');
    neighbor.m_outRequest = 8;
    NetGatewayNodePeer& client = peers[1];
    client.m_role = NI_LINK_CLIENT;
    NetObjectReference<NetGatewayNodeRoute> route;
    if ((node.*netNodeTestMember(NetNodeTestRoutePool()))->create(route) != NI_OK ||
        route->m_clientWindow.configure(65536) != NI_OK || route->m_serviceWindow.configure(65536) != NI_OK)
    {
        return false;
    }
    route->m_client = 1;
    route->m_clientChannel = 5;
    route->m_service = 2;
    route->m_serviceChannel = route->m_instance = route->m_boot = 1;
    route->m_remoteRequest = 8;
    route->m_original.m_kind = NI_REQUEST;
    route->m_original.m_messageType = NI_GATEWAY_OPEN;
    route->m_original.m_requestId = 7;
    route->m_pending = true;
    route->m_deadline = 100;
    routes[1] = route;
    pending[std::make_pair(UINT64_C(2), UINT64_C(8))] = 1;
    const uint8_t one[] = {1, 0, 0, 0, 0, 0, 0, 0};
    Variant number;
    ProtoMessage reply;
    if (!number.assignBytes(one, sizeof(one), Variant::UINT64) ||
        !reply.setBytes(NI_GATEWAY_NODE_ID, neighbor.m_name.data(), neighbor.m_name.size(), Variant::STRING))
    {
        return false;
    }
    reply.setCode(NI_OK);
    reply.setKeyValue(NI_GATEWAY_CHANNEL, number);
    reply.setKeyValue(NI_GATEWAY_INSTANCE, number);
    reply.setKeyValue(NI_GATEWAY_BOOT, number);
    reply.setKeyValue(NI_GATEWAY_LOAD_REVISION, number);
    std::string bytes;
    if (!GatewayWireSerialize(reply, bytes))
    {
        return false;
    }
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_RESPONSE;
    frame.m_messageType = NI_GATEWAY_MESH_OPEN;
    frame.m_requestId = 8;
    frame.m_payload = reinterpret_cast<const uint8_t*>(bytes.data());
    frame.m_payloadSize = static_cast<uint32_t>(bytes.size());
    if (!(node.*netNodeTestMember(NetGatewayMeshResponseAccess()))(2, frame, now) || !pending.empty() ||
        client.m_controls.size() != 1 || neighbor.m_closing ||
        (expected == NI_OK ? (routes.size() != 1 || route->m_pending) : !routes.empty()))
    {
        return false;
    }
    const NetGatewayNodeControl& notice = *client.m_controls.front();
    ProtoMessage result;
    const uint8_t clientChannel[] = {5, 0, 0, 0, 0, 0, 0, 0};
    return notice.m_frame.m_kind == NI_RESPONSE && notice.m_frame.m_requestId == 7 &&
        notice.m_frame.m_messageType == NI_GATEWAY_OPEN &&
        result.from(notice.m_payload.data(), notice.m_frame.m_payloadSize) &&
        result.hasResponseStatus() && result.getCode() == expected &&
        (expected != NI_OK ||
            (GatewayWireMatches(result, NI_GATEWAY_CHANNEL, Variant::UINT64, clientChannel, sizeof(clientChannel)) &&
             GatewayWireMatches(result, NI_GATEWAY_INSTANCE, Variant::UINT64, one, sizeof(one))));
}

// 以正式 OPEN 进入真实控制 FIFO，观察请求方和目标节点最终收到的帧。
static bool GatewayWireOpenSubmissionDeadlines();

/** 在无法发布本机快照时推进一条到期的远端 OPEN，并检查输入先于扫描时的回执边界
@return 该路由的等待索引和资源均已回收
*/
bool NetGatewayNodeWireTest::pendingDeadline()
{
    // 节点尚未监听，公开入口无有效端口，快照编码会失败。
    NetGatewayNode node("node." + std::string(32, '9'), "", "");
    NetObjectReference<NetGatewayNodeRoute> route;
    if ((node.*netNodeTestMember(NetNodeTestRoutePool()))->create(route) != NI_OK)
    {
        return false;
    }
    route->m_client = 1;
    route->m_service = 2;
    route->m_remoteRequest = 8;
    route->m_pending = true;
    route->m_deadline = 0;
    auto& routes = node.*netNodeTestMember(NetNodeTestRoutes());
    auto& pending = node.*netNodeTestMember(NetNodeTestPendingOpens());
    routes[1] = route;
    pending[std::make_pair(UINT64_C(2), UINT64_C(8))] = 1;
    (node.*netNodeTestMember(NetNodeTestPollMesh()))();
    return routes.empty() && pending.empty() && GatewayWireOpenResponse(99, NI_OK) &&
        GatewayWireOpenResponse(100, NI_TIMEOUT) && GatewayWireOpenResponse(101, NI_TIMEOUT) &&
        GatewayWireOpenResponse(99, NI_OK, 99) && GatewayWireOpenResponse(99, NI_OK, 100) &&
        GatewayWireOpenResponse(99, NI_OK, 101) && GatewayWireOpenSubmissionDeadlines();
}

NetGatewayWireReceiver::NetGatewayWireReceiver(NetGatewayNode& node, uint64_t destination, uint64_t channel, uint64_t now) :
m_node(&node),
m_destination(destination),
m_channel(channel),
m_now(now),
m_attempts(0),
m_accepted(0),
m_count(0),
m_finished(false),
m_started(false)
{

}

NetGatewayWireReceiver::~NetGatewayWireReceiver()
{
    if (s_wireReceiver == this)
    {
        s_wireReceiver = nullptr;
    }
    if (m_started)
    {
        NetSenderDesktopBackend::processWork().uninitReceive();
    }
}

bool NetGatewayWireReceiver::observe(const std::function<int32_t(uint64_t, const NetInterfaceTunnelRecord&)>& submit)
{
    if (s_wireReceiver || !submit)
    {
        return false;
    }
    m_submit = submit;
    s_wireReceiver = this;
    return true;
}

bool NetGatewayWireReceiver::start()
{
    ProcessWork& ipc = NetSenderDesktopBackend::processWork();
    if (s_wireReceiver || !ipc.canStartExclusiveReceive() || !ipc.setReceiveName("NetGatewayWire-" + std::to_string(CSystem::currentProcessPid())) ||
        !ipc.addProcessReceiveCallback(this))
    {
        return false;
    }
    m_started = true;
    if (!ipc.initReceive(16452, 8, 0, 0, 0, 0) || !ipc.prepareSend(CSystem::currentProcessPid(), -1, true))
    {
        return false;
    }
    s_wireReceiver = this;
    return true;
}

NetGatewayWireReceiver* NetGatewayWireReceiver::current(NetGatewayNode& node)
{
    return s_wireReceiver && s_wireReceiver->m_node == &node ? s_wireReceiver : nullptr;
}

int32_t NetGatewayWireReceiver::submit(uint64_t destination, const NetInterfaceTunnelRecord& record)
{
    ++m_attempts;
    if (m_submit)
    {
        return m_submit(destination, record);
    }
    uint8_t packet[128];
    uint32_t length = 0;
    if (destination != m_destination ||
        NetInterfaceTunnel::encode(record, packet, sizeof(packet), length) != NI_OK)
    {
        return NI_PROTOCOL_ERROR;
    }
    const int32_t result = NetSenderDesktopBackend::processWork().trySend(CSystem::currentProcessPid(),
        reinterpret_cast<const char*>(packet), static_cast<int32_t>(length), MessageType::MESSAGE, true, false);
    if (result == PROCESS_WORK_RESOURCE || result == PROCESS_WORK_CAPACITY || result == PROCESS_WORK_BUSY)
    {
        return NI_LIMIT_EXCEEDED;
    }
    if (result != PROCESS_WORK_SENT)
    {
        std::fprintf(stderr, "Wire IPC submission failed (%d)\n", result);
    }
    else
    {
        ++m_accepted;
    }
    return result == PROCESS_WORK_SENT ? NI_OK : NI_INVALID_STATE;
}

uint64_t NetGatewayWireReceiver::clockMs()
{
    return s_wireReceiver ? s_wireReceiver->m_now : NetInterface::monotonicMilliseconds();
}

void NetGatewayWireReceiver::advanceClock(uint64_t now)
{
    m_now = now;
}

uint32_t NetGatewayWireReceiver::attempts() const
{
    return m_attempts;
}

void NetGatewayWireReceiver::receive(int32_t sendPid, const char* buffer, int32_t length, MessageType type)
{
    // 长度为零的 MESSAGE 是本用例的队尾标记，所有业务提交均为完整隧道帧。
    if (length == 0 && sendPid == CSystem::currentProcessPid() && type == MessageType::MESSAGE)
    {
        m_finished.store(true);
        return;
    }
    const uint8_t expected[] = {0x12, 0x34, 0x56};
    const uint32_t index = m_count.load();
    NetInterfaceTunnel tunnel;
    NetInterfaceTunnelRecord record = {};
    uint32_t consumed = 0;
    const bool valid = sendPid == CSystem::currentProcessPid() && type == MessageType::MESSAGE && buffer && length > 0 &&
        index < sizeof(expected) && tunnel.feed(reinterpret_cast<const uint8_t*>(buffer), static_cast<uint32_t>(length),
        consumed) == NI_READY && consumed == static_cast<uint32_t>(length) && tunnel.peek(record) == NI_READY &&
        record.m_channel == m_channel && record.m_product == 21 && record.m_kind == NI_TUNNEL_BYTES &&
        record.m_size == 1 && record.m_data[0] == expected[index];
    m_count.store(valid ? index + 1 : 4);
}

bool NetGatewayWireReceiver::received(uint64_t deadline) const
{
    while (m_count.load() < 3 && NetInterface::monotonicMilliseconds() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (m_count.load() != 3)
    {
        std::fprintf(stderr, "Wire IPC observed %u/3 records (4 means incorrect input)\n", m_count.load());
    }
    return m_count.load() == 3 && NetInterface::monotonicMilliseconds() < deadline;
}

bool NetGatewayWireReceiver::finished(uint32_t expected)
{
    const uint64_t deadline = NetInterface::monotonicMilliseconds() + 3000;
    ProcessWork& ipc = NetSenderDesktopBackend::processWork();
    for (;;)
    {
        if (NetInterface::monotonicMilliseconds() >= deadline)
        {
            return false;
        }
        const int32_t sent = ipc.trySend(CSystem::currentProcessPid(), nullptr, 0, MessageType::MESSAGE, false, false);
        if (NetInterface::monotonicMilliseconds() >= deadline)
        {
            return false;
        }
        if (sent == PROCESS_WORK_SENT)
        {
            break;
        }
        if ((sent != PROCESS_WORK_RESOURCE && sent != PROCESS_WORK_CAPACITY && sent != PROCESS_WORK_BUSY) ||
            NetInterface::monotonicMilliseconds() >= deadline)
        {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    while (!m_finished.load() && NetInterface::monotonicMilliseconds() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (!m_finished.load() || m_accepted != expected || m_count.load() != expected ||
        NetInterface::monotonicMilliseconds() >= deadline)
    {
        std::fprintf(stderr, "Wire FIFO end=%u accepted=%u received=%u expected=%u\n",
            m_finished.load() ? 1U : 0U, m_accepted, m_count.load(), expected);
        return false;
    }
    return true;
}

/** 在两方向分别检查业务前缀、关闭通知及错误回收
@param [in] reverse true 从服务向请求方发业务数据，false 从请求方向服务发送
@param [in] outcome 0 期限内确认前缀，1 到期时恢复可写，2 下层发送失败，3 到期后确认前缀
@return FIFO 正确、终态原因和索引及池的回收均可观察
*/
bool NetGatewayNodeWireTest::drain(bool reverse, uint32_t outcome)
{
    NetGatewayNodeConfig config;
    if (outcome == 1)
    {
        config.m_policy.m_closeDrainMs = 2;
    }
    NetGatewayNode node("node.test", "", "", config, NetGatewayReceiveConfig());
    const uint64_t client = UINT64_C(0x8000000000000001);
    const uint64_t service = UINT64_C(0x8000000000000002);
    const uint64_t sender = reverse ? service : client;
    const uint64_t destination = reverse ? client : service;
    auto& peers = node.*netNodeTestMember(NetNodeTestPeers());
    auto& routes = node.*netNodeTestMember(NetNodeTestRoutes());
    auto& channels = node.*netNodeTestMember(NetNodeTestChannels());
    auto& bytesHeld = node.*netNodeTestMember(NetNodeTestRecordBytes());
    NetObjectReference<NetGatewayNodeRoute> route;
    if ((node.*netNodeTestMember(NetNodeTestRoutePool()))->create(route) != NI_OK)
    {
        return false;
    }
    peers[client].m_role = NI_LINK_SERVICE;
    peers[service].m_active = 1;
    route->m_client = client;
    route->m_service = service;
    route->m_clientChannel = 11;
    route->m_serviceChannel = 22;
    route->m_product = 21;
    routes[1] = route;
    channels[std::make_pair(client, UINT64_C(11))] = 1;
    channels[std::make_pair(service, UINT64_C(22))] = 1;
    auto& queue = reverse ? route->m_reverseQueue : route->m_forwardQueue;
    auto& credit = reverse ? route->m_serviceWindow : route->m_clientWindow;
    // 从首次排队到关闭、排空及确认均使用同一单调时钟，实际 IPC 仍由系统调度。
    NetGatewayWireReceiver receiver(node, destination, reverse ? 11 : 22, 100);
    if (outcome != 2 && !receiver.start())
    {
        return false;
    }
    const uint8_t prefix[] = {0x12, 0x34, 0x56};
    // 对端尚在等待OPEN时，三条记录全部经过正式入队路径，队首时间与信用由网关记录。
    bool& opening = reverse ? route->m_clientOpening : route->m_serviceOpening;
    opening = true;
    NetInterfaceTunnelRecord input = {};
    input.m_kind = NI_TUNNEL_BYTES;
    input.m_product = 21;
    input.m_channel = reverse ? 22 : 11;
    input.m_size = 1;
    for (size_t index = 0; index < sizeof(prefix); ++index)
    {
        input.m_data = prefix + index;
        if (!(node.*netNodeTestMember(NetNodeTestOnLinkRecord()))(sender, input))
        {
            return false;
        }
    }
    opening = false;
    const uint8_t wireReason[4] = {0xff, 0xff, 0xfe, 0xfd};
    const uint8_t normal[4] = {};
    input.m_kind = NI_TUNNEL_CLOSE;
    input.m_data = outcome == 2 ? wireReason : normal;
    input.m_size = 4;
    if (!(node.*netNodeTestMember(NetNodeTestOnLinkRecord()))(sender, input) ||
        !peers[destination].m_controls.empty() || routes.size() != 1 || queue.size() != 3 || bytesHeld != 3)
    {
        return false;
    }
    for (size_t index = 0; index < sizeof(prefix); ++index)
    {
        if (queue[index]->m_size != 1 || queue[index]->m_bytes.data()[0] != prefix[index])
        {
            return false;
        }
    }
    if (outcome == 2)
    {
        (node.*netNodeTestMember(NetGatewayNodeDrainTestAccess()))();
    }
    if (routes.empty() || !peers[destination].m_controls.empty())
    {
        return false;
    }
    int32_t wanted = NI_OK;
    const uint64_t deadline = route->m_closeStarted + config.m_policy.m_closeDrainMs;
    if (outcome == 0 || outcome == 3)
    {
        // 从真实本机收件端确认完整前缀，而后才交付该通道对应的累计 CREDIT。
        receiver.advanceClock(deadline - 1);
        const auto expires = NetInterface::monotonicMilliseconds() + 3000;
        while (!queue.empty() && !routes.empty() && NetInterface::monotonicMilliseconds() < expires)
        {
            (node.*netNodeTestMember(NetNodeTestFlushRecords()))();
            if (!queue.empty() && NetInterface::monotonicMilliseconds() < expires)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
        if (!receiver.received(expires) || !queue.empty() || bytesHeld != 0 || routes.empty() ||
            !peers[destination].m_controls.empty())
        {
            std::fprintf(stderr, "Drain direction=%u outcome=%u attempts=%u queued=%u active=%u\n",
                reverse ? 1U : 0U, outcome, receiver.attempts(),
                static_cast<uint32_t>(queue.size()), static_cast<uint32_t>(routes.size()));
            return false;
        }
        if (receiver.received(NetInterface::monotonicMilliseconds()))
        {
            return false;
        }
        const uint8_t amount[4] = {3, 0, 0, 0};
        const uint8_t targetChannel[8] = {static_cast<uint8_t>(reverse ? 11 : 22), 0, 0, 0, 0, 0, 0, 0};
        Variant channelValue, amountValue;
        channelValue.assignBytes(targetChannel, sizeof(targetChannel), Variant::UINT64);
        amountValue.assignBytes(amount, sizeof(amount), Variant::INT32);
        ProtoMessage ack;
        ack.setKeyValue(NI_GATEWAY_CHANNEL, channelValue);
        ack.setKeyValue(NI_GATEWAY_CREDIT_BYTES, amountValue);
        std::string body;
        if (!GatewayWireSerialize(ack, body))
        {
            return false;
        }
        NetInterfaceFrame frame = {};
        frame.m_kind = NI_EVENT;
        frame.m_messageType = NI_GATEWAY_CREDIT;
        frame.m_payload = reinterpret_cast<const uint8_t*>(body.data());
        frame.m_payloadSize = static_cast<uint32_t>(body.size());
        NetGatewayNodeListener& listener = node.*netNodeTestMember(NetNodeTestLocalListener());
        if (outcome == 3)
        {
            receiver.advanceClock(deadline + 1);
            wanted = NI_TIMEOUT;
        }
        if (!listener.onLinkControl(reverse ? 1 : 2, frame) || credit.available() != credit.capacity())
        {
            return false;
        }
        receiver.advanceClock(deadline + 1);
        (node.*netNodeTestMember(NetGatewayNodeDrainTestAccess()))();
    }
    else if (outcome == 1)
    {
        receiver.advanceClock(deadline);
        (node.*netNodeTestMember(NetNodeTestFlushRecords()))();
        (node.*netNodeTestMember(NetGatewayNodeDrainTestAccess()))();
        if (receiver.attempts() != 0)
        {
            return false;
        }
        wanted = NI_TIMEOUT;
    }
    else
    {
        // 该节点无监听，下一跳发送真实失败；已知的源端失败原因须保持不变。
        (node.*netNodeTestMember(NetNodeTestFlushRecords()))();
        wanted = -259;
        (node.*netNodeTestMember(NetGatewayNodeDrainTestAccess()))();
    }
    if (!routes.empty() || !channels.empty() || bytesHeld != 0 || peers[destination].m_controls.size() != 1 ||
        !peers[sender].m_controls.empty() || peers[service].m_active != 0)
    {
        return false;
    }
    const NetGatewayNodeControl& notice = *peers[destination].m_controls.front();
    ProtoMessage close;
    const uint32_t bits = static_cast<uint32_t>(wanted);
    const uint8_t expected[4] = {static_cast<uint8_t>(bits), static_cast<uint8_t>(bits >> 8),
        static_cast<uint8_t>(bits >> 16), static_cast<uint8_t>(bits >> 24)};
    return (outcome == 2 || receiver.finished(outcome == 1 ? 0 : 3)) &&
        notice.m_frame.m_messageType == NI_GATEWAY_CHANNEL_CLOSE &&
        close.from(notice.m_payload.data(), notice.m_frame.m_payloadSize) &&
        GatewayWireMatches(close, NI_GATEWAY_REASON, Variant::INT32, expected, sizeof(expected));
}

/** 生成独立回环目录记录，同一地址上的不同端口表示不同节点
@param [in] index 节点索引，每个用例使用小于 500 的值
@return 有效公开目录项
*/
static NetInterfaceDirectoryPoint GatewayWirePoint(uint32_t index)
{
    NetInterfaceDirectoryPoint point;
    point.m_name = "node." + std::string(32, '0');
    const char digits[] = "0123456789abcdef";
    point.m_name[34] = digits[(index >> 8) & 15];
    point.m_name[35] = digits[(index >> 4) & 15];
    point.m_name[36] = digits[index & 15];
    point.m_address = "127.0.0.1";
    point.m_port = 12000 + index;
    point.m_capacity = 2;
    point.m_boot = index + 1;
    return point;
}

/** 在大目录中观察存储后端实际接纳的页，分别检查稳定周期及目录变更的合并期限
@param [in,out] node 当前用例已打开普通文件缓存的节点
@param [in] own,firstPage 已知本机端点和第一张完整页的末项名
@return 到期前保留原页，稳定或变更到期时才推进轮换游标
*/
static bool GatewayWireCacheSchedule(NetGatewayNode& node, const NetInterfaceDirectoryPoint& own, const std::string& firstPage)
{
    NetGatewayDiscoveryProbe endpoint(node);
    endpoint.m_endpoint = &own;
    const auto update = netNodeTestMember(NetGatewayNodeCacheUpdateAccess());
    const auto& cursor = node.*netNodeTestMember(NetGatewayNodeCacheCursorAccess());
    const auto& dirty = node.*netNodeTestMember(GatewayWireCacheDirtyAccess());
    (node.*update)(100, NI_OK);
    if (cursor != firstPage || dirty)
    {
        return false;
    }
    (node.*update)(110, NI_OK);
    if (cursor != firstPage)
    {
        return false;
    }
    (node.*update)(111, NI_OK);
    if (cursor.empty() || cursor == firstPage || dirty)
    {
        return false;
    }
    const std::string secondPage = cursor;
    NetInterfaceDirectoryPoint changed = GatewayWirePoint(1);
    ++changed.m_capacity;
    if ((node.*netNodeTestMember(NetNodeTestRemember()))(changed, true) != NI_OK || !dirty)
    {
        return false;
    }
    (node.*update)(113, NI_OK);
    if (cursor != secondPage || !dirty)
    {
        return false;
    }
    (node.*update)(114, NI_OK);
    return !cursor.empty() && cursor != secondPage && !dirty;
}

/** 用正式文件后端发布一页，校验磁盘上的 NGC3 与同页发现回应
@param [in,out] node,own 测试节点及实际公布的公开端点
@param [in] expectedAfter,body 发现成功提交的末项名及同页正文
@param [out] cleaned 文件及异步后端均在收尾期限内回收；不受业务截止结果影响
@param [in] completedAt 可空的测试完成时钟，接收原截止；为空时使用实际单调时钟
@return 截止前完成该页校验且测试文件已回收
*/
static bool GatewayWireCachedPage(NetGatewayNode& node, const NetInterfaceDirectoryPoint& own,
    const std::string& expectedAfter, const std::string& body, bool& cleaned,
    const std::function<uint64_t(uint64_t)>& completedAt = std::function<uint64_t(uint64_t)>())
{
    cleaned = false;
    const auto publish = netNodeTestMember(NetGatewayNodeDirectoryAccess());
    std::string after;
    if ((node.*publish)(own, after, 0, nullptr) != NI_INVALID_STATE || !after.empty() ||
        NetWork::configureNativeFileIo() != NI_OK)
    {
        return false;
    }
    const std::string token = CSystem::uuid(0);
    if (token.empty())
    {
        return false;
    }
    const std::string path = CSystem::joinPath(CSystem::canonicalPathUtf8(".", true, true), "ServerDirectory-" + token);
    const std::wstring wide = CStringManager::Utf8ToUnicode(path);
    FILE* file = CSystem::openPrivateBinaryOutputFile(wide);
    if (!file)
    {
        return false;
    }
    NetGatewayDirectoryStore& store = node.*netNodeTestMember(NetGatewayNodeCacheStoreAccess());
    bool passed = false;
    try
    {
        if (CSystem::closeBinaryOutputFile(file) && store.open(path, CSystem::secureRandomBytesCallback) == NI_OK &&
            (node.*publish)(own, after, 0, nullptr) == NI_OK && after == expectedAfter)
        {
            const auto deadline = NetInterface::monotonicMilliseconds() + 5000;
            uint8_t cache[NET_INTERFACE_DIRECTORY_BYTES + 48];
            uint64_t size = 0, stamp = 0;
            bool available = false;
            while (NetInterface::monotonicMilliseconds() < deadline)
            {
                store.poll();
                if (CSystem::fileStampUtf8(path, &size, &stamp) && size > 48)
                {
                    available = NetInterface::monotonicMilliseconds() < deadline;
                    break;
                }
                CSystem::Sleep(1);
            }
            NetInterfaceDirectoryHandle restored = nullptr;
            const uint64_t utc = NetGatewayDirectoryStore::utc();
            intptr_t handle = available && NetInterface::monotonicMilliseconds() < deadline ?
                CSystem::openFileHandle(path.c_str(), 1) : -1;
            uint32_t received = 0;
            const bool read = handle != -1 && CSystem::readFileHandle(handle, 0, cache, sizeof(cache), &received);
            const bool closed = CSystem::closeFileHandle(&handle);
            passed = read && closed && size == received && received == body.size() + 48 &&
                std::memcmp(cache + 16, body.data(), body.size()) == 0 &&
                NetInterface::directoryCreateCache(cache, received, static_cast<uint32_t>(utc),
                    static_cast<uint32_t>(utc >> 32), &restored) == NI_OK;
            NetInterface::directoryDestroy(restored);
            passed = passed && GatewayWireCacheSchedule(node, own, expectedAfter);
            // 校验正文及解析也计入原期限；收尾不能补成成功。
            if (passed)
            {
                const uint64_t finished = completedAt ? completedAt(deadline) : NetInterface::monotonicMilliseconds();
                passed = finished < deadline;
            }
        }
    }
    catch (...)
    {
        passed = false;
    }
    store.shutdown();
    const auto stopDeadline = NetInterface::monotonicMilliseconds() + 5000;
    while (!store.stopped() && NetInterface::monotonicMilliseconds() < stopDeadline)
    {
        store.poll();
        CSystem::Sleep(1);
    }
    const bool stoppedInTime = store.stopped() && NetInterface::monotonicMilliseconds() < stopDeadline;
    const bool deleted = CSystem::deleteFile(wide);
    cleaned = deleted && stoppedInTime;
    return cleaned && passed;
}

/** 核对大目录在控制池背压后以原请求重试、逐页轮换及实际文件缓存的内容
@return 独立解码发现回执成功，所有成员可见，两条发布路径提交相同首张目录
*/
bool NetGatewayNodeWireTest::directory()
{
    const NetInterfaceDirectoryPoint own = GatewayWirePoint(0);
    NetGatewayNodeConfig config;
    config.m_policy.m_cacheRefreshMs = 11;
    config.m_policy.m_cacheCoalesceMs = 3;
    config.m_controls.initialCapacity = 1;
    config.m_controls.maximumCapacity = 1;
    NetGatewayNode node(own.m_name, "", "", config, NetGatewayReceiveConfig());
    const uint32_t count = 450;
    for (uint32_t index = 1; index <= count; ++index)
    {
        const NetInterfaceDirectoryPoint point = GatewayWirePoint(index);
        if ((node.*netNodeTestMember(NetNodeTestRemember()))(point, true) != NI_OK)
        {
            return false;
        }
    }
    const uint64_t peer = 3;
    NetGatewayNodePeer& source = (node.*netNodeTestMember(NetNodeTestPeers()))[peer];
    std::string& after = source.m_directoryAfter;
    const auto publish = netNodeTestMember(NetGatewayNodeDirectoryAccess());
    NetInterfaceFrame request = {};
    request.m_kind = NI_REQUEST;
    request.m_messageType = NI_GATEWAY_DISCOVER;
    request.m_requestId = 17;
    if ((node.*netNodeTestMember(NetNodeTestQueueControl()))(peer, request, "") != NI_OK ||
        (node.*publish)(own, after, peer, &request) != NI_LIMIT_EXCEEDED || !after.empty() || source.m_controls.size() != 1)
    {
        return false;
    }
    source.m_controls.clear();
    std::set<std::string> seen;
    for (uint32_t round = 0; round < 16 && seen.size() < count; ++round, ++request.m_requestId)
    {
        if ((node.*publish)(own, after, peer, &request) != NI_OK || source.m_controls.size() != 1)
        {
            return false;
        }
        const NetGatewayNodeControl& reply = *source.m_controls.front();
        const uint32_t size = reply.m_frame.m_payloadSize;
        ProtoMessage response;
        NetInterfaceDirectoryHandle wire = nullptr;
        if (size > NET_INTERFACE_DIRECTORY_BYTES || reply.m_frame.m_kind != NI_RESPONSE ||
            reply.m_frame.m_messageType != request.m_messageType || reply.m_frame.m_requestId != request.m_requestId ||
            !response.from(reply.m_payload.data(), size) || !response.hasResponseStatus() || response.getCode() != NI_OK ||
            NetInterface::directoryCreate(reply.m_payload.data(), size, &wire) != NI_OK)
        {
            return false;
        }
        std::unique_ptr<NetInterfaceDirectoryOpaque, decltype(&NetInterface::directoryDestroy)> owner(wire, NetInterface::directoryDestroy);
        uint32_t copied = 0;
        if (NetInterface::directoryCount(wire, &copied) != NI_OK || copied < 2 || copied >= count)
        {
            return false;
        }
        std::vector<NetInterfaceDirectoryNodeData> parsed(copied);
        for (auto& point : parsed)
        {
            point.m_structSize = sizeof(point);
            point.m_version = 1;
        }
        if (NetInterface::directoryCopyNodes(wire, parsed.data(), static_cast<uint32_t>(parsed.size()), &copied) != NI_OK ||
            parsed.front().m_name != own.m_name || after != parsed.back().m_name)
        {
            return false;
        }
        bool cleaned = false;
        if (round == 0 && !GatewayWireCachedPage(node, own, after,
            std::string(reinterpret_cast<const char*>(reply.m_payload.data()), size), cleaned))
        {
            return false;
        }
        if (round == 0)
        {
            const std::string body(reinterpret_cast<const char*>(reply.m_payload.data()), size);
            for (int32_t boundary = -1; boundary <= 1; ++boundary)
            {
                NetGatewayNode fresh(own.m_name, "", "", config, NetGatewayReceiveConfig());
                for (uint32_t index = 1; index <= count; ++index)
                {
                    if ((fresh.*netNodeTestMember(NetNodeTestRemember()))(GatewayWirePoint(index), true) != NI_OK)
                    {
                        return false;
                    }
                }
                bool observed = false;
                const bool completed = GatewayWireCachedPage(fresh, own, after, body, cleaned,
                    [&](uint64_t deadline) -> uint64_t
                    {
                        observed = true;
                        return boundary < 0 ? deadline - 1 : deadline + static_cast<uint64_t>(boundary);
                    });
                if (!observed || !cleaned || completed != (boundary < 0))
                {
                    return false;
                }
            }
        }
        for (size_t index = 1; index < parsed.size(); ++index)
        {
            seen.insert(parsed[index].m_name);
        }
        source.m_controls.clear();
    }
    return seen.size() == count && seen.count(own.m_name) == 0;
}

/** 将一个测试提供的节点写入固定缓冲，供构造观察用帧
@param [in] point 用例准备的合法节点
@param [out] bytes 完整发现表
@param [in] extra 额外合法节点，空指针只编码首项
@return 已编码完整节点时返回 true
*/
static bool GatewayWireDirectory(const NetInterfaceDirectoryPoint& point, std::string& bytes,
    const std::vector<NetInterfaceDirectoryPoint>* extra = nullptr)
{
    std::vector<NetInterfaceDirectoryNodeData> records(1 + (extra ? extra->size() : 0));
    for (size_t index = 0; index < records.size(); ++index)
    {
        const NetInterfaceDirectoryPoint& current = index == 0 ? point : (*extra)[index - 1];
        if (current.m_name.size() >= sizeof(records[index].m_name) || current.m_address.size() >= sizeof(records[index].m_address))
        {
            return false;
        }
        records[index].m_structSize = sizeof(records[index]);
        records[index].m_version = 1;
        std::memcpy(records[index].m_name, current.m_name.c_str(), current.m_name.size() + 1);
        std::memcpy(records[index].m_address, current.m_address.c_str(), current.m_address.size() + 1);
        records[index].m_port = current.m_port;
        records[index].m_capacity = current.m_capacity;
        records[index].m_boot = current.m_boot;
    }
    uint8_t output[NET_INTERFACE_DIRECTORY_BYTES];
    uint32_t size = 0;
    if (NetInterface::directoryEncodeNodes(records.data(), static_cast<uint32_t>(records.size()),
        output, sizeof(output), &size) != NI_OK)
    {
        return false;
    }
    bytes.assign(reinterpret_cast<const char*>(output), size);
    return true;
}

/** 提交包含或撤销一个真实服务实例的完整节点广告
@param [in,out] node 被测网关，仅接收线路消息
@param [in] peer,point,revision,available 物理来源、认证节点端点、该启动的修订和服务是否存在
@param [in] capacity 服务广告的可用总容量
@return 成功构成并消费本帧
*/
static bool GatewayWireAdvertise(NetGatewayNode& node, uint64_t peer, const NetInterfaceDirectoryPoint& point,
    uint64_t revision, bool available, uint8_t capacity = 1)
{
    std::string bytes;
    ProtoMessage frameBody;
    if (!GatewayWireDirectory(point, bytes) || !frameBody.from(bytes))
    {
        return false;
    }
    const int32_t keys[] = {NI_GATEWAY_SERVICE_COUNT, NI_GATEWAY_INSTANCE, NI_GATEWAY_TARGET_PRODUCT, NI_GATEWAY_CAPACITY,
        NI_GATEWAY_WEIGHT, NI_GATEWAY_WINDOW, NI_GATEWAY_ACTIVE};
    const uint8_t values[][4] = {{static_cast<uint8_t>(available ? 1 : 0), 0, 0, 0}, {7, 0, 0, 0}, {42, 0, 0, 0},
        {capacity, 0, 0, 0}, {1, 0, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 0}};
    for (size_t index = 0; index < (available ? sizeof(keys) / sizeof(keys[0]) : 1); ++index)
    {
        Variant value;
        if (!value.assignBytes(values[index], 4, Variant::INT32))
        {
            return false;
        }
        frameBody.setKeyValue(keys[index], value, index == 0 ? 0 : 2);
    }
    if (!GatewayWireSerialize(frameBody, bytes))
    {
        return false;
    }
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_EVENT;
    frame.m_messageType = NI_GATEWAY_NODE_SNAPSHOT;
    frame.m_requestId = revision;
    frame.m_payload = reinterpret_cast<const uint8_t*>(bytes.data());
    frame.m_payloadSize = static_cast<uint32_t>(bytes.size());
    auto& source = (node.*netNodeTestMember(NetNodeTestPeers()))[peer];
    source.m_role = NI_LINK_NODE;
    source.m_name = point.m_name;
    return (node.*netNodeTestMember(NetGatewayNodeOnSnapshotAccess()))(peer, frame);
}

/** 检查跨节点 OPEN 在到期前后的提交、回收和两端通知
@param [in] state 下一跳在期限内的接纳状态
@return 超时只通知已获知通道的一方，已提交的 OPEN 有匹配的 CLOSE
*/
static bool GatewayWireOpenSubmission(GatewayWireOpenState state)
{
    NetGatewayNodeConfig config;
    config.m_policy.m_openTimeoutMs = 5;
    config.m_controls.initialCapacity = config.m_controls.maximumCapacity = state == BehindControl ? 3 : (state == BlockedOpen ? 1 : 2);
    NetGatewayNode node(GatewayWirePoint(0).m_name, "", "", config, NetGatewayReceiveConfig());
    NetGatewayWireReceiver clock(node, 0, 0, 100);
    if (!clock.observe([](uint64_t, const NetInterfaceTunnelRecord&) -> int32_t { return NI_INVALID_STATE; }) ||
        !GatewayWireAdvertise(node, 2, GatewayWirePoint(2), 1, true, 2)) { return false; }
    auto& peers = node.*netNodeTestMember(NetNodeTestPeers());
    peers[1].m_role = NI_LINK_CLIENT;
    peers[2].m_discoverySent = true;
    peers[2].m_discoverAt = 100;
    const auto flush = netNodeTestMember(NetGatewayFlushControlsAccess());
    if (state == BehindControl)
    {
        NetInterfaceFrame prior = {};
        prior.m_kind = NI_RESPONSE;
        prior.m_requestId = 99;
        prior.m_messageType = NI_GATEWAY_DISCOVER;
        std::string directory;
        if (!GatewayWireDirectory(GatewayWirePoint(0), directory) ||
            (node.*netNodeTestMember(NetNodeTestQueueControl()))(2, prior, directory) != NI_OK) { return false; }
    }
    ProtoMessage open;
    const uint8_t productBytes[4] = {42, 0, 0, 0}, channelBytes[8] = {5, 0, 0, 0, 0, 0, 0, 0};
    Variant product, channel;
    if (!product.assignBytes(productBytes, sizeof(productBytes), Variant::INT32) ||
        !channel.assignBytes(channelBytes, sizeof(channelBytes), Variant::UINT64)) { return false; }
    open.setKeyValue(NI_GATEWAY_TARGET_PRODUCT, product);
    open.setKeyValue(NI_GATEWAY_CHANNEL, channel);
    std::string bytes;
    if (!GatewayWireSerialize(open, bytes))
    {
        return false;
    }
    NetInterfaceFrame request = {};
    request.m_kind = NI_REQUEST;
    request.m_requestId = 7;
    request.m_messageType = NI_GATEWAY_OPEN;
    request.m_payload = reinterpret_cast<const uint8_t*>(bytes.data());
    request.m_payloadSize = static_cast<uint32_t>(bytes.size());
    if (!(node.*netNodeTestMember(NetGatewayReceiveControlAccess()))(1, request) ||
        (node.*netNodeTestMember(NetNodeTestPendingOpens())).size() != 1) { return false; }
    if (state == BehindControl)
    {
        // 同一队首之后的两个请求同时到期；三个槽已用满，回执必须复用被撤回的槽。
        const uint8_t nextChannel[8] = {6, 0, 0, 0, 0, 0, 0, 0};
        if (!channel.assignBytes(nextChannel, sizeof(nextChannel), Variant::UINT64))
        {
            return false;
        }
        open.setKeyValue(NI_GATEWAY_CHANNEL, channel);
        if (!GatewayWireSerialize(open, bytes))
        {
            return false;
        }
        request.m_requestId = 8;
        request.m_payload = reinterpret_cast<const uint8_t*>(bytes.data());
        request.m_payloadSize = static_cast<uint32_t>(bytes.size());
        if (!(node.*netNodeTestMember(NetGatewayReceiveControlAccess()))(1, request) ||
            (node.*netNodeTestMember(NetNodeTestPendingOpens())).size() != 2) { return false; }
    }

    bool writable = state == SubmittedOpen;
    uint32_t attempted = 0, priorFrames = 0, opens = 0, closes = 0, replies = 0;
    uint64_t openedChannel = 0;
    NetGatewayDiscoveryProbe receiver(node);
    receiver.m_submit = [&](uint64_t peer, const NetInterfaceFrame& frame) -> int32_t
    {
        ProtoMessage body;
        if (!body.from(frame.m_payload, frame.m_payloadSize))
        {
            return NI_PROTOCOL_ERROR;
        }
        if (peer == 1 && frame.m_kind == NI_RESPONSE && frame.m_requestId == 7 + replies && frame.m_messageType == NI_GATEWAY_OPEN &&
            body.hasResponseStatus() && body.getCode() == NI_TIMEOUT) { ++replies; return NI_OK; }
        if (peer == 2 && frame.m_messageType == NI_GATEWAY_DISCOVER && frame.m_requestId == 99)
        {
            if (!writable)
            {
                return NI_LIMIT_EXCEEDED;
            }
            ++priorFrames;
            return NI_OK;
        }
        if (peer == 2 && frame.m_messageType == NI_GATEWAY_MESH_OPEN && frame.m_kind == NI_REQUEST && frame.m_requestId == 1)
        {
            ++attempted;
            if (!writable)
            {
                return NI_LIMIT_EXCEEDED;
            }
            ++opens;
            return NetInterfaceDirectory::number(body, NI_GATEWAY_CHANNEL, openedChannel) && openedChannel != 0 ? NI_OK : NI_PROTOCOL_ERROR;
        }
        uint64_t closedChannel = 0;
        if (peer == 2 && frame.m_kind == NI_EVENT && frame.m_messageType == NI_GATEWAY_CHANNEL_CLOSE &&
            NetInterfaceDirectory::number(body, NI_GATEWAY_CHANNEL, closedChannel) && openedChannel != 0 && closedChannel == openedChannel)
        {
            ++closes;
            return NI_OK;
        }
        return NI_PROTOCOL_ERROR;
    };
    clock.advanceClock(104);
    (node.*flush)();
    if (attempted != (state == BehindControl ? 0U : 1U) || opens != (state == SubmittedOpen ? 1U : 0U) ||
        priorFrames || replies || closes || peers[1].m_closing || peers[2].m_closing) { return false; }
    clock.advanceClock(105);
    if (state != BlockedOpen)
    {
        (node.*netNodeTestMember(NetNodeTestPollMesh()))();
    }
    if (state == BehindControl && peers[2].m_blockedSince != 104)
    {
        return false;
    }
    writable = true;
    (node.*flush)();
    (node.*flush)(); // 目标队首到期发生在请求方本轮提交之后。
    return priorFrames == (state == BehindControl ? 1U : 0U) && attempted == (state == BehindControl ? 0U : 1U) &&
        opens == (state == SubmittedOpen ? 1U : 0U) && closes == opens && replies == (state == BehindControl ? 2U : 1U) &&
        (node.*netNodeTestMember(NetNodeTestPendingOpens())).empty() && (node.*netNodeTestMember(NetNodeTestRoutes())).empty() &&
        (node.*netNodeTestMember(NetNodeTestChannels())).empty() && !peers[1].m_closing && !peers[2].m_closing &&
        peers[2].m_active == 0 && peers[2].m_blockedSince == 0 &&
        peers[1].m_controls.empty() && peers[2].m_controls.empty();
}

/** 验证开通请求在前序控制帧阻塞、自身阻塞和已提交时的期限
@return 三种提交状态均正确收尾时返回 true
*/
static bool GatewayWireOpenSubmissionDeadlines()
{
    return GatewayWireOpenSubmission(BehindControl) && GatewayWireOpenSubmission(BlockedOpen) && GatewayWireOpenSubmission(SubmittedOpen);
}

/** 验证稳定候选每轮的连接比较数，以及端点移动、同名替换和关闭后的拨号决定
@return 既有链路不重复拨号，失效地址按期限与本轮预算重试
*/
static bool GatewayWireCandidateConnections()
{
    NetGatewayNodeConfig config;
    config.m_policy.m_retryInitialMs = config.m_policy.m_retryMaxMs = 1;
    NetObjectPool<NetGatewayNodeConnection> connections(config.m_outboundRecords);
    NetGatewayNode node(GatewayWirePoint(0).m_name, "", "", config, NetGatewayReceiveConfig());
    NetGatewayWireReceiver clock(node, 0, 0, 1000);
    if (!clock.observe([](uint64_t, const NetInterfaceTunnelRecord&) -> int32_t { return NI_INVALID_STATE; }))
    {
        return false;
    }
    auto& outbound = node.*netNodeTestMember(GatewayWireOutboundAccess());
    auto& peers = node.*netNodeTestMember(NetNodeTestPeers());
    auto& sequence = node.*netNodeTestMember(NetNodeTestLastOutbound());
    const auto& candidates = node.*netNodeTestMember(NetNodeTestCandidates());
    const auto poll = netNodeTestMember(NetNodeTestPollMesh());
    NetLinkTransportListener& listener = node.*netNodeTestMember(NetNodeTestLocalListener());
    const uint64_t dialPrefix = UINT64_C(0x4000000000000000);
    for (uint32_t index = 1; index <= 16; ++index)
    {
        const NetInterfaceDirectoryPoint point = GatewayWirePoint(index);
        if (node.addSeed(point.m_address, point.m_port) != NI_OK)
        {
            return false;
        }
        if (index <= 8)
        {
            NetObjectReference<NetGatewayNodeConnection> dial;
            const uint64_t id = dialPrefix | ++sequence;
            if (connections.create(dial, listener, config.m_outbound, id, point.m_address, point.m_port) != NI_OK)
            {
                return false;
            }
            outbound[id] = dial;
        }
        else if (index == 16)
        {
            // 此固定种子从未收到成员通告，仅经端点匹配被动连接。
            peers[index].m_role = NI_LINK_NODE;
            peers[index].m_name = point.m_name;
            peers[index].m_node = point;
        }
        else if (!GatewayWireAdvertise(node, index, point, 1, false))
        {
            return false;
        }
    }
    (node.*poll)();
    for (uint32_t round = 0; round < 3; ++round)
    {
        s_candidateComparisons = 0;
        (node.*poll)();
        if (sequence != 8 || s_candidateComparisons != 16)
        {
            return false;
        }
    }
    // 另一物理连接接续同名节点并改址。旧固定种子仍能通过已认证名称匹配它。
    NetInterfaceDirectoryPoint moved = GatewayWirePoint(9);
    moved.m_port += 100;
    if (!GatewayWireAdvertise(node, 109, moved, 2, false))
    {
        return false;
    }
    (node.*netNodeTestMember(NetNodeTestOnLinkClosed()))(9, NI_CANCELLED);
    (node.*poll)();
    if (sequence != 8 || candidates.size() != 17)
    {
        return false;
    }
    s_candidateComparisons = 0;
    (node.*poll)();
    if (sequence != 8 || s_candidateComparisons != 17)
    {
        return false;
    }

    // 无名称关联的旧地址则需要重新拨号。主动链路同时关闭，它须先遵守退避期限。
    moved = GatewayWirePoint(16);
    moved.m_port += 100;
    if (!GatewayWireAdvertise(node, 16, moved, 1, false))
    {
        return false;
    }
    outbound.find(dialPrefix | 1)->second->m_closed = true;
    (node.*poll)();
    const auto first = candidates.find(std::make_pair(moved.m_address, 12001U));
    const auto oldAddress = candidates.find(std::make_pair(moved.m_address, 12016U));
    if (sequence != 9 || first == candidates.end() || oldAddress == candidates.end() ||
        first->second->m_retryAt != 1001 || oldAddress->second->m_retryAt != 1001) { return false; }
    (node.*poll)();
    if (sequence != 9)
    {
        return false;
    }
    clock.advanceClock(1001);
    (node.*poll)();
    if (sequence != 10 || first->second->m_retryAt != 1002 || oldAddress->second->m_retryAt != 1001)
    {
        return false;
    }
    (node.*poll)();
    return sequence == 11 && oldAddress->second->m_retryAt == 1002;
}

/** 各次拨号均失败且下一轮开始前已过退避期，仍须轮到后续种子
@return 每轮只拨一个候选，未轮到的动态成员到期后从其后继继续。
*/
static bool GatewayWireDialRotation()
{
    NetGatewayNodeConfig config;
    config.m_policy.m_dialsPerPoll = 1;
    config.m_policy.m_retryInitialMs = config.m_policy.m_retryMaxMs = 1;
    config.m_policy.m_memberLifetimeMs = 7;
    config.m_outboundRecords.initialCapacity = config.m_outboundRecords.maximumCapacity = 1;
    NetGatewayNode node(GatewayWirePoint(0).m_name, "", "", config, NetGatewayReceiveConfig());
    NetGatewayWireReceiver clock(node, 0, 0, 1000);
    if (!clock.observe([](uint64_t, const NetInterfaceTunnelRecord&) -> int32_t { return NI_INVALID_STATE; }))
    {
        return false;
    }
    const auto first = GatewayWirePoint(1);
    const auto second = GatewayWirePoint(2);
    const auto dynamic = GatewayWirePoint(3);
    const auto last = GatewayWirePoint(4);
    if (node.addSeed(first.m_address, first.m_port) != NI_OK ||
        node.addSeed(second.m_address, second.m_port) != NI_OK ||
        (node.*netNodeTestMember(NetNodeTestRemember()))(dynamic, false) != NI_OK ||
        node.addSeed(last.m_address, last.m_port) != NI_OK) { return false; }
    const auto& candidates = node.*netNodeTestMember(NetNodeTestCandidates());
    const auto poll = netNodeTestMember(NetNodeTestPollMesh());
    const auto& sequence = node.*netNodeTestMember(NetNodeTestLastOutbound());
    const auto checkDial = [&](uint64_t now, const NetInterfaceDirectoryPoint& expected) -> bool
    {
        const uint64_t before = sequence;
        clock.advanceClock(now);
        (node.*poll)();
        const auto found = candidates.find(std::make_pair(expected.m_address, expected.m_port));
        return sequence == before + 1 && found != candidates.end() && found->second->m_retryAt == now + 1;
    };
    // 第二个种子轮到时临时占用唯一连接槽，释放后仍应先尝试该种子。
    if (!checkDial(1000, first))
    {
        return false;
    }
    NetObjectReference<NetGatewayNodeConnection> held;
    auto& pool = node.*netNodeTestMember(GatewayWireOutboundPoolAccess());
    NetLinkTransportListener& listener = node.*netNodeTestMember(NetNodeTestLocalListener());
    if (pool->create(held, listener, config.m_outbound, 99, first.m_address, first.m_port) != NI_OK)
    {
        return false;
    }
    clock.advanceClock(1001);
    (node.*poll)();
    if (sequence != 1)
    {
        return false;
    }
    held.reset();
    // 1006 轮之后轮到动态项；1007 轮开始时它已过期，三个固定种子均可立即重试。
    return checkDial(1002, second) && checkDial(1003, dynamic) && checkDial(1004, last) &&
        checkDial(1005, first) && checkDial(1006, second) && checkDial(1007, last) && candidates.size() == 3 && checkDial(1008, first);
}

/** 用节点的时钟和实际快照输入核对成员刷新、退役与到期扫描次数
@return 普通轮询及稳定刷新均未遍历，到期、容量回滚和时钟边界符合预期。
*/
static bool GatewayWireMemberExpiry()
{
    NetGatewayNodeConfig config;
    config.m_policy.m_memberLifetimeMs = 10000;
    config.m_candidates.initialCapacity = config.m_candidates.maximumCapacity = 8;
    config.m_retiredBoots.initialCapacity = config.m_retiredBoots.maximumCapacity = 1;
    NetGatewayNode node(GatewayWirePoint(0).m_name, "", "", config, NetGatewayReceiveConfig());
    NetGatewayWireReceiver clock(node, 0, 0, 0);
    if (!clock.observe([](uint64_t, const NetInterfaceTunnelRecord&) -> int32_t { return NI_INVALID_STATE; }))
    {
        return false;
    }
    const auto& members = node.*netNodeTestMember(NetNodeTestMembers());
    auto& peers = node.*netNodeTestMember(NetNodeTestPeers());
    bool& dirty = node.*netNodeTestMember(GatewayWireCacheDirtyAccess());
    const auto remember = netNodeTestMember(NetNodeTestRemember());
    const auto expire = netNodeTestMember(NetNodeTestExpireMembers());
    NetExecution execution;
    NetExecutionScope scope(execution);
    const auto checkExpiry = [&](uint64_t now, uint32_t visits, size_t count) -> bool
    {
        clock.advanceClock(now);
        s_memberVisits = 0;
        execution.beginLocal();
        (node.*expire)(now);
        return s_memberVisits == visits && members.size() == count;
    };
    NetInterfaceDirectoryPoint point = GatewayWirePoint(1);
    if (!checkExpiry(0, 0, 0) || node.addSeed(point.m_address, point.m_port) != NI_OK)
    {
        return false;
    }
    for (uint32_t i = 1; i <= 8; ++i)
    {
        if (!GatewayWireAdvertise(node, i, GatewayWirePoint(i), 1, false) || peers[i].m_closing)
        {
            return false;
        }
    }
    if (s_memberVisits != 28 || !checkExpiry(4999, 0, 8))
    {
        return false;
    }
    clock.advanceClock(5000);
    dirty = false;
    for (uint32_t i = 1; i <= 8; ++i)
    {
        if (!GatewayWireAdvertise(node, i, GatewayWirePoint(i), 2, false) || peers[i].m_closing)
        {
            return false;
        }
    }
    const NetGatewayNodeMember& first = *members.find(point.m_name)->second;
    if (s_memberVisits || dirty || first.m_seen != 5000 || first.m_revision != 2)
    {
        return false;
    }
    clock.advanceClock(6000);
    ++point.m_capacity;
    if ((node.*remember)(point, false) != NI_OK || dirty || first.m_seen != 5000 ||
        (node.*remember)(point, true) != NI_OK || !dirty || first.m_seen != 6000 ||
        first.m_revision != 2 || first.m_point.m_capacity != point.m_capacity || s_memberVisits) { return false; }
    clock.advanceClock(6500);
    ++point.m_boot;
    NetInterfaceDirectoryPoint moved = point;
    moved.m_port += 100;
    // 旧端点是固定种子，换址时已满的候选池不能复用它；随后同端点换代须能取得唯一退役槽。
    if (!GatewayWireAdvertise(node, 90, moved, 1, false) || !peers[90].m_closing || first.m_seen != 6000)
    {
        return false;
    }
    s_memberVisits = 0;
    dirty = false;
    if (!GatewayWireAdvertise(node, 91, point, 1, false) || peers[91].m_closing || !dirty || s_memberVisits ||
        first.m_seen != 6500 || first.m_revision != 1 || first.m_point.m_boot != point.m_boot) { return false; }
    for (uint32_t i = 0; i < 3; ++i)
    {
        (node.*netNodeTestMember(NetNodeTestPollMesh()))();
        if (s_memberVisits)
        {
            return false;
        }
    }
    // 原最早点已续期，此处只重算一次。随后七个成员同时到期，最后留下的成员再续期。
    if (!checkExpiry(9999, 0, 8) || !checkExpiry(10000, 9, 8) || !checkExpiry(10000, 0, 8))
    {
        return false;
    }
    const uint32_t remaining = execution.remainingWaitMs(20000);
    if (remaining == 0 || remaining > 5000 ||
        !checkExpiry(14999, 0, 8) || !checkExpiry(15000, 9, 1) || !members.count(point.m_name)) { return false; }
    clock.advanceClock(16000);
    if (!GatewayWireAdvertise(node, 91, point, 2, false) || peers[91].m_closing ||
        !checkExpiry(16499, 0, 1) || !checkExpiry(16500, 2, 1) || !checkExpiry(16500, 0, 1) ||
        !checkExpiry(25999, 0, 1) || !checkExpiry(26000, 1, 0) || !checkExpiry(26000, 0, 0) ||
        execution.remainingWaitMs(20000) != 20000) { return false; }

    // 一个期限恰可到达最大时刻，另一个越界；前者按时到期，后者不能回绕为近期唤醒。
    clock.advanceClock(UINT64_MAX - 10000);
    if ((node.*remember)(point, true) != NI_OK)
    {
        return false;
    }
    clock.advanceClock(UINT64_MAX - 9999);
    const NetInterfaceDirectoryPoint previous = GatewayWirePoint(14);
    NetInterfaceDirectoryPoint other = previous;
    ++other.m_boot;
    if (!GatewayWireAdvertise(node, 94, previous, 1, false) || peers[94].m_closing ||
        !GatewayWireAdvertise(node, 95, other, 1, false) || peers[95].m_closing ||
        !checkExpiry(UINT64_MAX - 1, 0, 2) || !checkExpiry(UINT64_MAX, 3, 1) || !members.count(other.m_name) ||
        !checkExpiry(UINT64_MAX, 0, 1) || !GatewayWireAdvertise(node, 96, previous, 1, false) ||
        !peers[96].m_closing || members.begin()->second->m_point.m_boot != other.m_boot) { return false; }
    // 调整受控时钟后重新认证该成员，较早的可达期限必须重新安排。
    clock.advanceClock(100);
    if ((node.*remember)(other, true) != NI_OK)
    {
        return false;
    }
    // 认证身份在同端点替换，容量与 boot 数值不变仍需要发布含新名字的缓存。
    dirty = false;
    const std::string oldName = other.m_name;
    other.m_name = GatewayWirePoint(5).m_name;
    return (node.*remember)(other, true) == NI_OK && dirty && !members.count(oldName) && members.count(other.m_name) &&
        checkExpiry(10099, 0, 1) && checkExpiry(10100, 2, 0);
}

/** 在三十二个实际成员中逐批到期，核对被清理的候选及每批查找次数
@return 动态端点只随当前成员到期，已提升的固定种子保留，截止前无候选查找
*/
static bool GatewayWireExpiredCandidates()
{
    NetGatewayNodeConfig config;
    config.m_policy.m_memberLifetimeMs = 10000;
    NetGatewayNode node(GatewayWirePoint(0).m_name, "", "", config, NetGatewayReceiveConfig());
    NetGatewayWireReceiver clock(node, 0, 0, 0);
    if (!clock.observe([](uint64_t, const NetInterfaceTunnelRecord&) -> int32_t { return NI_INVALID_STATE; }))
    {
        return false;
    }
    const auto remember = netNodeTestMember(NetNodeTestRemember());
    const auto& members = node.*netNodeTestMember(NetNodeTestMembers());
    const auto& candidates = node.*netNodeTestMember(NetNodeTestCandidates());
    const auto pointAt = [](uint32_t i) -> NetInterfaceDirectoryPoint
    {
        NetInterfaceDirectoryPoint point = GatewayWirePoint(i);
        if (i == 7 || i == 16)
        {
            point.m_address = "2001:db8::1";
        }
        return point;
    };
    for (uint32_t i = 1; i <= 32; ++i)
    {
        if ((node.*remember)(pointAt(i), true) != NI_OK)
        {
            return false;
        }
    }
    const NetInterfaceDirectoryPoint seed = pointAt(1);
    clock.advanceClock(1000);
    if (node.addSeed(seed.m_address, seed.m_port) != NI_OK || (node.*remember)(seed, true) != NI_OK)
    {
        return false;
    }
    clock.advanceClock(2000);
    for (uint32_t i = 2; i <= 32; ++i)
    {
        if (i != 7 && (node.*remember)(pointAt(i), true) != NI_OK)
        {
            return false;
        }
    }
    clock.advanceClock(5000);
    NetInterfaceDirectoryPoint replacement = pointAt(16);
    replacement.m_name = pointAt(100).m_name;
    if ((node.*remember)(replacement, true) != NI_OK || members.count(pointAt(16).m_name))
    {
        return false;
    }
    const auto expire = [&](uint64_t now, uint32_t visits, uint32_t lookups, size_t memberCount, size_t candidateCount) -> bool
    {
        clock.advanceClock(now);
        s_memberVisits = s_expiryCandidateLookups = 0;
        (node.*netNodeTestMember(NetNodeTestExpireMembers()))(now);
        return s_memberVisits == visits && s_expiryCandidateLookups == lookups &&
            members.size() == memberCount && candidates.size() == candidateCount;
    };
    if (!expire(9999, 0, 0, 32, 32) || !expire(10000, 32, 1, 31, 31))
    {
        return false;
    }
    const std::string ipv6 = "2001:0db8:0000:0000:0000:0000:0000:0001";
    for (uint32_t i = 1; i <= 32; ++i)
    {
        const NetInterfaceDirectoryPoint point = pointAt(i);
        const auto candidate = candidates.find(std::make_pair(i == 7 || i == 16 ? ipv6 : point.m_address, point.m_port));
        if (i == 7)
        {
            if (candidate != candidates.end() || members.count(point.m_name))
            {
                return false;
            }
        }
        else if (candidate == candidates.end() || candidate->second->m_seed != (i == 1) ||
            candidate->second->m_expectedName != (i == 16 ? replacement.m_name : point.m_name)) { return false; }
    }
    const auto fixed = std::make_pair(seed.m_address, seed.m_port);
    const auto renamed = std::make_pair(ipv6, replacement.m_port);
    return expire(10999, 0, 0, 31, 31) && expire(11000, 31, 1, 30, 31) && candidates.count(fixed) && !members.count(seed.m_name) &&
        expire(12000, 30, 29, 1, 2) && members.count(replacement.m_name) && candidates.count(renamed) &&
        expire(15000, 1, 1, 0, 1) && candidates.count(fixed) && !candidates.count(renamed) && expire(15000, 0, 0, 0, 1);
}

/** 验证零毫秒接收的真实快照可选路，并遵守寿命和跨连接修订下限
@return 零起点、到期、撤销、迟到快照及恢复全部符合预期时返回 true
*/
static bool GatewayWireZeroSnapshot()
{
    NetGatewayNodeConfig config;
    config.m_policy.m_snapshotLifetimeMs = 9;
    NetGatewayNode node(GatewayWirePoint(0).m_name, "", "", config, NetGatewayReceiveConfig());
    NetGatewayWireReceiver clock(node, 0, 0, 0);
    // 仅接管测试时钟；本场景不提交任何隧道记录
    if (!clock.observe([](uint64_t, const NetInterfaceTunnelRecord&) { return NI_OK; }))
    {
        return false;
    }
    const NetInterfaceDirectoryPoint point = GatewayWirePoint(1);
    auto& peers = node.*netNodeTestMember(NetNodeTestPeers());
    const auto select = netNodeTestMember(NetNodeTestSelect());
    NetGatewayNodeSelection choice = {};
    if (!GatewayWireAdvertise(node, 2, point, 10, true) || peers[2].m_closing ||
        peers[2].m_snapshotReceived != 0 || peers[2].m_snapshotRevision != 10 ||
        !(node.*select)(1, 42, 0, 0, choice) || choice.m_peer != 2 ||
        !(node.*select)(1, 42, 0, 8, choice) || choice.m_peer != 2 ||
        (node.*select)(1, 42, 0, 9, choice))
    {
        return false;
    }
    clock.advanceClock(9);
    if (!GatewayWireAdvertise(node, 2, point, 11, true) ||
        !(node.*select)(1, 42, 0, 9, choice) || choice.m_peer != 2)
    {
        return false;
    }
    clock.advanceClock(10);
    if (!GatewayWireAdvertise(node, 3, point, 13, false) || peers[3].m_closing ||
        peers[2].m_revisionFloor != 13 || !peers[2].m_remoteServices.empty())
    {
        return false;
    }
    (node.*netNodeTestMember(NetNodeTestOnLinkClosed()))(3, NI_CANCELLED);
    if ((node.*select)(1, 42, 0, 10, choice) || !GatewayWireAdvertise(node, 2, point, 12, true) ||
        peers[2].m_closing || (node.*select)(1, 42, 0, 10, choice))
    {
        return false;
    }
    clock.advanceClock(11);
    const bool valid = GatewayWireAdvertise(node, 2, point, 14, true) && !peers[2].m_closing &&
        (node.*select)(1, 42, 0, 11, choice) && choice.m_peer == 2;
    std::printf("SNAPSHOT_ZERO_ORIGIN valid=%u\n", valid ? 1U : 0U);
    return valid;
}

/** 验证跨物理链路撤销、重启换代、退役记录过期以及唯一槽位的原子替换
@return 路由选择、候选地址、成员身份及关闭行为均符合完整帧的先后关系时返回 true
*/
bool NetGatewayNodeWireTest::membership()
{
    if (!GatewayWireCandidateConnections() || !GatewayWireDialRotation() || !GatewayWireMemberExpiry() ||
        !GatewayWireExpiredCandidates() || !GatewayWireZeroSnapshot())
    {
        return false;
    }
    NetGatewayNodeConfig config;
    if (config.m_retiredBoots.initialCapacity != 2 || config.m_retiredBoots.maximumCapacity != 4096)
    {
        return false;
    }
    config.m_policy.m_snapshotLifetimeMs = 9;
    config.m_members.initialCapacity = config.m_members.maximumCapacity = 1;
    config.m_retiredBoots.initialCapacity = config.m_retiredBoots.maximumCapacity = 2;
    config.m_candidates.initialCapacity = config.m_candidates.maximumCapacity = 1;
    NetGatewayNode node(GatewayWirePoint(0).m_name, "", "", config, NetGatewayReceiveConfig());
    NetInterfaceDirectoryPoint point = GatewayWirePoint(1);
    NetInterfaceDirectoryPoint hint = GatewayWirePoint(2);
    hint.m_port = point.m_port;
    auto& peers = node.*netNodeTestMember(NetNodeTestPeers());
    auto& members = node.*netNodeTestMember(NetNodeTestMembers());
    const auto& candidates = node.*netNodeTestMember(NetNodeTestCandidates());
    const auto remember = netNodeTestMember(NetNodeTestRemember());
    const auto select = netNodeTestMember(NetNodeTestSelect());
    NetGatewayNodeSelection choice = {};
    if ((node.*remember)(hint, false) != NI_OK || !GatewayWireAdvertise(node, 2, point, 10, true) ||
        members.size() != 1 || !members.count(point.m_name) || members.count(hint.m_name) || peers[2].m_closing ||
        !(node.*select)(1, 42, 0, peers[2].m_snapshotReceived, choice) || choice.m_peer != 2)
    {
        return false;
    }
    if (!GatewayWireAdvertise(node, 3, point, 12, false))
    {
        return false;
    }
    const uint64_t seen = peers[3].m_snapshotReceived;
    (node.*netNodeTestMember(NetNodeTestOnLinkClosed()))(3, NI_CANCELLED);
    if ((node.*select)(1, 42, 0, seen, choice) || !GatewayWireAdvertise(node, 2, point, 11, true) ||
        (node.*select)(1, 42, 0, seen, choice) || members.begin()->second->m_revision != 12)
    {
        return false;
    }
    (node.*netNodeTestMember(NetNodeTestExpireMembers()))(UINT64_MAX);
    if (!members.empty() || !GatewayWireAdvertise(node, 10, point, 9, true) || !members.empty() ||
        (node.*select)(1, 42, 0, seen, choice))
    {
        return false;
    }
    // 到期的成员从仍在场的连接恢复；满池换址随后复用这一个动态候选槽。
    if (!GatewayWireAdvertise(node, 2, point, 13, true))
    {
        return false;
    }
    ++point.m_port;
    if (!GatewayWireAdvertise(node, 2, point, 14, true) || peers[2].m_closing ||
        !(node.*select)(1, 42, 0, peers[2].m_snapshotReceived, choice) || choice.m_peer != 2 ||
        candidates.size() != 1 || candidates.begin()->first.second != point.m_port ||
        (node.*remember)(hint, false) != NI_LIMIT_EXCEEDED)
    {
        return false;
    }
    NetInterfaceDirectoryPoint next = point;
    ++next.m_boot;
    if (!GatewayWireAdvertise(node, 4, next, 1, false) || !peers[2].m_closing || peers[4].m_closing ||
        !GatewayWireAdvertise(node, 5, point, 14, true) || !peers[5].m_closing ||
        (node.*remember)(point, false) != NI_OK || members.begin()->second->m_point.m_boot != next.m_boot ||
        (node.*select)(1, 42, 0, peers[4].m_snapshotReceived, choice))
    {
        return false;
    }
    // 一个活跃成员可以独立保留两个旧启动，第三次替换须在退役池满时保留现行代次。
    NetInterfaceDirectoryPoint third = next;
    ++third.m_boot;
    NetInterfaceDirectoryPoint fourth = third;
    ++fourth.m_boot;
    if (!GatewayWireAdvertise(node, 7, third, 1, true) || peers[7].m_closing || !peers[4].m_closing ||
        !GatewayWireAdvertise(node, 8, fourth, 1, false) || !peers[8].m_closing ||
        !GatewayWireAdvertise(node, 9, point, 15, true) || !peers[9].m_closing ||
        members.size() != 1 || members.begin()->second->m_point.m_boot != third.m_boot ||
        !(node.*select)(1, 42, 0, peers[7].m_snapshotReceived, choice) || choice.m_peer != 7)
    {
        return false;
    }
    // 有界保留期过去，断开的成员可以经全新认证来源重新加入。
    (node.*netNodeTestMember(NetNodeTestOnLinkClosed()))(7, NI_CANCELLED);
    (node.*netNodeTestMember(NetNodeTestExpireMembers()))(UINT64_MAX);
    if (!members.empty() || !GatewayWireAdvertise(node, 6, point, 1, true) || peers[6].m_closing)
    {
        return false;
    }
    const uint64_t received = peers[6].m_snapshotReceived;
    return received != 0 && (node.*select)(1, 42, 0, received, choice) && choice.m_peer == 6 &&
        (node.*select)(1, 42, 0, received + 8, choice) && choice.m_peer == 6 &&
        !(node.*select)(1, 42, 0, received + 9, choice);
}

/** 在可控时钟下检查稳定心跳、服务变化、编码失败和重试时的发布版本及正文
@return 快照正文、重试时机和修订号均符合预期时返回 true
*/
static bool GatewayWireSnapshotRefresh()
{
    const NetInterfaceDirectoryPoint own = GatewayWirePoint(0);
    NetGatewayNodeConfig config;
    config.m_policy.m_snapshotRefreshMs = 20;
    config.m_policy.m_snapshotCoalesceMs = 5;
    config.m_controls.initialCapacity = config.m_controls.maximumCapacity = 3;
    NetGatewayNode node(own.m_name, "", "", config, NetGatewayReceiveConfig());
    NetGatewayDiscoveryProbe probe(node);
    probe.m_endpoint = &own;
    NetGatewayWireReceiver clock(node, 0, 0, 100);
    if (!clock.observe([](uint64_t, const NetInterfaceTunnelRecord&) { return NI_OK; }))
    {
        return false;
    }
    auto& peers = node.*netNodeTestMember(NetNodeTestPeers());
    peers[3].m_role = NI_LINK_NODE;
    peers[3].m_discoverySent = true;
    peers[3].m_discoverAt = 100;
    auto& revision = node.*netNodeTestMember(NetNodeTestSnapshotRevision());
    auto& snapshot = node.*netNodeTestMember(NetNodeTestSnapshot());
    const auto tick = [&](uint64_t now)
    {
        clock.advanceClock(now);
        (node.*netNodeTestMember(NetNodeTestPollMesh()))();
    };
    tick(100);
    const std::string emptyServices = snapshot;
    tick(119);
    if (emptyServices.empty() || revision != 1 || probe.m_snapshotEncodes != 1)
    {
        return false;
    }
    tick(120);
    auto& frames = peers[3].m_controls;
    std::printf("SNAPSHOT_STABLE encodes=%u revision=%llu\n", probe.m_snapshotEncodes, static_cast<unsigned long long>(revision));
    if (probe.m_snapshotEncodes != 1 || revision != 2 || snapshot != emptyServices || frames.size() != 2 ||
        frames[0]->m_frame.m_requestId != 1 || frames[1]->m_frame.m_requestId != 2 ||
        frames[1]->m_frame.m_payloadSize != emptyServices.size() ||
        std::memcmp(frames[1]->m_payload.data(), emptyServices.data(), emptyServices.size()) != 0) { return false; }
    const uint64_t local = UINT64_C(0x8000000000000001);
    peers[local].m_role = NI_LINK_SERVICE;
    peers[local].m_product = 42;
    NetInterfaceFrame request = {};
    request.m_kind = NI_REQUEST;
    request.m_requestId = 1;
    request.m_messageType = NI_GATEWAY_SERVICE_READY;
    NetGatewayNodeService service;
    service.m_capacity = 3;
    service.m_weight = 1;
    if ((node.*netNodeTestMember(NetGatewayNodeRegisterAccess()))(own, local, request, service) != NI_OK ||
        !peers[local].m_serviceReady || probe.m_snapshotEncodes != 2) { return false; }
    tick(124);
    if (probe.m_snapshotEncodes != 2 || revision != 2)
    {
        return false;
    }
    probe.m_failEncode = true;
    tick(125);
    if (probe.m_snapshotEncodes != 3 || revision != 2 || snapshot != emptyServices)
    {
        return false;
    }
    probe.m_failEncode = false;
    tick(144);
    if (probe.m_snapshotEncodes != 3 || revision != 2)
    {
        return false;
    }
    tick(145);
    ProtoMessage added;
    uint64_t count = 0;
    if (probe.m_snapshotEncodes != 4 || revision != 3 || !added.from(snapshot) ||
        !NetInterfaceDirectory::number(added, NI_GATEWAY_SERVICE_COUNT, count) || count != 1) { return false; }
    // 两个旧心跳和服务回执占满控制池。释放后重试同一修订，不提前推进对端水位。
    if (peers[3].m_snapshotSent != 2 || frames.size() != 2)
    {
        return false;
    }
    frames.clear();
    peers[local].m_controls.clear();
    tick(146);
    if (probe.m_snapshotEncodes != 4 || revision != 3 || frames.size() != 1 ||
        frames.front()->m_frame.m_requestId != 3 || peers[3].m_snapshotSent != 3) { return false; }
    frames.clear();

    peers[4].m_role = NI_LINK_CLIENT;
    ProtoMessage open;
    const uint8_t product[] = {42, 0, 0, 0}, channel[] = {1, 0, 0, 0};
    std::string bytes;
    if (!open.setBytes(NI_GATEWAY_TARGET_PRODUCT, product, sizeof(product), Variant::INT32) ||
        !open.setBytes(NI_GATEWAY_CHANNEL, channel, sizeof(channel), Variant::INT32) || !GatewayWireSerialize(open, bytes)) { return false; }
    request.m_messageType = NI_GATEWAY_OPEN;
    request.m_payload = reinterpret_cast<const uint8_t*>(bytes.data());
    request.m_payloadSize = static_cast<uint32_t>(bytes.size());
    if ((node.*netNodeTestMember(NetNodeTestOpen()))(4, request, false) != NI_OK || peers[local].m_active != 1)
    {
        return false;
    }
    tick(150);
    uint64_t active = 0;
    if (probe.m_snapshotEncodes != 5 || revision != 4 || !added.from(snapshot) ||
        !NetInterfaceDirectory::number(added, NI_GATEWAY_ACTIVE, active, 2) || active != 1) { return false; }
    (node.*netNodeTestMember(NetNodeTestRetire()))(1, UINT64_MAX, NI_CANCELLED);
    tick(155);
    if (probe.m_snapshotEncodes != 6 || revision != 5 || !added.from(snapshot) ||
        !NetInterfaceDirectory::number(added, NI_GATEWAY_ACTIVE, active, 2) || active != 0) { return false; }
    (node.*netNodeTestMember(GatewayWireCloseAccess()))(local, NI_CANCELLED);
    tick(160);
    if (probe.m_snapshotEncodes != 7 || revision != 6 || snapshot != emptyServices)
    {
        return false;
    }
    revision = UINT64_MAX;
    tick(180);
    return revision == UINT64_MAX && probe.m_snapshotEncodes == 7 && snapshot == emptyServices;
}

/** 每轮刷新修订，三个节点共用一个真实控制槽，发现回包经正式入口完成
@return 每六次提交中各节点都收到一次新快照和一次新的发现请求
*/
static bool GatewayWireMeshControlRotation()
{
    const NetInterfaceDirectoryPoint own = GatewayWirePoint(0);
    NetGatewayNodeConfig config;
    config.m_policy.m_snapshotRefreshMs = 1;
    config.m_policy.m_discoveryIntervalMs = 1;
    config.m_policy.m_controlFramesPerPeer = 1;
    config.m_controls.initialCapacity = config.m_controls.maximumCapacity = 1;
    NetGatewayNode node(own.m_name, "", "", config, NetGatewayReceiveConfig());
    NetGatewayDiscoveryProbe probe(node);
    probe.m_endpoint = &own;
    NetGatewayWireReceiver clock(node, 0, 0, 100);
    if (!clock.observe([](uint64_t, const NetInterfaceTunnelRecord&) { return NI_OK; }))
    {
        return false;
    }
    auto& peers = node.*netNodeTestMember(NetNodeTestPeers());
    for (uint64_t peer = 1; peer <= 3; ++peer)
    {
        peers[peer].m_role = NI_LINK_NODE;
    }
    std::string directory;
    if (!GatewayWireDirectory(own, directory))
    {
        return false;
    }
    uint32_t snapshots[3] = {}, discoveries[3] = {};
    uint64_t sentPeer = 0;
    NetInterfaceFrame sent = {};
    // 观察正式 FIFO 交给运输的一帧，正文仅在调用期间核对。
    probe.m_submit = [&](uint64_t peer, const NetInterfaceFrame& frame) -> int32_t
    {
        if (sentPeer != 0 || peer < 1 || peer > 3)
        {
            return NI_INVALID_STATE;
        }
        sentPeer = peer;
        sent = frame;
        sent.m_payload = nullptr;
        if (frame.m_messageType == NI_GATEWAY_NODE_SNAPSHOT)
        {
            ProtoMessage message;
            uint64_t services = 0;
            if (frame.m_kind != NI_EVENT || !message.from(frame.m_payload, frame.m_payloadSize) ||
                !NetInterfaceDirectory::number(message, NI_GATEWAY_SERVICE_COUNT, services) || services != 0)
            {
                return NI_INVALID_STATE;
            }
            ++snapshots[peer - 1];
        }
        else if (frame.m_kind == NI_REQUEST && frame.m_messageType == NI_GATEWAY_DISCOVER &&
            frame.m_payloadSize == 0 && frame.m_requestId == discoveries[peer - 1] + 1)
        {
            ++discoveries[peer - 1];
        }
        else
        {
            return NI_INVALID_STATE;
        }
        return NI_OK;
    };
    for (uint32_t round = 1; round <= 18; ++round)
    {
        const uint64_t now = 99 + round;
        clock.advanceClock(now);
        sentPeer = 0;
        (node.*netNodeTestMember(NetNodeTestPollMesh()))();
        (node.*netNodeTestMember(NetGatewayFlushControlsAccess()))();
        if (sentPeer == 0 || peers[sentPeer].m_closing || probe.m_snapshotEncodes != 1)
        {
            return false;
        }
        if (sent.m_messageType == NI_GATEWAY_DISCOVER)
        {
            sent.m_kind = NI_RESPONSE;
            sent.m_payload = reinterpret_cast<const uint8_t*>(directory.data());
            sent.m_payloadSize = static_cast<uint32_t>(directory.size());
            if (!(node.*netNodeTestMember(NetGatewayMeshResponseAccess()))(sentPeer, sent, now) ||
                peers[sentPeer].m_discoverRequest != 0 || peers[sentPeer].m_closing)
            {
                return false;
            }
        }
        else if (sent.m_requestId != round)
        {
            return false;
        }
        if (round % 6 == 0)
        {
            for (uint32_t index = 0; index < 3; ++index)
            {
                if (snapshots[index] != round / 6 || discoveries[index] != round / 6)
                {
                    std::fprintf(stderr, "Mesh control rotation round=%u peer=%u snapshots=%u discoveries=%u\n",
                        round, index + 1, snapshots[index], discoveries[index]);
                    return false;
                }
            }
        }
    }
    std::printf("MESH_CONTROL_ROTATION peers=3 slots=1 rounds=18 snapshots_per_peer=3 discoveries_per_peer=3 encodes=%u\n",
        probe.m_snapshotEncodes);
    return true;
}

/** 检查服务注册在首次超过单帧之前返回资源错误，释放容量后可重试
@return 之前的全部服务一直就绪，超限服务的就绪状态始终与回执一致
*/
bool NetGatewayNodeWireTest::serviceCapacity()
{
    if (!GatewayWireSnapshotRefresh() || !GatewayWireMeshControlRotation())
    {
        return false;
    }
    const NetInterfaceDirectoryPoint own = GatewayWirePoint(0);
    NetGatewayNode node(own.m_name, "", "");
    auto& peers = node.*netNodeTestMember(NetNodeTestPeers());
    const uint64_t local = UINT64_C(0x8000000000000000);
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_REQUEST;
    frame.m_requestId = 1;
    frame.m_messageType = NI_GATEWAY_SERVICE_READY;
    NetGatewayNodeService service;
    service.m_capacity = 10;
    service.m_weight = 1;
    for (uint64_t index = 1; index < NET_INTERFACE_DIRECTORY_BYTES; ++index)
    {
        const uint64_t peer = local + index;
        NetGatewayNodePeer& target = peers[peer];
        target.m_role = NI_LINK_SERVICE;
        if ((node.*netNodeTestMember(NetGatewayNodeRegisterAccess()))(own, peer, frame, service) != NI_OK ||
            target.m_controls.size() != 1)
        {
            return false;
        }
        ProtoMessage response;
        const NetGatewayNodeControl& record = *target.m_controls.front();
        if (!response.from(record.m_payload.data(), record.m_frame.m_payloadSize) || !response.hasResponseStatus())
        {
            return false;
        }
        target.m_controls.clear();
        if (response.getCode() == NI_OK && target.m_serviceReady)
        {
            target.m_active = service.m_capacity;
            continue;
        }
        if (response.getCode() != NI_LIMIT_EXCEEDED || target.m_serviceReady || index <= 2)
        {
            return false;
        }
        std::string bytes;
        uint64_t count = 0;
        ProtoMessage advertisement;
        if ((node.*netNodeTestMember(NetGatewayNodeSnapshotAccess()))(own, 0, nullptr, bytes) != NI_OK ||
            bytes.size() > NET_INTERFACE_DIRECTORY_BYTES || !advertisement.from(bytes) ||
            !NetInterfaceDirectory::number(advertisement, NI_GATEWAY_SERVICE_COUNT, count) || count != index - 1)
        {
            return false;
        }
        for (uint64_t previous = 1; previous < index; ++previous)
        {
            uint64_t instance = 0;
            if (!peers[local + previous].m_serviceReady ||
                !NetInterfaceDirectory::number(advertisement, NI_GATEWAY_INSTANCE, instance, static_cast<int32_t>(previous + 1)) ||
                instance != previous)
            {
                return false;
            }
        }
        // 未监听节点下一轮无法构造新的本机端点，上一条完整广告及版本应保留。
        auto& saved = node.*netNodeTestMember(NetNodeTestSnapshot());
        saved = bytes;
        node.*netNodeTestMember(NetNodeTestSnapshotRevision()) = 7;
        (node.*netNodeTestMember(NetNodeTestPollMesh()))();
        if (saved != bytes || node.*netNodeTestMember(NetNodeTestSnapshotRevision()) != 7)
        {
            return false;
        }
        peers.erase(local + 1);
        if ((node.*netNodeTestMember(NetGatewayNodeRegisterAccess()))(own, peer, frame, service) != NI_OK ||
            !target.m_serviceReady || target.m_controls.size() != 1)
        {
            return false;
        }
        const NetGatewayNodeControl& accepted = *target.m_controls.front();
        return response.from(accepted.m_payload.data(), accepted.m_frame.m_payloadSize) &&
            response.hasResponseStatus() && response.getCode() == NI_OK;
    }
    return false;
}

/** 为调度用例登记双向通道，OPEN 等待期间两端都能积压真实输入
@param [in,out] node 测试节点及其路由池、两端索引
@param [in] id 路由号，同时区分请求方和目标物理连接
@return 路由登记成功时为 true
*/
static bool GatewayWireAddQueuedRoute(NetGatewayNode& node, uint64_t id)
{
    auto& routes = node.*netNodeTestMember(NetNodeTestRoutes());
    auto& channels = node.*netNodeTestMember(NetNodeTestChannels());
    NetObjectReference<NetGatewayNodeRoute> route;
    if ((node.*netNodeTestMember(NetNodeTestRoutePool()))->create(route) != NI_OK)
    {
        return false;
    }
    route->m_client = id * 10 + 1;
    route->m_service = id * 10 + 2;
    route->m_clientChannel = 31;
    route->m_serviceChannel = 32;
    route->m_product = 21;
    route->m_clientOpening = route->m_serviceOpening = true;
    channels[std::make_pair(route->m_client, route->m_clientChannel)] = id;
    channels[std::make_pair(route->m_service, route->m_serviceChannel)] = id;
    routes[id] = route;
    return true;
}

/** 从一端实际输入单字节业务记录
@param [in,out] node 当前测试节点
@param [in] peer,channel,byte 发送物理连接、通道及本次正文
@return 正式路由入口消费了这条记录时为 true
*/
static bool GatewayWireEnqueueByte(NetGatewayNode& node, uint64_t peer, uint64_t channel, uint8_t byte)
{
    NetInterfaceTunnelRecord input = {};
    input.m_kind = NI_TUNNEL_BYTES;
    input.m_product = 21;
    input.m_channel = channel;
    input.m_data = &byte;
    input.m_size = 1;
    return (node.*netNodeTestMember(NetNodeTestOnLinkRecord()))(peer, input);
}

/** 两个方向各有三条积压，整轮预算充足时观察两个方向各自的首次批量和剩余 FIFO
@return 每方向首轮各交付两条，次轮各交付最后一条，全部缓存字节归还
*/
static bool GatewayWireDirectionBudget()
{
    NetGatewayNodeConfig config;
    config.m_policy.m_recordsPerDirection = 2;
    NetGatewayNode node("node.test", "", "", config, NetGatewayReceiveConfig());
    std::vector<uint8_t> forward, reverse;
    NetGatewayWireReceiver receiver(node, 0, 0, 100);
    if (!receiver.observe([&](uint64_t peer, const NetInterfaceTunnelRecord& record) -> int32_t
    {
        if (!record.m_data || record.m_size != 1 || record.m_product != 21 || record.m_kind != NI_TUNNEL_BYTES ||
            !((peer == 12 && record.m_channel == 32) || (peer == 11 && record.m_channel == 31)))
        {
            return NI_PROTOCOL_ERROR;
        }
        (peer == 12 ? forward : reverse).push_back(record.m_data[0]);
        return NI_OK;
    }) || !GatewayWireAddQueuedRoute(node, 1))
    {
        return false;
    }
    for (uint8_t index = 1; index <= 3; ++index)
    {
        if (!GatewayWireEnqueueByte(node, 11, 31, index) || !GatewayWireEnqueueByte(node, 12, 32, index + 10))
        {
            return false;
        }
    }
    const auto& held = node.*netNodeTestMember(NetNodeTestRecordBytes());
    if (held != 6)
    {
        return false;
    }
    auto& route = *(node.*netNodeTestMember(NetNodeTestRoutes())).begin()->second;
    route.m_clientOpening = route.m_serviceOpening = false;
    const auto flush = netNodeTestMember(NetNodeTestFlushRecords());
    (node.*flush)();
    if (held != 2 || forward != std::vector<uint8_t>({1, 2}) || reverse != std::vector<uint8_t>({11, 12}))
    {
        return false;
    }
    (node.*flush)();
    return held == 0 && forward == std::vector<uint8_t>({1, 2, 3}) && reverse == std::vector<uint8_t>({11, 12, 13});
}

/** 验证新队首从上一条实际提交成功时开始计时，运输返回时恰好到期必须回收。
@param [in] reverse 通过反向队列验证时为 true
@return 正确转发首条，第二条在独立期限前仍保留、到期时释放
*/
static bool GatewayWireHeadDeadline(bool reverse)
{
    NetGatewayNodeConfig config;
    config.m_policy.m_recordStallMs = 10;
    NetGatewayNode node("node.test", "", "", config, NetGatewayReceiveConfig());
    NetGatewayWireReceiver clock(node, 0, 0, 100);
    bool atDeadline = false;
    const uint64_t sender = reverse ? 12 : 11;
    const uint64_t channel = reverse ? 32 : 31;
    if (!clock.observe([&](uint64_t destination, const NetInterfaceTunnelRecord& record) -> int32_t
    {
        if (destination != (reverse ? 11 : 12) || record.m_kind != NI_TUNNEL_BYTES || record.m_size != 1)
        {
            return NI_PROTOCOL_ERROR;
        }
        if (record.m_data[0] == 1)
        {
            clock.advanceClock(130);
            return NI_OK;
        }
        if (record.m_data[0] != 2)
        {
            return NI_PROTOCOL_ERROR;
        }
        if (atDeadline) { clock.advanceClock(140); }
        return NI_LIMIT_EXCEEDED;
    }) || !GatewayWireAddQueuedRoute(node, 1) || !GatewayWireEnqueueByte(node, sender, channel, 1) ||
        !GatewayWireEnqueueByte(node, sender, channel, 2))
    {
        return false;
    }
    auto& routes = node.*netNodeTestMember(NetNodeTestRoutes());
    routes.begin()->second->m_serviceOpening = routes.begin()->second->m_clientOpening = false;
    const auto flush = netNodeTestMember(NetNodeTestFlushRecords());
    auto& held = node.*netNodeTestMember(NetNodeTestRecordBytes());
    (node.*flush)();
    clock.advanceClock(139);
    (node.*flush)();
    if (routes.size() != 1 || held != 1 || clock.attempts() != 3) { return false; }
    atDeadline = true;
    (node.*flush)();
    return routes.empty() && held == 0 && clock.attempts() == 4;
}

/** 单次只允许一次提交；检查受阻方向、同路由反向及后继路由的实际轮转和等待
@return 后继可交付、全部受阻可休眠，最早受阻方向到期时路由释放
*/
static bool GatewayWireRecordFairness()
{
    NetGatewayNodeConfig config;
    config.m_policy.m_recordsPerPoll = 1;
    config.m_policy.m_recordStallMs = 10000;
    NetGatewayNode node("node.test", "", "", config, NetGatewayReceiveConfig());
    auto& routes = node.*netNodeTestMember(NetNodeTestRoutes());
    if (!GatewayWireAddQueuedRoute(node, 1) || !GatewayWireAddQueuedRoute(node, 2))
    {
        return false;
    }
    std::vector<uint64_t> targets;
    std::vector<uint8_t> delivered;
    bool thirdWritable = false;
    NetGatewayWireReceiver receiver(node, 0, 0, 100);
    if (!receiver.observe([&](uint64_t destination, const NetInterfaceTunnelRecord& record) -> int32_t
    {
        targets.push_back(destination);
        if (destination != 22 && !(destination == 32 && thirdWritable))
        {
            return NI_LIMIT_EXCEEDED;
        }
        if (record.m_channel != 32 || record.m_product != 21 || record.m_kind != NI_TUNNEL_BYTES || record.m_size != 1)
        {
            return NI_PROTOCOL_ERROR;
        }
        delivered.push_back(record.m_data[0]);
        return NI_OK;
    })) { return false; }
    if (!GatewayWireEnqueueByte(node, 12, 32, 3))
    {
        return false;
    }
    receiver.advanceClock(200);
    if (!GatewayWireEnqueueByte(node, 11, 31, 7) || !GatewayWireEnqueueByte(node, 21, 31, 9))
    {
        return false;
    }
    for (auto& route : routes)
    {
        route.second->m_clientOpening = route.second->m_serviceOpening = false;
    }

    NetExecution execution;
    NetExecutionScope scope(execution);
    const auto step = [&]() -> uint32_t
    {
        execution.beginLocal();
        (node.*netNodeTestMember(NetNodeTestFlushRecords()))();
        return execution.remainingWaitMs(20000);
    };
    receiver.advanceClock(600);
    if (step() != 0 || targets.size() != 1 || targets.front() != 12)
    {
        return false;
    }
    // 新高编号路由在跨轮期间产生积压；旧方向必须在新一遍先获重试，遍历终点不能一直向后移动。
    if (!GatewayWireAddQueuedRoute(node, 3) || !GatewayWireEnqueueByte(node, 31, 31, 17))
    {
        return false;
    }
    routes[3]->m_serviceOpening = false;
    if (step() != 0 || targets != std::vector<uint64_t>({12, 11}) ||
        step() != 0 || targets != std::vector<uint64_t>({12, 11, 22}) || delivered.size() != 1 || delivered.front() != 9 ||
        node.*netNodeTestMember(NetNodeTestRecordBytes()) != 3) { return false; }
    if (step() != 0 || targets.back() != 11 || step() != 0 || targets.back() != 12)
    {
        return false;
    }
    const uint32_t wait = step();
    if (wait == 0 || wait > 9500 || targets != std::vector<uint64_t>({12, 11, 22, 11, 12, 32}))
    {
        return false;
    }
    receiver.advanceClock(10100);
    const size_t beforeExpiry = targets.size();
    // 正向从 200 起算，10100 时尚未到期，仍按本轮单条预算尝试一次。
    if (step() != 0 || targets.size() != beforeExpiry + 1 || targets.back() != 12 || routes.count(1) != 1)
    {
        return false;
    }
    // 反向从 100 起算，到期不得再调用运输；剩余预算用于未到期的后继路由。
    const uint32_t expiryWait = step();
    std::printf("RECORD_EXPIRY wait=%u routes=%u attempts=%u last=%llu\n",
        expiryWait, static_cast<unsigned>(routes.size()), static_cast<unsigned>(targets.size()),
        static_cast<unsigned long long>(targets.back()));
    if (routes.count(1) != 0 || targets.size() != beforeExpiry + 2 || targets.back() != 32 ||
        node.*netNodeTestMember(NetNodeTestRecordBytes()) != 1)
    {
        return false;
    }
    thirdWritable = true;
    if (step() != 0 || targets.back() != 32 || delivered != std::vector<uint8_t>({9, 17}))
    {
        return false;
    }
    const size_t attempts = targets.size();
    return routes.count(2) && routes.count(3) &&
        node.*netNodeTestMember(NetNodeTestRecordBytes()) == 0 && step() == 20000 && targets.size() == attempts;
}

/** 验证短成员期限、每轮拨号数及大于有符号范围的饱和退避
@return 每项启动前配置均可从节点的状态变化观察到
*/
bool NetGatewayNodeWireTest::budgets()
{
    if (!GatewayWireDirectionBudget() || !GatewayWireRecordFairness() ||
        !GatewayWireHeadDeadline(false) || !GatewayWireHeadDeadline(true))
    {
        return false;
    }
    NetGatewayNodeConfig config;
    config.m_policy.m_dialsPerPoll = 2;
    config.m_policy.m_retryInitialMs = UINT32_C(0x80000001);
    config.m_policy.m_retryMaxMs = UINT32_MAX;
    config.m_policy.m_memberLifetimeMs = 3;
    config.m_policy.m_cacheRetryMs = 7;
    NetGatewayNode node("node.test", "", "", config, NetGatewayReceiveConfig());
    for (uint32_t index = 1; index <= 3; ++index)
    {
        if (node.addSeed("127.0.0.1", 12000 + index) != NI_OK)
        {
            return false;
        }
    }
    const NetInterfaceDirectoryPoint point = GatewayWirePoint(1);
    const uint64_t beforeRemember = NetInterface::monotonicMilliseconds();
    if ((node.*netNodeTestMember(NetNodeTestRemember()))(point, true) != NI_OK)
    {
        return false;
    }
    auto& members = node.*netNodeTestMember(NetNodeTestMembers());
    const uint64_t seen = members.begin()->second->m_seen;
    if (seen < beforeRemember || seen > NetInterface::monotonicMilliseconds())
    {
        return false;
    }
    (node.*netNodeTestMember(NetNodeTestExpireMembers()))(seen + 2);
    if (members.empty())
    {
        return false;
    }
    (node.*netNodeTestMember(NetNodeTestExpireMembers()))(seen + 3);
    if (!members.empty())
    {
        return false;
    }
    const auto& candidates = node.*netNodeTestMember(NetNodeTestCandidates());
    // 无有效身份的节点无法外拨 TLS，应按配置的数量和期限进入退避。
    (node.*netNodeTestMember(NetNodeTestPollMesh()))();
    uint32_t delayed = 0;
    for (const auto& candidate : candidates)
    {
        if (candidate.second->m_retryAt)
        {
            if (candidate.second->m_delay != UINT32_MAX || candidate.second->m_retryAt <= seen ||
                candidate.second->m_retryAt - seen < config.m_policy.m_retryInitialMs / 2)
            {
                return false;
            }
            ++delayed;
        }
    }
    if (delayed != 2)
    {
        return false;
    }
    (node.*netNodeTestMember(NetNodeTestPollMesh()))();
    for (const auto& candidate : candidates)
    {
        if (candidate.second->m_retryAt == 0)
        {
            return false;
        }
    }
    // 收到缓存错误的时刻和随后目录生成失败的时刻都登记重试，但不会在连续 poll 中重复提交。
    const auto update = netNodeTestMember(NetGatewayNodeCacheUpdateAccess());
    const auto attempted = netNodeTestMember(NetGatewayNodeCacheTimeAccess());
    (node.*update)(0, NI_INVALID_STATE);
    (node.*update)(1, NI_OK);
    if (node.*attempted != 0) { return false; }
    (node.*update)(100, NI_INVALID_STATE);
    (node.*update)(106, NI_OK);
    if (node.*attempted != 100)
    {
        return false;
    }
    (node.*update)(107, NI_OK);
    if (node.*attempted != 107)
    {
        return false;
    }
    config.m_policy.m_retryInitialMs = config.m_policy.m_retryMaxMs = 1;
    NetGatewayNode quick("node.test", "", "", config, NetGatewayReceiveConfig());
    if (quick.addSeed("127.0.0.1", 12001) != NI_OK)
    {
        return false;
    }
    (quick.*netNodeTestMember(NetNodeTestPollMesh()))();
    const auto& first = (quick.*netNodeTestMember(NetNodeTestCandidates())).begin()->second;
    return first->m_delay == 1 && first->m_retryAt == (quick.*netNodeTestMember(NetNodeTestSnapshotAt())) + 1;
}

/** 按时收到发现回执后，本地解析或池增长不重新判为迟到
@param [in] after 本地准备完成时刻，分别早于、等于、晚于原接收截止
@param [in] growth true 在真实池增长回调推进时间，false 在真实解析返回后推进
@param [in] multiple true 导入多节点并核对既有已验证节点和种子不被覆盖
@return 关联按实际到达时刻完成，目录与既有状态均正确
*/
static bool GatewayWireDiscoveryPreparation(uint64_t after, bool growth, bool multiple = false)
{
    NetGatewayNodeConfig config;
    config.m_policy.m_discoveryTimeoutMs = 10;
    config.m_members.initialCapacity = 0;
    NetGatewayWireReceiver* clockPointer = nullptr;
    uint32_t growths = 0;
    if (multiple)
    {
        config.m_members.growPolicy = [](const LockFreeHashMapGrowContext&) -> size_t { return 1; };
    }
    // 只记录真实增长回调的时间，不注入任何解析或成功状态
    config.m_members.m_onGrowth = [&clockPointer, &growths, after, growth, multiple](size_t, uint64_t)
    {
        if (clockPointer && growth && ++growths == (multiple ? 2U : 1U))
        {
            clockPointer->advanceClock(after);
        }
    };
    NetGatewayNode node(GatewayWirePoint(0).m_name, "", "", config, NetGatewayReceiveConfig());
    NetGatewayWireReceiver clock(node, 0, 0, 99);
    if (!clock.observe([](uint64_t, const NetInterfaceTunnelRecord&) { return NI_OK; }))
    {
        return false;
    }
    const auto original = GatewayWirePoint(7);
    const auto seed = GatewayWirePoint(1);
    if (multiple && ((node.*netNodeTestMember(NetNodeTestRemember()))(original, true) != NI_OK ||
        node.addSeed(seed.m_address, seed.m_port) != NI_OK))
    {
        return false;
    }
    clockPointer = &clock;
    NetGatewayDiscoveryProbe probe(node);
    if (!growth)
    {
        // 正式解析完成后模拟其实际准备耗时，结果仍由原解析器决定
        probe.m_afterRead = [&clock, after]() { clock.advanceClock(after); };
    }
    auto& peer = (node.*netNodeTestMember(NetNodeTestPeers()))[3];
    peer.m_role = NI_LINK_NODE;
    peer.m_outRequest = peer.m_discoverRequest = 1;
    peer.m_discoverySent = true;
    peer.m_discoverAt = 90;
    std::string bytes;
    std::vector<NetInterfaceDirectoryPoint> extra;
    if (multiple)
    {
        extra.push_back(GatewayWirePoint(2));
        extra.push_back(original);
    }
    if (!GatewayWireDirectory(GatewayWirePoint(1), bytes, multiple ? &extra : nullptr))
    {
        return false;
    }
    NetInterfaceFrame response = {};
    response.m_kind = NI_RESPONSE;
    response.m_messageType = NI_GATEWAY_DISCOVER;
    response.m_requestId = 1;
    response.m_payload = reinterpret_cast<const uint8_t*>(bytes.data());
    response.m_payloadSize = static_cast<uint32_t>(bytes.size());
    const bool accepted = (node.*netNodeTestMember(NetGatewayReceiveControlAccess()))(3, response);
    const auto& members = node.*netNodeTestMember(NetNodeTestMembers());
    const auto& candidates = node.*netNodeTestMember(NetNodeTestCandidates());
    // 合同限制等待关联回应；输入在99到达，后续本地解析或增长不改变已收到的事实。
    const bool valid = accepted && !peer.m_closing && peer.m_discoverRequest == 0 &&
        members.size() == (multiple ? 3U : 1U) && candidates.size() == (multiple ? 3U : 1U) &&
        (!multiple || (members.count(original.m_name) == 1 &&
        members.find(original.m_name)->second->m_point.m_boot == original.m_boot &&
        candidates.count(std::make_pair(seed.m_address, seed.m_port)) == 1 &&
        candidates.find(std::make_pair(seed.m_address, seed.m_port))->second->m_seed));
    std::printf("DISCOVERY_PREPARATION after=%llu growth=%u multiple=%u valid=%u\n",
        static_cast<unsigned long long>(after), growth ? 1U : 0U, multiple ? 1U : 0U, valid ? 1U : 0U);
    return valid;
}

/** 检查发现请求的提交重试、回执关联、下一编号及已提交请求的独立等待期限
@return 持续背压不重复排队，收到匹配回执后可继续发现，缺失回执或提前回执关闭连接
*/
bool NetGatewayNodeWireTest::discoveryClock()
{
    bool preparation = true;
    for (uint64_t after = 99; after <= 101; ++after)
    {
        preparation = GatewayWireDiscoveryPreparation(after, false) && preparation;
        preparation = GatewayWireDiscoveryPreparation(after, true) && preparation;
        preparation = GatewayWireDiscoveryPreparation(after, true, true) && preparation;
    }
    if (!preparation)
    {
        return false;
    }
    // 提供两份有效目录，只令测试 SDK 边界返回本地内存不足。
    {
        const NetInterfaceDirectoryPoint own = GatewayWirePoint(0), remote = GatewayWirePoint(1);
        NetGatewayNode node(own.m_name, "", "");
        NetGatewayDiscoveryProbe probe(node);
        probe.m_failRead = true;
        auto& peers = node.*netNodeTestMember(NetNodeTestPeers());
        peers[5].m_role = NI_LINK_NODE;
        peers[5].m_discoverySent = true;
        peers[5].m_discoverAt = 100;
        peers[5].m_discoverRequest = 1;
        std::string bytes;
        if (!GatewayWireDirectory(remote, bytes))
        {
            return false;
        }
        NetInterfaceFrame frame = {};
        frame.m_kind = NI_RESPONSE;
        frame.m_messageType = NI_GATEWAY_DISCOVER;
        frame.m_requestId = 1;
        frame.m_payload = reinterpret_cast<const uint8_t*>(bytes.data());
        frame.m_payloadSize = static_cast<uint32_t>(bytes.size());
        if (!(node.*netNodeTestMember(NetGatewayMeshResponseAccess()))(5, frame, 101))
        {
            return false;
        }
        const int32_t discoverReason = probe.m_closeReason;
        probe.m_closeReason = NI_OK;
        if (!GatewayWireAdvertise(node, 6, remote, 1, true))
        {
            return false;
        }
        std::printf("DIRECTORY_MEMORY discover=%d snapshot=%d expected=%d\n", discoverReason, probe.m_closeReason, NI_NO_MEMORY);
        if (discoverReason != NI_NO_MEMORY || probe.m_closeReason != NI_NO_MEMORY ||
            !peers[5].m_closing || !peers[6].m_closing || !(node.*netNodeTestMember(NetNodeTestMembers())).empty()) { return false; }
    }
    NetGatewayNodeConfig config;
    config.m_policy.m_controlFramesPerPeer = 1;
    config.m_policy.m_controlStallMs = 9;
    config.m_policy.m_discoveryIntervalMs = 1;
    config.m_policy.m_discoveryTimeoutMs = 3;
    const NetInterfaceDirectoryPoint own = GatewayWirePoint(0);
    NetGatewayNode node(own.m_name, "", "", config, NetGatewayReceiveConfig());
    NetGatewayDiscoveryProbe probe(node);
    NetGatewayWireReceiver clock(node, 0, 0, 100);
    if (!clock.observe([](uint64_t, const NetInterfaceTunnelRecord&) -> int32_t { return NI_INVALID_STATE; }))
    {
        return false;
    }
    const auto poll = netNodeTestMember(NetNodeTestPollMesh());
    const auto flush = netNodeTestMember(NetGatewayFlushControlsAccess());
    const auto receive = netNodeTestMember(NetGatewayReceiveControlAccess());
    auto& peers = node.*netNodeTestMember(NetNodeTestPeers());
    NetGatewayNodePeer& neighbor = peers[3];
    neighbor.m_role = NI_LINK_NODE;
    // 一个属于对向编号域的回应在队首，与即将发出的发现请求同号。
    NetInterfaceFrame preceding = {};
    preceding.m_kind = NI_RESPONSE;
    preceding.m_messageType = NI_GATEWAY_DISCOVER;
    preceding.m_requestId = 1;
    if ((node.*netNodeTestMember(NetNodeTestQueueControl()))(3, preceding, "") != NI_OK)
    {
        return false;
    }
    (node.*poll)();
    (node.*flush)();
    if (neighbor.m_controls.size() != 1 || !probe.m_attempts.empty() || neighbor.m_discoverAt != 0)
    {
        return false;
    }
    (node.*flush)();
    clock.advanceClock(106);
    (node.*poll)();
    (node.*flush)();
    if (neighbor.m_closing || neighbor.m_controls.size() != 1 || neighbor.m_outRequest != 1 ||
        probe.m_attempts != std::vector<uint64_t>({1, 1}))
    {
        return false;
    }
    probe.m_blocked = false;
    (node.*flush)();
    std::string bytes;
    if (!neighbor.m_controls.empty() || neighbor.m_discoverAt != 106 ||
        !GatewayWireDirectory(own, bytes))
    {
        return false;
    }
    NetInterfaceFrame response = {};
    response.m_kind = NI_RESPONSE;
    response.m_messageType = NI_GATEWAY_DISCOVER;
    response.m_requestId = 1;
    response.m_payload = reinterpret_cast<const uint8_t*>(bytes.data());
    response.m_payloadSize = static_cast<uint32_t>(bytes.size());
    clock.advanceClock(108);
    if (!(node.*receive)(3, response) || neighbor.m_closing || neighbor.m_discoverRequest != 0)
    {
        return false;
    }
    clock.advanceClock(109);
    (node.*poll)();
    // 第二个请求已排队。第一个请求的重复回执不可消费第二个请求或改变其时钟。
    if (neighbor.m_controls.size() != 1 || neighbor.m_discoverRequest != 2 ||
        !(node.*receive)(3, response) || neighbor.m_closing || neighbor.m_discoverRequest != 2)
    {
        return false;
    }
    (node.*flush)();
    clock.advanceClock(111);
    (node.*poll)();
    if (neighbor.m_closing)
    {
        return false;
    }
    clock.advanceClock(112);
    (node.*poll)();
    if (!neighbor.m_closing || probe.m_attempts != std::vector<uint64_t>({1, 1, 1, 2}))
    {
        return false;
    }
    // 独立物理代次排队后，对方尚不能得知其新请求。提前匹配的回应不得导入目录。
    NetGatewayNodePeer& early = peers[4];
    early.m_role = NI_LINK_NODE;
    (node.*poll)();
    if (early.m_discoverRequest != 1 || !(node.*receive)(4, response) || !early.m_closing)
    {
        return false;
    }
    // 分派早于超时扫描。到期前的回包导入其成员，到期和超期的回包都不能改变目录。
    for (uint64_t now = 202; now <= 204; ++now)
    {
        NetGatewayNodePeer& link = peers[now];
        link.m_role = NI_LINK_NODE;
        link.m_outRequest = link.m_discoverRequest = 1;
        link.m_discoverySent = true;
        link.m_discoverAt = 200;
        clock.advanceClock(now);
        const NetInterfaceDirectoryPoint member = GatewayWirePoint(static_cast<uint32_t>(now));
        if (!GatewayWireDirectory(member, bytes))
        {
            return false;
        }
        response.m_payload = reinterpret_cast<const uint8_t*>(bytes.data());
        response.m_payloadSize = static_cast<uint32_t>(bytes.size());
        const bool timely = now == 202;
        if (!(node.*receive)(now, response) || link.m_closing == timely ||
            (link.m_discoverRequest == 0) != timely ||
            (node.*netNodeTestMember(NetNodeTestMembers())).count(member.m_name) != (timely ? 1U : 0U))
        {
            return false;
        }
    }
    // 独立连接的控制队首始终背压。8 毫秒后仍可等待，第 9 毫秒报告物理连接超时。
    NetGatewayNodePeer& stalled = peers[8];
    stalled.m_role = NI_LINK_NODE;
    uint32_t attempts = 0;
    probe.m_submit = [&](uint64_t peer, const NetInterfaceFrame& frame) -> int32_t
    {
        if (peer != 8)
        {
            return NI_OK;
        }
        if (frame.m_kind != NI_RESPONSE || frame.m_messageType != NI_GATEWAY_DISCOVER || frame.m_requestId != 17)
        {
            return NI_PROTOCOL_ERROR;
        }
        ++attempts;
        return NI_LIMIT_EXCEEDED;
    };
    response.m_requestId = 17;
    if ((node.*netNodeTestMember(NetNodeTestQueueControl()))(8, response, bytes) != NI_OK)
    {
        return false;
    }
    probe.m_closeReason = NI_OK;
    clock.advanceClock(300);
    (node.*flush)();
    clock.advanceClock(308);
    (node.*flush)();
    if (attempts != 2 || stalled.m_closing || stalled.m_controls.size() != 1 || probe.m_closeReason != NI_OK)
    {
        return false;
    }
    clock.advanceClock(309);
    (node.*flush)();
    return attempts == 2 && stalled.m_closing && probe.m_closeReason == NI_TIMEOUT;
}

/** 本机监听已结束时不再提交发现、服务广告或路由工作，所有者仍能正常收尾
@return 公开 poll 立即报告终止，停止分支继续遵循缓存状态
*/
bool NetGatewayNodeWireTest::listenerStop()
{
    NetGatewayNode node("node.test", "", "");
    bool& receiving = node.*netNodeTestMember(NetGatewayNodeReceivingAccess());
    receiving = true;
    const int32_t tooLong = node.configureCache(std::string(4060, 'x'));
    const bool active = node.poll();
    receiving = false;
    node.shutdown();
    return tooLong == NI_INVALID_ARGUMENT && !active && !node.poll() && node.*netNodeTestMember(NetNodeTestSnapshotAt()) == 0;
}

/** 同一远端节点的两条认证链路共享服务预留，快照修订和节点启动代次各自独立
@return 远端容量只计算一次，较旧的快照不会重新引入已撤销的服务
*/
bool NetGatewayNodeWireTest::reservations()
{
    NetGatewayNode node("node.test", "", "");
    auto& peers = node.*netNodeTestMember(NetNodeTestPeers());
    NetGatewayNodePeer& first = peers[2];
    first.m_role = NI_LINK_NODE;
    first.m_name = "node." + std::string(32, 'a');
    first.m_node.m_boot = 79;
    first.m_snapshotRevision = 10;
    first.m_snapshotReceived = 100;
    NetGatewayNodeService service;
    service.m_product = 42;
    service.m_instance = 7;
    service.m_capacity = 1;
    service.m_weight = 3;
    first.m_remoteServices.push_back(service);
    NetGatewayNodePeer& second = peers[3];
    second = first;
    NetGatewayNodePeer& other = peers[5];
    other = first;
    other.m_name = "node." + std::string(32, 'b');
    other.m_remoteServices.front().m_weight = 1;
    const auto select = netNodeTestMember(NetNodeTestSelect());
    NetGatewayNodeSelection chosen = {};
    if (!(node.*select)(1, 42, 0, 100, chosen) || chosen.m_peer != 2)
    {
        return false;
    }
    NetObjectReference<NetGatewayNodeRoute> route;
    if ((node.*netNodeTestMember(NetNodeTestRoutePool()))->create(route) != NI_OK)
    {
        return false;
    }
    route->m_service = chosen.m_peer;
    route->m_instance = chosen.m_instance;
    route->m_boot = chosen.m_boot;
    route->m_pending = true;
    (node.*netNodeTestMember(NetNodeTestRoutes()))[1] = route;
    if (!(node.*select)(1, 42, 0, 100, chosen) || chosen.m_peer != 5)
    {
        return false;
    }
    // 较新的快照来自另一条链路，OPEN 已回执但其确认修订还未出现。
    second.m_snapshotRevision = 11;
    route->m_pending = false;
    route->m_loadRevision = 12;
    if (!(node.*select)(1, 42, 0, 100, chosen) || chosen.m_peer != 5)
    {
        return false;
    }
    second.m_snapshotRevision = 12;
    second.m_remoteServices.front().m_capacity = 2;
    second.m_remoteServices.front().m_active = 1;
    if (!(node.*select)(1, 42, 0, 100, chosen) || chosen.m_peer != 3)
    {
        return false;
    }
    second.m_remoteServices.clear();
    ++second.m_snapshotRevision;
    if (!(node.*select)(1, 42, 0, 100, chosen) || chosen.m_peer != 5)
    {
        return false;
    }
    // 新启动代次重用了相同实例号，先前代次的预留只占旧实例。
    route->m_pending = true;
    ++second.m_node.m_boot;
    second.m_snapshotRevision = 1;
    second.m_remoteServices.push_back(service);
    return (node.*select)(1, 42, 0, 100, chosen) && chosen.m_peer == 3 && chosen.m_boot == 80;
}

/** 比较本机及远端实例的加权负载，包含跨乘超过 64 位、分数极接近及完全相等的输入
@return 每次选择精确较小的占比，相等时保留先遍历的实例
*/
bool NetGatewayNodeWireTest::loadPrecision()
{
    NetGatewayNode node("node.test", "", "");
    auto& peers = node.*netNodeTestMember(NetNodeTestPeers());
    const uint64_t localId = UINT64_C(0x8000000000000001);
    NetGatewayNodePeer& local = peers[localId];
    local.m_role = NI_LINK_SERVICE;
    local.m_serviceReady = true;
    local.m_product = 42;
    local.m_capacity = 4000000;
    local.m_weight = 1000;
    NetGatewayNodePeer& remote = peers[2];
    remote.m_role = NI_LINK_NODE;
    remote.m_name = "node." + std::string(32, 'b');
    remote.m_node.m_boot = 79;
    remote.m_snapshotRevision = 1;
    remote.m_snapshotReceived = 100;
    remote.m_remoteServices.resize(1);
    NetGatewayNodeService& service = remote.m_remoteServices.front();
    service.m_product = 42;
    service.m_instance = 7;
    service.m_capacity = 2000000;
    service.m_weight = 1000;
    const auto select = netNodeTestMember(NetNodeTestSelect());
    NetGatewayNodeSelection chosen = {};
    if (!(node.*select)(1, 42, 0, 100, chosen) || chosen.m_peer != localId)
    {
        return false;
    }
    // 同权重下 (M-2)/(M-1) < (M-1)/M，两边整数交叉乘积只差 1。
    service.m_capacity = UINT32_MAX;
    service.m_active = UINT32_MAX - 2;
    local.m_capacity = UINT32_MAX - 1;
    local.m_active = UINT32_MAX - 3;
    if (!(node.*select)(1, 42, 0, 100, chosen) || chosen.m_peer != localId)
    {
        return false;
    }
    local.m_capacity = service.m_capacity;
    local.m_active = service.m_active;
    return (node.*select)(1, 42, 0, 100, chosen) && chosen.m_peer == 2;
}

/** 断开空连接及不同路由数的连接，检查回执顺序和跨回调排空
@return 只遍历关联路由、回执有序且待发送正文完成交付时返回 true
*/
static bool GatewayWireDisconnectRoutes()
{
    NetGatewayNode node("node.test", "", "");
    NetGatewayDiscoveryProbe probe(node);
    auto& peers = node.*netNodeTestMember(NetNodeTestPeers());
    auto& routes = node.*netNodeTestMember(NetNodeTestRoutes());
    auto& channels = node.*netNodeTestMember(NetNodeTestChannels());
    auto& pending = node.*netNodeTestMember(NetNodeTestPendingOpens());
    auto& held = node.*netNodeTestMember(NetNodeTestRecordBytes());
    const auto closeLink = netNodeTestMember(NetNodeTestOnLinkClosed());
    const uint64_t service = UINT64_C(0x8000000000000003);
    const uint64_t dialChannel = UINT64_C(0x4000000000000000);
    const uint64_t serviceChannel = UINT64_C(0x8000000000000000);
    const uint8_t byte = 17;
    uint64_t delivered = 0;
    NetGatewayWireReceiver receiver(node, service, serviceChannel | 69, 100);
    if (!receiver.observe([&](uint64_t peer, const NetInterfaceTunnelRecord& input) -> int32_t
    {
        const uint64_t next = 69 + delivered;
        if (peer != service || input.m_channel != (serviceChannel | next) || input.m_kind != NI_TUNNEL_BYTES ||
            input.m_size != 1 || !input.m_data || input.m_data[0] != byte) { return NI_PROTOCOL_ERROR; }
        ++delivered;
        return NI_OK;
    })) { return false; }
    const auto addRoute = [&](uint64_t id, uint64_t client, uint64_t target, bool waiting) -> bool
    {
        NetObjectReference<NetGatewayNodeRoute> route;
        if ((node.*netNodeTestMember(NetNodeTestRoutePool()))->create(route) != NI_OK)
        {
            return false;
        }
        route->m_client = client;
        route->m_service = target;
        route->m_clientChannel = id;
        route->m_serviceChannel = (waiting ? dialChannel : serviceChannel) | id;
        route->m_pending = waiting;
        if (waiting)
        {
            route->m_remoteRequest = id;
            route->m_original.m_kind = NI_REQUEST;
            route->m_original.m_messageType = NI_GATEWAY_OPEN;
            route->m_original.m_requestId = id;
            pending[std::make_pair(target, id)] = id;
        }
        routes[id] = route;
        channels[std::make_pair(client, route->m_clientChannel)] = id;
        channels[std::make_pair(target, route->m_serviceChannel)] = id;
        ++peers[target].m_active;
        return true;
    };
    peers[1].m_role = NI_LINK_CLIENT;
    for (uint64_t id = 1; id <= 64; ++id)
    {
        if (!addRoute(id, 1, serviceChannel | 2, false))
        {
            return false;
        }
    }
    peers[8].m_role = NI_LINK_CLIENT;
    (node.*closeLink)(8, NI_CANCELLED);
    const uint32_t emptyVisits = probe.m_disconnectVisits;
    if (peers.count(8) || routes.size() != 64 || channels.size() != 128)
    {
        return false;
    }
    peers[service].m_role = NI_LINK_SERVICE;
    peers[9].m_role = NI_LINK_NODE;
    if (!addRoute(65, service, 9, true))
    {
        return false;
    }
    probe.m_disconnectVisits = 0;
    (node.*closeLink)(9, NI_CANCELLED);
    const uint32_t singleVisits = probe.m_disconnectVisits;
    auto& notices = peers[service].m_controls;
    const auto failedOpen = [&](size_t index, uint64_t id) -> bool
    {
        const NetGatewayNodeControl& reply = *notices[index];
        ProtoMessage body;
        return reply.m_frame.m_kind == NI_RESPONSE && reply.m_frame.m_messageType == NI_GATEWAY_OPEN &&
            reply.m_frame.m_requestId == id && body.from(reply.m_payload.data(), reply.m_frame.m_payloadSize) &&
            body.hasResponseStatus() && body.getCode() == NI_CANCELLED;
    };
    if (routes.size() != 64 || !pending.empty() || channels.size() != 128 || peers.count(9) ||
        notices.size() != 1 || !failedOpen(0, 65)) { return false; }
    notices.clear();
    // 同一对物理连接交替作为两端。按断开端的通道号排序会把 CLOSE 放到两个 OPEN 回执之前。
    peers[10].m_role = NI_LINK_NODE;
    if (!addRoute(66, service, 10, true) || !addRoute(67, 10, service, false) ||
        !addRoute(68, service, 10, true) || !addRoute(69, 10, service, false)) { return false; }
    const auto queueByte = [&](uint64_t id) -> bool
    {
        NetObjectReference<NetGatewayNodeRecord> record;
        if ((node.*netNodeTestMember(NetNodeTestRecordPool()))->copy(&byte, 1, record) != NI_OK ||
            routes[id]->m_clientWindow.sent(1) != NI_OK) { return false; }
        routes[id]->m_forwardQueue.push_back(std::move(record));
        ++held;
        return true;
    };
    if (!queueByte(69))
    {
        return false;
    }
    probe.m_disconnectVisits = 0;
    (node.*closeLink)(10, NI_CANCELLED);
    const uint32_t multiVisits = probe.m_disconnectVisits;
    const auto closedChannel = [](const NetGatewayNodeControl& notice, uint64_t channel) -> bool
    {
        ProtoMessage body;
        uint64_t received = 0;
        return notice.m_frame.m_kind == NI_EVENT && notice.m_frame.m_messageType == NI_GATEWAY_CHANNEL_CLOSE &&
            body.from(notice.m_payload.data(), notice.m_frame.m_payloadSize) &&
            NetInterfaceDirectory::number(body, NI_GATEWAY_CHANNEL, received) && received == channel;
    };
    if (peers.count(10) || routes.size() != 65 || !routes.count(69) || routes[69]->m_closeSender != 10 ||
        channels.size() != 130 || !pending.empty() || notices.size() != 3 || !failedOpen(0, 66) ||
        !closedChannel(*notices[1], serviceChannel | 67) || !failedOpen(2, 68)) { return false; }
    peers[11].m_role = NI_LINK_NODE;
    if (!addRoute(70, 11, service, false) || !queueByte(70))
    {
        return false;
    }
    probe.m_disconnectVisits = 0;
    (node.*closeLink)(11, NI_CANCELLED);
    const uint32_t drainVisits = probe.m_disconnectVisits;
    if (peers.count(11) || routes.size() != 66 || !routes.count(70) || routes[70]->m_closeSender != 11 ||
        channels.size() != 132 || notices.size() != 3) { return false; }
    (node.*netNodeTestMember(NetNodeTestFlushRecords()))();
    if (delivered != 2 || held != 0 || !routes.count(69) || !routes.count(70) ||
        routes[69]->m_clientWindow.grant(1) != NI_OK || routes[70]->m_clientWindow.grant(1) != NI_OK) { return false; }
    (node.*netNodeTestMember(NetGatewayNodeDrainTestAccess()))();
    if (notices.size() != 5 || !closedChannel(*notices[3], serviceChannel | 69) ||
        !closedChannel(*notices[4], serviceChannel | 70) || peers[service].m_active) { return false; }
    // 本机服务端的承接通道带最高位。它先承接、后发起，另一端应先收到较早路由的终态。
    peers[12].m_role = NI_LINK_NODE;
    if (!addRoute(71, 12, service, false) || !addRoute(72, service, 12, true))
    {
        return false;
    }
    probe.m_disconnectVisits = 0;
    (node.*closeLink)(service, NI_CANCELLED);
    const auto& remoteNotices = peers[12].m_controls;
    const uint32_t localVisits = probe.m_disconnectVisits;
    std::printf("DISCONNECT_ROUTE_VISITS empty=%u pending=%u mixed=%u drain=%u local=%u background=64\n",
        emptyVisits, singleVisits, multiVisits, drainVisits, localVisits);
    return emptyVisits == 0 && singleVisits == 1 && multiVisits == 4 && drainVisits == 1 && localVisits == 2 &&
        routes.size() == 64 && channels.size() == 128 && pending.empty() && !peers.count(service) &&
        remoteNotices.size() == 2 && closedChannel(*remoteNotices[0], 71) && closedChannel(*remoteNotices[1], dialChannel | 72);
}

NetGatewayPeerScopeObserver::NetGatewayPeerScopeObserver() :
m_accept(false),
m_valid(true)
{

}

void NetGatewayPeerScopeObserver::onLinkReady(uint64_t peer, const NetInterfaceLinkPeer& identity)
{
    m_valid = m_valid && m_deliveries.empty() && identity.m_role == NI_LINK_CLIENT;
    m_deliveries.push_back(peer);
}

bool NetGatewayPeerScopeObserver::onLinkControl(uint64_t peer, const NetInterfaceFrame& frame)
{
    m_valid = m_valid && m_deliveries.size() == 1 && frame.m_requestId == 17;
    m_deliveries.push_back(peer);
    return m_accept;
}

bool NetGatewayPeerScopeObserver::onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& record)
{
    m_valid = m_valid && m_deliveries.size() == 2 && record.m_channel == 23;
    m_deliveries.push_back(peer);
    return m_accept;
}

void NetGatewayPeerScopeObserver::onLinkClosed(uint64_t peer, int32_t reason)
{
    m_valid = m_valid && m_deliveries.size() == 3 && reason == NI_TIMEOUT;
    m_deliveries.push_back(peer);
}

bool NetGatewayPeerScopeObserver::check(NetLinkTransportListener& listener, uint64_t raw, uint64_t expected, bool accept)
{
    m_deliveries.clear();
    m_accept = accept;
    m_valid = true;
    NetInterfaceLinkPeer identity = {};
    NetInterfaceFrame frame = {};
    NetInterfaceTunnelRecord record = {};
    identity.m_role = NI_LINK_CLIENT;
    frame.m_requestId = 17;
    record.m_channel = 23;
    listener.onLinkReady(raw, identity);
    const bool control = listener.onLinkControl(raw, frame);
    const bool data = listener.onLinkRecord(raw, record);
    listener.onLinkClosed(raw, NI_TIMEOUT);
    return m_valid && control == (expected == 0 || accept) && data == (expected == 0 || accept) &&
        m_deliveries == std::vector<uint64_t>(expected ? 4 : 0, expected);
}

/** 在不启动运输的情况下经过两个正式适配器，检查原始号、线路上界及保留域
@return 合法编号的四种回调原样转交，越界编号的通知不进入节点
*/
static bool GatewayWireListenerPeerDomains()
{
    NetSenderLocalInbox inbox;
    NetSenderLink local(inbox);
    NetLinkTransport tcp;
    NetGatewayPeerScopeObserver observed;
    NetGatewayNodeListener localListener(observed, local), publicListener(observed, tcp);
    const uint64_t outboundBit = UINT64_C(0x4000000000000000);
    const uint64_t localBit = UINT64_C(0x8000000000000000);
    const uint64_t identifiers[] = {0, 1, 2, outboundBit - 1, outboundBit, outboundBit + 1,
        localBit - 1, localBit, localBit + 1, UINT64_MAX};
    for (uint64_t raw : identifiers)
    {
        const bool valid = raw > 0 && raw < outboundBit;
        for (bool accept : {false, true})
        {
            if (!observed.check(publicListener, raw, valid ? raw : 0, accept) ||
                !observed.check(localListener, raw, valid ? localBit | raw : 0, accept))
            {
                return false;
            }
        }
    }
    return true;
}

bool NetGatewayNodeWireTest::normalClose()
{
    const uint8_t normal[4] = {};
    return GatewayWireListenerPeerDomains() && GatewayWireOpenClose(normal, normal) && GatewayWireDisconnectRoutes();
}

/** 在服务断开时向剩余请求方发送失败回执或关闭通知，检查本地失败的终态
@param [in] pending 为 true 时通道仍在等待 OPEN 回执，否则已经开通
@param [in] fault 正常模式填满真实控制池，其余模式注入对应位置的本地故障
@param [in] expected 调用者独立指定的物理连接关闭原因
@return 路由及索引已回收、请求方收到对应错误、其他连接的控制帧仍在时返回 true
*/
static bool GatewayWireNotificationFailure(bool pending, NetGatewayControlFault fault, int32_t expected)
{
    NetGatewayNodeConfig config;
    config.m_controls.initialCapacity = 1;
    config.m_controls.maximumCapacity = 1;
    NetGatewayNode node("node." + std::string(32, 'a'), "", "", config, NetGatewayReceiveConfig());
    auto& peers = node.*netNodeTestMember(NetNodeTestPeers());
    auto& routes = node.*netNodeTestMember(NetNodeTestRoutes());
    auto& channels = node.*netNodeTestMember(NetNodeTestChannels());
    auto& opens = node.*netNodeTestMember(NetNodeTestPendingOpens());
    NetObjectReference<NetGatewayNodeRoute> route;
    if ((node.*netNodeTestMember(NetNodeTestRoutePool()))->create(route) != NI_OK)
    {
        return false;
    }
    peers[1].m_role = NI_LINK_CLIENT;
    peers[2].m_role = NI_LINK_NODE;
    peers[2].m_active = 1;
    route->m_client = 1;
    route->m_service = 2;
    route->m_clientChannel = 3;
    route->m_serviceChannel = 4;
    route->m_pending = pending;
    route->m_remoteRequest = 5;
    route->m_original.m_kind = NI_REQUEST;
    route->m_original.m_messageType = NI_GATEWAY_OPEN;
    route->m_original.m_requestId = 6;
    routes[7] = route;
    channels[std::make_pair(1, 3)] = channels[std::make_pair(2, 4)] = 7;
    if (pending)
    {
        opens[std::make_pair(2, 5)] = 7;
    }
    const bool fillPool = fault == NetGatewayControlNormal;
    if (fillPool)
    {
        peers[3].m_role = NI_LINK_CLIENT;
        NetInterfaceFrame occupied = {};
        occupied.m_kind = NI_EVENT;
        if ((node.*netNodeTestMember(NetNodeTestQueueControl()))(3, occupied, "") != NI_OK)
        {
            return false;
        }
    }
    NetGatewayDiscoveryProbe probe(node);
    probe.m_controlFault = fault;
    (node.*netNodeTestMember(NetNodeTestOnLinkClosed()))(2, NI_CANCELLED);
    std::printf("CONTROL_FAILURE pending=%d fault=%d close=%d expected=%d\n", pending ? 1 : 0,
        static_cast<int32_t>(fault), probe.m_closeReason, expected);
    return probe.m_controlFault == NetGatewayControlNormal && probe.m_closeReason == expected &&
        (!fillPool || (!peers[3].m_closing && peers[3].m_controls.size() == 1)) &&
        peers.count(2) == 0 && peers[1].m_closing && peers[1].m_controls.empty() &&
        routes.empty() && channels.empty() && opens.empty();
}

bool NetGatewayNodeWireTest::errorClose()
{
    const uint8_t failed[4] = {0xff, 0xff, 0xfe, 0xfd};
    const uint8_t failureNotice[4] = {0xfd, 0xfe, 0xff, 0xff};
    bool passed = GatewayWireOpenClose(failed, failureNotice);
    for (bool pending : {false, true})
    {
        passed = GatewayWireNotificationFailure(pending, NetGatewayAllocationSerialize, NI_NO_MEMORY) && passed;
        passed = GatewayWireNotificationFailure(pending, NetGatewayAllocationQueue, NI_NO_MEMORY) && passed;
        passed = GatewayWireNotificationFailure(pending, NetGatewayControlNormal, NI_LIMIT_EXCEEDED) && passed;
        passed = GatewayWireNotificationFailure(pending, NetGatewaySizeFailure, NI_INVALID_STATE) && passed;
    }
    return passed;
}

/** 控制队首恢复时必须在尝试运输之前检查已开始的背压期限
@return 截止前、到期与到期后三种边界的实际接纳次数、队列与关闭状态全部匹配
*/
bool NetGatewayNodeWireTest::controlStall()
{
    bool allPassed = true;
    for (uint64_t origin : {UINT64_C(0), UINT64_C(100)})
    {
    for (bool recoverWritable : {false, true})
    {
    for (uint64_t recovered = origin + 9; recovered <= origin + 11; ++recovered)
    {
        NetGatewayNodeConfig config;
        config.m_policy.m_controlStallMs = 10;
        NetGatewayNode node("node.test", "", "", config, NetGatewayReceiveConfig());
        bool writable = false;
        uint32_t attempts = 0;
        uint32_t accepted = 0;
        NetGatewayDiscoveryProbe probe(node);
        NetGatewayWireReceiver clock(node, 0, 0, origin);
        if (!clock.observe([](uint64_t, const NetInterfaceTunnelRecord&) { return NI_INVALID_STATE; }))
        {
            return false;
        }
        probe.m_submit = [&](uint64_t peer, const NetInterfaceFrame& frame) -> int32_t
        {
            if (peer != 3 || frame.m_kind != NI_RESPONSE || frame.m_messageType != NI_GATEWAY_DISCOVER ||
                frame.m_requestId != 17 || frame.m_payloadSize != 0)
            {
                return NI_PROTOCOL_ERROR;
            }
            ++attempts;
            if (!writable)
            {
                return NI_LIMIT_EXCEEDED;
            }
            ++accepted;
            return NI_OK;
        };
        NetGatewayNodePeer& peer = (node.*netNodeTestMember(NetNodeTestPeers()))[3];
        peer.m_role = NI_LINK_NODE;
        NetInterfaceFrame frame = {};
        frame.m_kind = NI_RESPONSE;
        frame.m_messageType = NI_GATEWAY_DISCOVER;
        frame.m_requestId = 17;
        if ((node.*netNodeTestMember(NetNodeTestQueueControl()))(3, frame, "") != NI_OK)
        {
            return false;
        }
        const auto flush = netNodeTestMember(NetGatewayFlushControlsAccess());
        (node.*flush)();
        if (attempts != 1 || accepted != 0 || peer.m_closing || peer.m_controls.size() != 1 || peer.m_blockedSince != origin)
        {
            return false;
        }
        writable = recoverWritable;
        clock.advanceClock(recovered);
        (node.*flush)();
        const bool timely = recovered < origin + 10;
        const bool passed = timely ?
            attempts == 2 && accepted == (recoverWritable ? 1U : 0U) && !peer.m_closing &&
            peer.m_controls.size() == (recoverWritable ? 0U : 1U) && peer.m_blockedSince == (recoverWritable ? 0 : origin) :
            attempts == 1 && accepted == 0 && peer.m_closing && probe.m_closeReason == NI_TIMEOUT;
        std::printf("CONTROL_STALL recovered=%llu attempts=%u accepted=%u closing=%d reason=%d expected=%s result=%s\n",
            static_cast<unsigned long long>(recovered), attempts, accepted, peer.m_closing ? 1 : 0, probe.m_closeReason,
            timely ? "sent" : "timeout-before-send", passed ? "PASS" : "FAIL");
        // 回调引用在本轮局部计数销毁前清除。
        probe.m_submit = nullptr;
        allPassed = passed && allPassed;
    }
    }
    }
    return allPassed;
}

/** 在一条真实路由上先由下层拒绝业务记录，再在指定时刻恢复接纳
@param [in] reverse true 检查服务到客户端，false 检查客户端到服务
@param [in] origin 首次背压的单调毫秒，覆盖零起点
@param [in] recovered 恢复时的单调毫秒，原队首期限为 origin + 10
@param [in] recoverWritable 本次是否恢复可写
@return 仅截止前提交，过期时无需下层再次拒绝也能释放全部积压
*/
static bool GatewayWireRecordStallRecovery(bool reverse, uint64_t origin, uint64_t recovered, bool recoverWritable)
{
    NetGatewayNodeConfig config;
    config.m_policy.m_recordStallMs = 10;
    NetGatewayNode node("node.test", "", "", config, NetGatewayReceiveConfig());
    bool writable = false;
    uint32_t attempts = 0;
    uint32_t accepted = 0;
    NetGatewayWireReceiver clock(node, 0, 0, origin);
    if (!clock.observe([&](uint64_t peer, const NetInterfaceTunnelRecord& record) -> int32_t
    {
        if (peer != (reverse ? 11U : 12U) || record.m_channel != (reverse ? 31U : 32U) ||
            record.m_product != 21 || record.m_kind != NI_TUNNEL_BYTES ||
            record.m_size != 1 || !record.m_data || record.m_data[0] != 0x5a)
        {
            return NI_PROTOCOL_ERROR;
        }
        ++attempts;
        if (!writable)
        {
            return NI_LIMIT_EXCEEDED;
        }
        ++accepted;
        return NI_OK;
    }) || !GatewayWireAddQueuedRoute(node, 1))
    {
        return false;
    }
    auto& routes = node.*netNodeTestMember(NetNodeTestRoutes());
    if (!GatewayWireEnqueueByte(node, reverse ? 12 : 11, reverse ? 32 : 31, 0x5a) ||
        attempts != 0 || node.*netNodeTestMember(NetNodeTestRecordBytes()) != 1)
    {
        return false;
    }
    routes.begin()->second->m_clientOpening = routes.begin()->second->m_serviceOpening = false;
    (node.*netNodeTestMember(NetNodeTestFlushRecords()))();
    if (attempts != 1 || accepted != 0 || node.*netNodeTestMember(NetNodeTestRecordBytes()) != 1)
    {
        return false;
    }
    writable = recoverWritable;
    clock.advanceClock(recovered);
    (node.*netNodeTestMember(NetNodeTestFlushRecords()))();
    const bool timely = recovered < origin + 10;
    const bool passed = node.*netNodeTestMember(NetNodeTestRecordBytes()) == (timely && !recoverWritable ? 1U : 0U) &&
        (timely ? attempts == 2 && accepted == (recoverWritable ? 1U : 0U) && routes.size() == 1 :
            attempts == 1 && accepted == 0 && routes.empty());
    std::printf("RECORD_STALL reverse=%d recovered=%llu attempts=%u accepted=%u routes=%u expected=%s result=%s\n",
        reverse ? 1 : 0, static_cast<unsigned long long>(recovered), attempts, accepted, static_cast<unsigned>(routes.size()),
        timely ? "sent" : "timeout-before-send", passed ? "PASS" : "FAIL");
    return passed;
}

bool NetGatewayNodeWireTest::recordStall()
{
    bool passed = true;
    for (uint64_t origin : {UINT64_C(0), UINT64_C(100)})
    {
        for (uint32_t direction = 0; direction < 2; ++direction)
        {
            for (bool writable : {false, true})
            {
                for (uint64_t recovered = origin + 9; recovered <= origin + 11; ++recovered)
                {
                    passed = GatewayWireRecordStallRecovery(direction != 0, origin, recovered, writable) && passed;
                }
            }
        }
    }
    return passed;
}