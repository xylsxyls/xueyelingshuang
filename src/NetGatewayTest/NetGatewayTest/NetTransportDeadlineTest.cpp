#include "NetTransportDeadlineTest.h"
#include "NetTransportDeadlineFixture.h"
// 本TU已用当前NetPeer源码建立同版本布局，桥只需这些已有类型，避免混入SDK副本。
#ifndef NET_PEER_API_INCLUDED
#define NET_PEER_API_INCLUDED
#define NET_TEST_BRIDGE_PEER_GUARD
#endif
#include "NetWork/NetWorkHostBridge.h"
#ifdef NET_TEST_BRIDGE_PEER_GUARD
#undef NET_TEST_BRIDGE_PEER_GUARD
#undef NET_PEER_API_INCLUDED
#endif
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
#include "../../NetServerManager/NetServerManager/NetGatewayAuthority.h"
#include <cstdio>
#include "NetGatewayCrtHookScope.h"
#if defined(_WIN32) && defined(_DEBUG)
#include <windows.h>
#include <atomic>
#endif

template class NetTransportDeadlineBind<NetTransportDeadlineHostTag, &NetHostSocket::m_state>;
template class NetTransportDeadlineBind<NetTransportDeadlineDirectTag, &NetDeadlineDirect::m_state>;
template class NetTransportDeadlineBind<NetTransportDeadlineRelayTag, &NetDeadlineRelay::m_state>;
template class NetTransportDeadlineBind<NetTransportDeadlineLinkTag, &NetDeadlineLink::m_state>;

/** 在回调之外核对独立证据
@param [in] condition 必须成立的条件
@param [in] message 失败诊断
*/
static void DeadlineRequire(bool condition, const char* message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

/** 只在启动前绑定本场景拥有的原始宿主
@param [in,out] socket 尚未创建资源的真实适配器
@param [in,out] wire 活到运输析构的原始宿主
*/
static void DeadlineBindHost(NetHostSocket& socket, NetTransportDeadlineWire& wire)
{
    NetHostSocketState& state = *(socket.*netTransportDeadlineMember(NetTransportDeadlineHostTag()));
    DeadlineRequire(state.m_phase == NET_HOST_IDLE && state.m_instance == nullptr, "deadline host binding after start");
    state.m_functions = wire.functions();
}

/** 绑定独占直连运输的原始宿主
@param [in,out] subject 本场景直连运输
@param [in,out] wire 生命周期更长的原始宿主
*/
static void DeadlineBindDirect(NetDeadlineDirect& subject, NetTransportDeadlineWire& wire)
{
    DeadlineBindHost((subject.*netTransportDeadlineMember(NetTransportDeadlineDirectTag()))->m_channel, wire);
}

/** 绑定独占中继运输的原始宿主
@param [in,out] subject 本场景中继运输
@param [in,out] wire 生命周期更长的原始宿主
*/
static void DeadlineBindRelay(NetDeadlineRelay& subject, NetTransportDeadlineWire& wire)
{
    DeadlineBindHost((subject.*netTransportDeadlineMember(NetTransportDeadlineRelayTag()))->m_channel, wire);
}

/** 绑定独占Link运输内部中继的原始宿主
@param [in,out] subject 本场景Link运输
@param [in,out] wire 生命周期更长的原始宿主
*/
static void DeadlineBindLink(NetDeadlineLink& subject, NetTransportDeadlineWire& wire)
{
    DeadlineBindRelay((subject.*netTransportDeadlineMember(NetTransportDeadlineLinkTag()))->m_raw, wire);
}

NetTransportDeadlineWire::NetTransportDeadlineWire() : m_observer(nullptr), m_connected(nullptr), m_data(nullptr),
    m_closed(nullptr), m_writeFault(0), m_pauseFault(0), m_live(false), m_paused(false), m_bad(false), m_writes(0), m_closes(0), m_destroys(0), m_connectReturnAt(0), m_pollReturnAt(0)
{
}

int32_t NetTransportDeadlineWire::create(void* context, void* observer, NetHostConnected connected, NetHostData data,
    NetHostWritable writable, NetHostClosed closed, void** instance)
{
    (void)writable;
    if (!context || !observer || !connected || !data || !closed || !instance)
    {
        return NI_INVALID_ARGUMENT;
    }
    NetTransportDeadlineWire& wire = *static_cast<NetTransportDeadlineWire*>(context);
    wire.m_bad = wire.m_bad || wire.m_observer != nullptr;
    wire.m_observer = observer; wire.m_connected = connected; wire.m_data = data; wire.m_closed = closed;
    *instance = &wire;
    return NI_OK;
}

int32_t NetTransportDeadlineWire::listen(void* instance, const char* address, uint32_t port, uint32_t maxPeers)
{
    (void)address; (void)port; (void)maxPeers;
    static_cast<NetTransportDeadlineWire*>(instance)->m_live = true;
    return NI_OK;
}

int32_t NetTransportDeadlineWire::connect(void* instance, const char* address, uint32_t port, uint64_t* peer)
{
    (void)address; (void)port;
    NetTransportDeadlineWire& wire = *static_cast<NetTransportDeadlineWire*>(instance);
    wire.m_live = true;
    if (wire.m_connectReturnAt != 0)
    {
        NetTransportDeadlineClock::m_now = wire.m_connectReturnAt;
    }
    *peer = 1;
    return NI_OK;
}

int32_t NetTransportDeadlineWire::poll(void* instance)
{
    NetTransportDeadlineWire& wire = *static_cast<NetTransportDeadlineWire*>(instance);
    if (wire.m_pollReturnAt != 0)
    {
        NetTransportDeadlineClock::m_now = wire.m_pollReturnAt;
    }
    return wire.m_live ? 1 : 0;
}

int32_t NetTransportDeadlineWire::write(void* instance, uint64_t peer, const uint8_t* bytes, uint32_t size)
{
    NetTransportDeadlineWire& wire = *static_cast<NetTransportDeadlineWire*>(instance);
    wire.m_bad = wire.m_bad || peer != 1 || (size != 0 && bytes == nullptr);
    if (!wire.m_live || wire.m_bad)
    {
        return NI_INVALID_STATE;
    }
    ++wire.m_writes;
    if (wire.m_writeFault != 0)
    {
        const uint32_t fault = wire.m_writeFault;
        wire.m_writeFault = 0;
        if (fault != 3)
        {
            wire.m_data(wire.m_observer, peer, wire.m_writeTail.data(), static_cast<uint32_t>(wire.m_writeTail.size()));
            wire.m_live = false;
            wire.m_closed(wire.m_observer, peer, -83);
        }
        if (fault != 1)
        {
            throw std::runtime_error("controlled host write failure");
        }
        return -1;
    }
    if (size != 0)
    {
        wire.m_output.insert(wire.m_output.end(), bytes, bytes + size);
    }
    return NI_OK;
}

int32_t NetTransportDeadlineWire::pause(void* instance, uint64_t peer, int32_t paused)
{
    NetTransportDeadlineWire& wire = *static_cast<NetTransportDeadlineWire*>(instance);
    wire.m_bad = wire.m_bad || peer != 1;
    if (wire.m_pauseFault != 0)
    {
        const uint32_t fault = wire.m_pauseFault;
        wire.m_pauseFault = 0;
        if (fault != 3)
        {
            wire.m_data(wire.m_observer, peer, wire.m_writeTail.data(), static_cast<uint32_t>(wire.m_writeTail.size()));
            wire.m_live = false;
            wire.m_closed(wire.m_observer, peer, -83);
        }
        if (fault != 1)
        {
            throw std::runtime_error("controlled host pause failure");
        }
        return -1;
    }
    wire.m_paused = paused != 0;
    return NI_OK;
}

int32_t NetTransportDeadlineWire::close(void* instance, uint64_t peer, int32_t reason)
{
    NetTransportDeadlineWire& wire = *static_cast<NetTransportDeadlineWire*>(instance);
    wire.m_bad = wire.m_bad || peer != 1;
    ++wire.m_closes;
    if (wire.m_live)
    {
        wire.m_live = false;
        wire.m_closed(wire.m_observer, peer, reason);
    }
    return NI_OK;
}

int32_t NetTransportDeadlineWire::shutdown(void* instance)
{
    NetTransportDeadlineWire& wire = *static_cast<NetTransportDeadlineWire*>(instance);
    return wire.m_live ? close(instance, 1, NI_OK) : NI_OK;
}

int32_t NetTransportDeadlineWire::destroy(void* instance)
{
    NetTransportDeadlineWire& wire = *static_cast<NetTransportDeadlineWire*>(instance);
    wire.m_bad = wire.m_bad || wire.m_live;
    ++wire.m_destroys;
    return NI_OK;
}

uint32_t NetTransportDeadlineWire::port(void* instance)
{
    (void)instance;
    return 9500;
}

uint32_t NetTransportDeadlineWire::peers(void* instance)
{
    return static_cast<NetTransportDeadlineWire*>(instance)->m_live ? 1U : 0U;
}

NetHostFunctions NetTransportDeadlineWire::functions()
{
    NetHostFunctions result = {};
    result.structSize = sizeof(result); result.version = 1; result.context = this;
    result.create = create; result.listen = listen; result.connect = connect; result.poll = poll;
    result.write = write; result.pauseRead = pause; result.close = close; result.shutdown = shutdown;
    result.destroy = destroy; result.localPort = port; result.peerCount = peers;
    result.entropy = NetInterfaceTlsTestPair::strongRandom;
    return result;
}

uint32_t NetTransportDeadlineWire::transfer(NetTransportDeadlineWire& from)
{
    if (!m_live || m_paused || from.m_output.empty())
    {
        return 0;
    }
    const uint32_t count = static_cast<uint32_t>((std::min)(from.m_output.size(), size_t(1024)));
    m_data(m_observer, 1, from.m_output.data(), count);
    from.m_output.erase(from.m_output.begin(), from.m_output.begin() + count);
    return count;
}

NetTransportDeadlineEvents::NetTransportDeadlineEvents() : m_bad(false), m_ready(0), m_closes(0), m_reason(NI_READY),
    m_controlOffers(0), m_recordOffers(0), m_acceptControl(0), m_acceptRecord(0)
{
}

void NetTransportDeadlineEvents::onReady(uint64_t peer)
{
    ++m_ready;
    m_bad = m_bad || peer != 1 || m_ready != 1 || m_closes != 0;
}

bool NetTransportDeadlineEvents::onFrame(uint64_t peer, const NetInterfaceFrame& frame)
{
    (void)peer; (void)frame;
    m_bad = true;
    return true;
}

void NetTransportDeadlineEvents::onClosed(uint64_t peer, int32_t reason, int32_t detail)
{
    (void)detail;
    ++m_closes;
    m_bad = m_bad || peer != 1 || m_closes != 1;
    if (m_closes == 1)
    {
        m_reason = reason;
    }
}

void NetTransportDeadlineEvents::onRelayConnected(uint64_t peer)
{
    onReady(peer);
}

bool NetTransportDeadlineEvents::onRelayRecord(uint64_t peer, const NetInterfaceTunnelRecord& record)
{
    ++m_recordOffers;
    if (peer != 1 || m_closes != 0 || record.m_kind != NI_TUNNEL_BYTES || record.m_product != 7 ||
        record.m_channel != 1 || record.m_size != 3 || record.m_data == nullptr ||
        record.m_data[0] == 0 || record.m_data[0] > 2 || record.m_data[1] != 83 || record.m_data[2] != 0)
    {
        m_bad = true;
        return true;
    }
    const uint32_t id = record.m_data[0];
    if (id > m_acceptRecord)
    {
        return false;
    }
    m_bad = m_bad || std::find(m_records.begin(), m_records.end(), id) != m_records.end();
    m_records.push_back(id);
    return true;
}

void NetTransportDeadlineEvents::onRelayClosed(uint64_t peer, int32_t reason)
{
    onClosed(peer, reason, 0);
}

void NetTransportDeadlineEvents::onLinkReady(uint64_t peer, const NetInterfaceLinkPeer& identity)
{
    m_bad = m_bad || (identity.m_role != NI_LINK_CLIENT && identity.m_role != NI_LINK_NODE);
    onReady(peer);
}

bool NetTransportDeadlineEvents::onLinkControl(uint64_t peer, const NetInterfaceFrame& frame)
{
    ++m_controlOffers;
    m_bad = m_bad || peer != 1 || m_closes != 0 || frame.m_kind != NI_REQUEST || frame.m_productId != 0 ||
        frame.m_messageType != NI_GATEWAY_DISCOVER || frame.m_requestId == 0 || frame.m_requestId > 2 || frame.m_payloadSize != 0;
    if (frame.m_requestId > m_acceptControl)
    {
        return false;
    }
    m_bad = m_bad || std::find(m_controls.begin(), m_controls.end(), frame.m_requestId) != m_controls.end();
    m_controls.push_back(frame.m_requestId);
    return true;
}

bool NetTransportDeadlineEvents::onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& record)
{
    return onRelayRecord(peer, record);
}

void NetTransportDeadlineEvents::onLinkClosed(uint64_t peer, int32_t reason)
{
    onClosed(peer, reason, 0);
}

NetTransportDeadlineIdentity::NetTransportDeadlineIdentity() : m_name("node.0123456789abcdef0123456789abcdef")
{
    try
    {
        DeadlineRequire(NetInterfaceCertificate::createRequest(m_name, NetInterfaceTlsTestPair::strongRandom,
            nullptr, m_key, m_request) == NI_OK && NetGatewayAuthority::issueLocalIdentity(m_name, m_request,
                NetInterfaceTlsTestPair::strongRandom, nullptr, m_certificate) == NI_OK, "deadline offline node identity");
    }
    catch (...)
    {
        NetInterface::wipe(m_key.empty() ? nullptr : reinterpret_cast<uint8_t*>(&m_key[0]), static_cast<uint32_t>(m_key.size()));
        throw;
    }
}

NetTransportDeadlineIdentity::~NetTransportDeadlineIdentity()
{
    NetInterface::wipe(m_key.empty() ? nullptr : reinterpret_cast<uint8_t*>(&m_key[0]), static_cast<uint32_t>(m_key.size()));
}

NetInterfaceLinkOptions NetTransportDeadlineIdentity::options() const
{
    NetInterfaceLinkOptions result = {};
    result.m_version = 3; result.m_role = NI_LINK_NODE; result.m_name = m_name.c_str();
    result.m_peerRoles = 1U << NI_LINK_CLIENT; result.m_tls.server = 1;
    result.m_tls.entropy = NetInterfaceTlsTestPair::strongRandom;
    result.m_tls.privateKey = reinterpret_cast<const uint8_t*>(m_key.c_str());
    result.m_tls.privateKeySize = static_cast<uint32_t>(m_key.size() + 1);
    result.m_tls.certificate = reinterpret_cast<const uint8_t*>(m_certificate.c_str());
    result.m_tls.certificateSize = static_cast<uint32_t>(m_certificate.size() + 1);
    return result;
}

/** 在直连原始拨号截止前、恰好和之后交付connected
@param [in] boundary -1为截止前，0恰好，1之后
*/
static void DeadlineDirectStartup(int boundary)
{
    NetTransportDeadlineClock::m_now = 100000;
    NetTransportDeadlineWire wire;
    NetTransportDeadlineEvents events;
    {
        NetDeadlineDirect subject;
        DeadlineBindDirect(subject, wire);
        NetInterfaceTlsOptions tls = NetInterfaceTlsTestPair::options(false, "localhost");
        tls.entropy = NetInterfaceTlsTestPair::strongRandom; tls.entropyContext = nullptr; tls.handshakeTimeoutMs = 100;
        uint64_t peer = 0;
        const int32_t dialed = subject.connect("127.0.0.1", 9500, tls, &events, peer);
        if (dialed != NI_OK || peer != 1)
        {
            std::fprintf(stderr, "DEADLINE_DIRECT_DIAL result=%d peer=%llu timeout=%u clock=%llu created=%u\n", dialed,
                static_cast<unsigned long long>(peer), tls.handshakeTimeoutMs,
                static_cast<unsigned long long>(NetTransportDeadlineClock::m_now), wire.m_observer != nullptr ? 1U : 0U);
        }
        DeadlineRequire(dialed == NI_OK && peer == 1, "deadline direct dial");
        NetTransportDeadlineClock::m_now = 100100 + boundary;
        wire.m_connected(wire.m_observer, peer);
        for (uint32_t step = 0; step < 4; ++step)
        {
            subject.poll();
        }
        DeadlineRequire(!wire.m_bad && !events.m_bad && events.m_ready == 0, "deadline direct raw callback contract");
        if (boundary < 0)
        {
            DeadlineRequire(wire.m_writes != 0 && !wire.m_output.empty() && events.m_closes == 0,
                "in-time connected must start real TLS output");
        }
        else
        {
            DeadlineRequire(wire.m_writes == 0 && wire.m_output.empty() && events.m_closes == 1 &&
                events.m_reason == NET_INTERFACE_TLS_TIMEOUT && wire.m_closes == 1,
                "expired connected started TLS or lost its unique timeout");
        }
        subject.shutdown();
    }
    DeadlineRequire(!wire.m_bad && !events.m_bad && wire.m_destroys == 1 && !wire.m_live, "deadline direct resource ownership");
}

/** 在中继原始拨号截止前、恰好和之后交付connected
@param [in] boundary -1为截止前，0恰好，1之后
@param [in] duringConnect true在宿主connect返回之前交付，false在后续poll阶段交付
*/
static void DeadlineRelayStartup(int boundary, bool duringConnect = false)
{
    NetTransportDeadlineClock::m_now = 100000;
    NetTransportDeadlineWire relayWire;
    NetTransportDeadlineEvents relayEvents;
    {
        NetRelayPoolConfig config; config.m_startupMs = 10;
        NetDeadlineRelay subject(NetHostPoolConfig(), config);
        DeadlineBindRelay(subject, relayWire);
        if (duringConnect)
        {
            relayWire.m_connectReturnAt = 100010 + boundary;
        }
        uint64_t peer = 0;
        DeadlineRequire(subject.connect("127.0.0.1", 9500, &relayEvents, peer) == NI_OK && peer == 1, "deadline relay dial");
        NetTransportDeadlineClock::m_now = 100010 + boundary;
        relayWire.m_connected(relayWire.m_observer, peer);
        for (uint32_t step = 0; step < 4; ++step)
        {
            subject.poll();
        }
        DeadlineRequire(!relayWire.m_bad && !relayEvents.m_bad, "deadline relay callback contract");
        DeadlineRequire(boundary < 0 ? relayEvents.m_ready == 1 && relayEvents.m_closes == 0 :
            relayEvents.m_ready == 0 && relayEvents.m_closes == 1 && relayEvents.m_reason == NI_TIMEOUT && relayWire.m_closes == 1,
            "relay connected violated the original startup deadline");
        subject.shutdown();
    }
    DeadlineRequire(!relayWire.m_bad && !relayEvents.m_bad && relayWire.m_destroys == 1 && !relayWire.m_live,
        "deadline relay startup resource ownership");
}

/** 编码真实NTW3记录，正文独立标记其队首顺序
@param [in] id 本场景记录号1或2
@param [in,out] bytes 追加完整编码记录
*/
static void DeadlineAppendRecord(uint8_t id, std::vector<uint8_t>& bytes)
{
    const uint8_t body[] = {id, 83, 0};
    const NetInterfaceTunnelRecord record = {NI_TUNNEL_BYTES, 7, 1, body, sizeof(body)};
    uint8_t encoded[64] = {};
    uint32_t size = 0;
    DeadlineRequire(NetInterfaceTunnel::encode(record, encoded, sizeof(encoded), size) == NI_OK, "deadline real NTW3 encoding");
    bytes.insert(bytes.end(), encoded, encoded + size);
}

/** 验证原始中继队首到期前/边界/之后及后继独立期限
@param [in] begin 合法单调起点，包括0
@param [in] boundary -1在截止前接纳，0恰好，1之后
@param [in] hostReason NI_READY不关闭宿主，其他值在首次拒收后交付真实宿主终态
*/
static void DeadlineRelayBackpressure(uint64_t begin, int boundary, int32_t hostReason = NI_READY)
{
    NetTransportDeadlineClock::m_now = begin;
    NetTransportDeadlineWire wire;
    NetTransportDeadlineEvents events;
    {
        NetRelayPoolConfig config; config.m_backpressureMs = 10;
        NetDeadlineRelay subject(NetHostPoolConfig(), config);
        DeadlineBindRelay(subject, wire);
        uint64_t peer = 0;
        DeadlineRequire(subject.connect("127.0.0.1", 9500, &events, peer) == NI_OK && peer == 1, "deadline relay input dial");
        wire.m_connected(wire.m_observer, peer);
        subject.poll();
        DeadlineRequire(events.m_ready == 1 && !wire.m_paused, "deadline relay input connected");
        std::vector<uint8_t> bytes;
        DeadlineAppendRecord(1, bytes); DeadlineAppendRecord(2, bytes);
        wire.m_data(wire.m_observer, peer, bytes.data(), static_cast<uint32_t>(bytes.size()));
        subject.poll();
        DeadlineRequire(events.m_recordOffers == 1 && events.m_records.empty() && events.m_closes == 0,
            "deadline relay first refusal missing");
        if (hostReason != NI_READY)
        {
            wire.m_live = false;
            wire.m_closed(wire.m_observer, peer, hostReason);
        }
        NetTransportDeadlineClock::m_now = boundary < 0 ? begin + 9 : begin + 10 + static_cast<uint32_t>(boundary);
        events.m_acceptRecord = 1;
        subject.poll();
        if (boundary < 0)
        {
            DeadlineRequire(events.m_records.size() == 1 && events.m_records[0] == 1 && events.m_recordOffers == 3 &&
                events.m_closes == 0, "relay successor did not become a separate refused head");
            NetTransportDeadlineClock::m_now = begin + 10;
            events.m_acceptRecord = 2;
            subject.poll();
            DeadlineRequire(events.m_records.size() == 2 && events.m_records[1] == 2 && events.m_recordOffers == 4 &&
                events.m_closes == 0, "relay successor inherited the old head deadline");
        }
        else
        {
            for (uint32_t step = 0; step < 4; ++step)
            {
                subject.poll();
            }
            DeadlineRequire(events.m_recordOffers == 1 && events.m_records.empty() && events.m_closes == 1 &&
                events.m_reason == (hostReason < 0 ? hostReason : NI_TIMEOUT) &&
                (hostReason != NI_READY || wire.m_closes == 1),
                "expired relay head called listener or was accepted after deadline");
        }
        DeadlineRequire(!events.m_bad && !wire.m_bad, "deadline relay input callback evidence");
        subject.shutdown();
    }
    DeadlineRequire(!events.m_bad && !wire.m_bad && wire.m_destroys == 1 && !wire.m_live, "deadline relay input resource ownership");
}

/** 推进两个真实Link/TLS执行者并转交原始密文，不改其认证状态
@param [in,out] client,server 当前成对运输
@param [in,out] clientWire,serverWire 对应原始宿主
@param [in] end 本用例真实单调外层截止
*/
static void DeadlineAdvanceLink(NetDeadlineLink& client, NetDeadlineLink& server,
    NetTransportDeadlineWire& clientWire, NetTransportDeadlineWire& serverWire, uint64_t end)
{
    DeadlineRequire(NetInterface::monotonicMilliseconds() < end, "deadline Link fixture exceeded real outer deadline");
    DeadlineRequire(client.poll() && server.poll(), "deadline Link unexpectedly stopped");
    serverWire.transfer(clientWire); clientWire.transfer(serverWire);
}

/** 在真实Link上发送控制帧或透明记录
@param [in,out] client 本场景已认证客户端
@param [in] control true控制帧，false透明记录
@param [in] id 请求或记录号1或2
*/
static void DeadlineSendLink(NetDeadlineLink& client, bool control, uint8_t id)
{
    if (control)
    {
        NetInterfaceFrame frame = {};
        frame.m_kind = NI_REQUEST; frame.m_messageType = NI_GATEWAY_DISCOVER; frame.m_requestId = id;
        DeadlineRequire(client.sendControl(1, frame) == NI_OK, "deadline Link control submission");
    }
    else
    {
        const uint8_t body[] = {id, 83, 0};
        const NetInterfaceTunnelRecord record = {NI_TUNNEL_BYTES, 7, 1, body, sizeof(body)};
        DeadlineRequire(client.sendRecord(1, record) == NI_OK, "deadline Link record submission");
    }
}

/** 验证真实Link解码队首不在到期后回调，并核对后继头独立计时
@param [in] node 本测试拥有的真实节点身份
@param [in] control true控制帧，false透明记录
@param [in] boundary -1截止前，0恰好，1之后
*/
static void DeadlineLinkBackpressure(const NetInterfaceLinkOptions& node, bool control, int boundary)
{
    NetTransportDeadlineClock::m_now = 100000;
    const uint64_t end = NetInterface::monotonicMilliseconds() + 5000;
    NetTransportDeadlineWire clientWire, serverWire;
    NetTransportDeadlineEvents receiving, sending;
    {
        NetLinkTransportConfig config; config.m_backpressureMs = 10;
        NetDeadlineLink client, server(config);
        DeadlineBindLink(client, clientWire); DeadlineBindLink(server, serverWire);
        DeadlineRequire(server.listen("127.0.0.1", 9500, node, &receiving) == NI_OK, "deadline Link listen");
        NetInterfaceLinkOptions options = {};
        options.m_version = 3; options.m_role = NI_LINK_CLIENT; options.m_tls.entropy = NetInterfaceTlsTestPair::strongRandom;
        uint64_t peer = 0;
        DeadlineRequire(client.connect("127.0.0.1", 9500, options, &sending, peer) == NI_OK && peer == 1, "deadline Link dial");
        serverWire.m_connected(serverWire.m_observer, peer); clientWire.m_connected(clientWire.m_observer, peer);
        while (receiving.m_ready == 0 || sending.m_ready == 0)
        {
            DeadlineAdvanceLink(client, server, clientWire, serverWire, end);
        }
        DeadlineRequire(!receiving.m_bad && !sending.m_bad && receiving.m_ready == 1 && sending.m_ready == 1,
            "deadline Link real TLS authentication");
        DeadlineSendLink(client, control, 1);
        while ((control ? receiving.m_controlOffers : receiving.m_recordOffers) == 0)
        { DeadlineAdvanceLink(client, server, clientWire, serverWire, end); }
        DeadlineRequire(receiving.m_controls.empty() && receiving.m_records.empty() && receiving.m_closes == 0 &&
            (control ? receiving.m_controlOffers : receiving.m_recordOffers) == 1, "deadline Link first refusal missing");
        NetTransportDeadlineClock::m_now = 100010 + boundary;
        receiving.m_acceptControl = 1; receiving.m_acceptRecord = 1;
        if (boundary < 0)
        {
            DeadlineSendLink(client, control, 2);
            while (control ? receiving.m_controlOffers < 3 : receiving.m_recordOffers < 3)
            { DeadlineAdvanceLink(client, server, clientWire, serverWire, end); }
            DeadlineRequire(control ? receiving.m_controls.size() == 1 && receiving.m_controls[0] == 1 :
                receiving.m_records.size() == 1 && receiving.m_records[0] == 1,
                "deadline Link successor was not independently refused");
            NetTransportDeadlineClock::m_now = 100010;
            receiving.m_acceptControl = 2; receiving.m_acceptRecord = 2;
            server.poll();
            DeadlineRequire(control ? receiving.m_controls.size() == 2 && receiving.m_controls[1] == 2 :
                receiving.m_records.size() == 2 && receiving.m_records[1] == 2,
                "deadline Link successor inherited its predecessor deadline");
            DeadlineRequire(receiving.m_closes == 0, "deadline Link successor unexpectedly closed");
        }
        else
        {
            for (uint32_t step = 0; step < 4; ++step)
            {
                server.poll();
            }
            DeadlineRequire(receiving.m_controls.empty() && receiving.m_records.empty() &&
                (control ? receiving.m_controlOffers : receiving.m_recordOffers) == 1 &&
                receiving.m_closes == 1 && receiving.m_reason == NI_TIMEOUT && serverWire.m_closes == 1,
                "expired Link head called listener or was accepted after deadline");
        }
        DeadlineRequire(!receiving.m_bad && !sending.m_bad && !clientWire.m_bad && !serverWire.m_bad &&
            NetInterface::monotonicMilliseconds() < end, "deadline Link sticky callback evidence or outer deadline");
        client.shutdown(); server.shutdown();
    }
    DeadlineRequire(!receiving.m_bad && !sending.m_bad && !clientWire.m_bad && !serverWire.m_bad &&
        clientWire.m_destroys == 1 && serverWire.m_destroys == 1 && !clientWire.m_live && !serverWire.m_live,
        "deadline Link resource ownership");
}

/** 独立执行每个场景并保存失败，旧实现的首错不能遮住其他反例
@param [in] kind 0直连启动、1中继启动、2中继背压、3控制背压、4记录背压
@param [in] begin 中继背压的合法起点，其他场景只用于日志
@param [in] boundary -1截止前、0恰好、1之后
@param [in] node Link场景的身份；其他场景可空
@param [in,out] failures 已失败场景数，只增不减
*/
static void DeadlineScenario(uint32_t kind, uint64_t begin, int boundary,
    const NetInterfaceLinkOptions* node, uint32_t& failures)
{
    const char* names[] = {"direct-startup", "relay-startup", "relay-record", "link-control", "link-record"};
    try
    {
        if (kind == 0)
        {
            DeadlineDirectStartup(boundary);
        }
        else if (kind == 1)
        {
            DeadlineRelayStartup(boundary); DeadlineRelayStartup(boundary, true);
        }
        else if (kind == 2)
        {
            DeadlineRelayBackpressure(begin, boundary);
        }
        else
        {
            DeadlineLinkBackpressure(*node, kind == 3, boundary);
        }
    }
    catch (const std::exception& error)
    {
        ++failures;
        std::fprintf(stderr, "TRANSPORT_DEADLINE_CASE kind=%s begin=%llu boundary=%d FAIL %s\n", names[kind],
            static_cast<unsigned long long>(begin), boundary, error.what());
    }
    catch (...)
    {
        ++failures;
        std::fprintf(stderr, "TRANSPORT_DEADLINE_CASE kind=%s begin=%llu boundary=%d FAIL unknown exception\n", names[kind],
            static_cast<unsigned long long>(begin), boundary);
    }
}

/** 直接构造有效/无效对象池，监听结果必须反映本层池而不是下层宿主
@param [in] node 本测试签发且仍存活的管理身份
*/
static void DeadlinePeerPoolStartup(const NetInterfaceLinkOptions& node)
{
    uint32_t failures = 0;
    for (uint32_t kind = 0; kind != 2; ++kind)
    {
        for (uint32_t invalid = 0; invalid != 2; ++invalid)
        {
            NetTransportDeadlineWire wire;
            NetTransportDeadlineEvents events;
            int32_t started = NI_INVALID_STATE;
            bool untouched = false;
            if (kind == 0)
            {
                NetDirectTransportConfig config;
                config.m_peers.initialCapacity = invalid != 0 ? 2 : 1;
                config.m_peers.maximumCapacity = 1;
                NetDeadlineDirect subject(config);
                DeadlineBindDirect(subject, wire);
                started = subject.listen("127.0.0.1", 9500, NetInterfaceTlsTestPair::options(true, "localhost"), &events, 1);
                untouched = wire.m_observer == nullptr && !wire.m_live;
                subject.shutdown();
            }
            else
            {
                NetLinkTransportConfig config;
                config.m_peers.initialCapacity = invalid != 0 ? 2 : 1;
                config.m_peers.maximumCapacity = 1;
                NetDeadlineLink subject(config);
                DeadlineBindLink(subject, wire);
                started = subject.listen("127.0.0.1", 9500, node, &events);
                untouched = wire.m_observer == nullptr && !wire.m_live;
                subject.shutdown();
            }
            const bool passed = invalid != 0 ? started == NI_INVALID_ARGUMENT && untouched :
                started == NI_OK && !untouched;
            std::printf("TRANSPORT_PEER_POOL kind=%u invalid=%u result=%d untouched=%u %s\n",
                kind, invalid, started, untouched ? 1U : 0U, passed ? "PASS" : "FAIL");
            if (!passed)
            {
                ++failures;
            }
        }
    }
    DeadlineRequire(failures == 0, "invalid peer pool published successful listener");
}


NetTransportDrainEvents::NetTransportDrainEvents() : m_atReady(false), m_after(0)
{
    for (uint32_t i = 0; i < 2; ++i)
    {
        m_readyByPeer[i] = m_framesByPeer[i] = m_closedByPeer[i] = 0;
        m_reasons[i] = NI_READY;
        m_details[i] = 0;
    }
    m_acceptControl = 2; m_acceptRecord = 2;
}
void NetTransportDrainEvents::onReady(uint64_t peer)
{
    if (peer < 1 || peer > 2)
    {
        m_bad = true; return;
    }
    m_bad = m_bad || ++m_readyByPeer[peer - 1] != 1 || m_closedByPeer[peer - 1] != 0;
    ++m_ready;
    if (peer == 1 && m_atReady)
    {
        NetTransportDeadlineClock::m_now = m_after;
    }
}
bool NetTransportDrainEvents::onFrame(uint64_t peer, const NetInterfaceFrame& frame)
{
    if (peer < 1 || peer > 2)
    {
        m_bad = true; return true;
    }
    const uint32_t count = ++m_framesByPeer[peer - 1];
    m_bad = m_bad || m_closedByPeer[peer - 1] != 0 || frame.m_kind != NI_REQUEST ||
        frame.m_requestId != count || frame.m_payloadSize != 1 || !frame.m_payload || frame.m_payload[0] != 0x52;
    if (peer == 1 && count == 1 && !m_atReady)
    {
        NetTransportDeadlineClock::m_now = m_after;
    }
    return true;
}
void NetTransportDrainEvents::onClosed(uint64_t peer, int32_t reason, int32_t detail)
{
    (void)detail;
    if (peer < 1 || peer > 2)
    {
        m_bad = true; return;
    }
    ++m_closes;
    m_bad = m_bad || ++m_closedByPeer[peer - 1] != 1;
    m_reasons[peer - 1] = reason;
    m_details[peer - 1] = detail;
}
bool NetTransportDrainEvents::onLinkControl(uint64_t peer, const NetInterfaceFrame& frame)
{
    const bool accepted = NetTransportDeadlineEvents::onLinkControl(peer, frame);
    if (!m_atReady && m_controlOffers == 1)
    {
        NetTransportDeadlineClock::m_now = m_after;
    }
    return accepted;
}
bool NetTransportDrainEvents::onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& record)
{
    return NetTransportDeadlineEvents::onLinkRecord(peer, record);
}

/** 转交真实Connection密文，不修改内部TLS阶段
@param [in,out] source,destination 实际连接
*/
static void DeadlineConnectionTransfer(NetInterfaceConnection& source, NetInterfaceConnection& destination)
{
    const uint8_t* bytes = nullptr;
    uint32_t size = 0, used = 0;
    DeadlineRequire(source.peekOutput(bytes, size) >= 0 && destination.feed(bytes, size, used) >= 0 &&
        source.consumeOutput(used) >= 0, "transport drain actual TLS transfer");
}

/** 以真实TLS握手及两帧为白盒前置条件，验证同轮两个代次的EOF期限
@param [in] atReady 在就绪回调跨界，否则在首帧跨界
@param [in] boundary -1截止前，0恰好，1之后
@param [in] hostReason 已观测的宿主终态，NI_OK时仍需TLS认证关闭
*/
static void DeadlineDirectDrain(bool atReady, int boundary, int32_t hostReason = NI_OK)
{
    NetTransportDeadlineClock::m_now = 1000;
    NetTransportDrainEvents events;
    events.m_atReady = atReady; events.m_after = 1100 + boundary;
    NetDirectTransportConfig config; config.m_drainTimeoutMs = 100;
    NetDeadlineDirectState subject(config);
    const NetInterfaceTlsOptions serverOptions = NetInterfaceTlsTestPair::options(true, "localhost");
    DeadlineRequire(subject.configure(serverOptions, &events, true) == NI_OK, "transport drain configure");
    for (uint64_t id = 1; id <= 2; ++id)
    {
        NetObjectReference<NetDeadlineDirectPeer> peer;
        DeadlineRequire(subject.m_peerPool->create(peer) == NI_OK, "transport drain real peer allocation");
        // 仅建立字节宿主已连接、TLS事件尚未派发的前置条件；TLS就绪来自下面的实际握手。
        peer->m_connected = true;
        peer->m_connection.reset(new NetDeadlineTlsConnection(serverOptions));
        NetInterfaceConnection remote(NetInterfaceTlsTestPair::options(false, "localhost"));
        bool ready = false;
        for (uint32_t step = 0; step < 20000; ++step)
        {
            DeadlineRequire(peer->m_connection->progress(1000) >= 0 && remote.progress(1000) >= 0, "transport drain TLS handshake");
            DeadlineConnectionTransfer(remote, *peer->m_connection);
            DeadlineConnectionTransfer(*peer->m_connection, remote);
            if (remote.status() == NET_INTERFACE_TLS_READY && peer->m_connection->status() == NET_INTERFACE_TLS_READY)
            { ready = true; break; }
        }
        DeadlineRequire(ready, "transport drain TLS handshake budget");
        const uint8_t body = 0x52;
        NetInterfaceFrame frame = {};
        frame.m_kind = NI_REQUEST; frame.m_productId = 101; frame.m_messageType = 7;
        frame.m_payload = &body; frame.m_payloadSize = 1;
        for (uint64_t request = 1; request <= 2; ++request)
        {
            frame.m_requestId = request;
            DeadlineRequire(remote.send(frame) == NI_OK, "transport drain frame submission");
        }
        for (uint32_t step = 0; step < 20; ++step)
        {
            DeadlineRequire(remote.progress(1000) >= 0, "transport drain TLS output");
            DeadlineConnectionTransfer(remote, *peer->m_connection);
            if (remote.outputState() == NI_OK)
            {
                break;
            }
        }
        DeadlineRequire(remote.outputState() == NI_OK, "transport drain ciphertext remained");
        subject.m_peers.insert(std::make_pair(id, std::move(peer)));
        subject.onClosed(id, hostReason, hostReason < 0 ? 73 : 0);
    }
    NetTransportDeadlineClock::m_now = 1099;
    subject.poll();
    const uint32_t first = boundary < 0 ? 2 : atReady ? 0 : 1;
    const uint32_t second = boundary < 0 ? 2 : 0;
    const bool passed = !events.m_bad && events.m_readyByPeer[0] == 1 &&
        events.m_readyByPeer[1] == (boundary < 0 ? 1U : 0U) &&
        events.m_framesByPeer[0] == first && events.m_framesByPeer[1] == second &&
        events.m_closedByPeer[0] == 1 && events.m_closedByPeer[1] == 1 && subject.m_peers.empty() &&
        events.m_reasons[0] == (hostReason < 0 ? hostReason : NET_INTERFACE_TLS_TRUNCATED) &&
        events.m_reasons[1] == (hostReason < 0 ? hostReason : NET_INTERFACE_TLS_TRUNCATED) &&
        events.m_details[0] == (hostReason < 0 ? 73 : 0) && events.m_details[1] == (hostReason < 0 ? 73 : 0);
    std::printf("DIRECT_DRAIN ready=%u boundary=%d frames=%u/%u expected=%u/%u %s\n",
        atReady ? 1U : 0U, boundary, events.m_framesByPeer[0], events.m_framesByPeer[1], first, second, passed ? "PASS" : "FAIL");
    DeadlineRequire(passed, "direct drain delivered after callback crossed fixed cutoff");
}

/** 搬运实际Link输出，失败必须保留在测试结果中
@param [in,out] source,destination 实际Link对象
*/
static void DeadlineLinkTransfer(NetInterfaceLink& source, NetInterfaceLink& destination)
{
    for (uint32_t step = 0; step < 64; ++step)
    {
        NetInterfaceTunnelRecord record = {};
        const int32_t available = source.peekOutput(record);
        DeadlineRequire(available >= 0, "Link drain output status");
        if (available != NI_READY)
        {
            return;
        }
        DeadlineRequire(destination.accept(record) == NI_OK && source.consumeOutput() == NI_OK, "Link drain transfer");
    }
    DeadlineRequire(false, "Link drain transfer step budget");
}

/** 验证Link控制帧及透明记录共用的固定EOF期限
@param [in] node 实际测试证书与私钥
@param [in] kind 0控制回调后控制，1就绪后控制，2控制后透明记录，3就绪后透明记录
@param [in] boundary -1截止前，0恰好，1之后
*/
static void DeadlineLinkDrain(const NetInterfaceLinkOptions& node, uint32_t kind, int boundary)
{
    NetTransportDeadlineClock::m_now = 1000;
    NetTransportDrainEvents events;
    events.m_atReady = kind == 1 || kind == 3; events.m_after = 1100 + boundary;
    NetLinkTransportConfig config; config.m_link.m_drainTimeoutMs = 100;
    NetDeadlineLinkState subject(config);
    DeadlineRequire(subject.configure(node, &events) == NI_OK, "Link drain configure");
    NetObjectReference<NetDeadlineLinkPeer> peer;
    DeadlineRequire(subject.m_peerPool->create(peer, node, config.m_link) == NI_OK, "Link drain real peer allocation");
    peer->m_connected = true;
    NetInterfaceLinkOptions options = {};
    options.m_version = 3; options.m_role = NI_LINK_CLIENT; options.m_tls.entropy = NetInterfaceTlsTestPair::strongRandom;
    NetInterfaceLink remote(options);
    bool ready = false;
    for (uint32_t step = 0; step < 20000; ++step)
    {
        DeadlineRequire(remote.progress(1000) >= 0 && peer->m_link.progress(1000) >= 0, "Link drain real handshake");
        DeadlineLinkTransfer(remote, peer->m_link); DeadlineLinkTransfer(peer->m_link, remote);
        if (remote.status() == NI_READY && peer->m_link.status() == NI_READY)
        {
            ready = true; break;
        }
    }
    DeadlineRequire(ready, "Link drain handshake budget");
    if (kind != 3)
    {
        NetInterfaceFrame frame = {};
        frame.m_kind = NI_REQUEST; frame.m_messageType = NI_GATEWAY_DISCOVER;
        for (uint64_t id = 1; id <= (kind == 2 ? 1U : 2U); ++id)
        {
            frame.m_requestId = id;
            DeadlineRequire(remote.sendControl(frame) == NI_OK, "Link drain control send");
        }
    }
    if (kind >= 2)
    {
        const uint8_t body[] = {1, 83, 0};
        const NetInterfaceTunnelRecord record = {NI_TUNNEL_BYTES, 7, 1, body, sizeof(body)};
        DeadlineRequire(remote.sendRecord(record) == NI_OK, "Link drain opaque send");
    }
    for (uint32_t step = 0; step < 20; ++step)
    {
        DeadlineRequire(remote.progress(1000) >= 0, "Link drain output progress");
        DeadlineLinkTransfer(remote, peer->m_link);
        if (remote.outputState() == NI_OK)
        {
            break;
        }
    }
    DeadlineRequire(remote.outputState() == NI_OK && peer->m_link.drainInput(1000) == NI_READY, "Link drain queued input");
    subject.m_peers.insert(std::make_pair(uint64_t(1), std::move(peer)));
    subject.onRelayClosed(1, NI_OK);
    NetTransportDeadlineClock::m_now = 1099;
    subject.pump(1, *subject.m_peers.begin()->second);
    subject.collectClosed();
    const uint32_t controls = kind == 3 ? 0 : boundary < 0 ? (kind == 2 ? 1U : 2U) : events.m_atReady ? 0U : 1U;
    const uint32_t records = kind >= 2 && boundary < 0 ? 1U : 0U;
    bool passed = !events.m_bad && events.m_ready == 1 && events.m_controls.size() == controls && events.m_records.size() == records;
    if (boundary >= 0)
    {
        passed = passed && events.m_closedByPeer[0] == 1 && events.m_reasons[0] == NI_TIMEOUT;
    }
    std::printf("LINK_DRAIN kind=%u boundary=%d controls=%u/%u records=%u/%u reason=%d %s\n",
        kind, boundary, static_cast<uint32_t>(events.m_controls.size()), controls,
        static_cast<uint32_t>(events.m_records.size()), records, events.m_reasons[0], passed ? "PASS" : "FAIL");
    subject.m_raw.shutdown();
    subject.m_peers.clear();
    DeadlineRequire(passed, "Link drain delivered after callback crossed fixed cutoff");
}


/** 物理池配置在构造入口与设置入口保持一致，启动失败不得触碰原始宿主 */
static void DeadlineRelayPhysicalPools()
{
    for (uint32_t kind = 0; kind != 4; ++kind)
    {
        NetRelayPoolConfig config;
        LockFreeHashMapPoolConfig* pool = kind == 0 ? &config.m_dataRecords : kind == 1 ? &config.m_controlRecords :
            kind == 2 ? &config.m_dataBytes.m_classes[0] : &config.m_controlBytes.m_classes[0];
        pool->initialCapacity = 2; pool->maximumCapacity = 1;
        NetTransportDeadlineWire wire;
        NetTransportDeadlineEvents events;
        {
        NetDeadlineRelay subject(NetHostPoolConfig(), config);
        DeadlineBindRelay(subject, wire);
        const int32_t started = subject.listen("127.0.0.1", 9500, &events, 1);
        const bool rejected = started == NI_INVALID_ARGUMENT && wire.m_observer == nullptr && !wire.m_live;
        std::printf("RELAY_PHYSICAL_POOL kind=%u listen=%d host_created=%u %s\n",
            kind, started, wire.m_observer != nullptr ? 1U : 0U, rejected ? "PASS" : "FAIL");
        DeadlineRequire(rejected, "invalid physical relay pool published listening host");
        DeadlineRequire(subject.configurePools(NetRelayPoolConfig()) == NI_OK &&
            subject.listen("127.0.0.1", 9500, &events, 1) == NI_OK && wire.m_live,
            "physical relay configuration could not recover before start");
        subject.shutdown();
        }
        DeadlineRequire(wire.m_destroys == 1 && !wire.m_live && events.m_ready == 0, "physical relay startup cleanup");
    }
}


#if defined(_WIN32) && defined(_DEBUG)
// 先核对线程再接触其拥有的故障上下文，其他线程的CRT分配全部放行。
static std::atomic<DWORD> s_linkRollbackOwner(0);
// 借用至钩子恢复；只由已核对的拥有线程读取。
static const NetDeadlineLinkState* s_linkRollbackSubject = nullptr;
// 本场景唯一目标分配字节数以及已拒绝次数。
static size_t s_linkRollbackBytes = 0;
// 当前测试线程已拒绝目标分配的次数，要求精确命中一次。
static uint32_t s_linkRollbackRejected = 0;

/** 仅拒绝正式configure在复制证书之后创建的claims或key缓冲，不依赖TLS随机分配次数
@param [in] operation,pointer,size,block,request,filename,line CRT原始钩子参数
@return FALSE拒绝本线程唯一目标分配，TRUE放行其余请求
*/
static int __cdecl DeadlineLinkAllocationHook(int operation, void* pointer, size_t size, int block,
    long request, const unsigned char* filename, int line)
{
    (void)pointer; (void)request; (void)filename; (void)line;
    if (s_linkRollbackOwner.load(std::memory_order_relaxed) != GetCurrentThreadId() ||
        _BLOCK_TYPE(block) == _CRT_BLOCK || (operation != _HOOK_ALLOC && operation != _HOOK_REALLOC))
    {
        return TRUE;
    }
    if (s_linkRollbackRejected == 0 && size == s_linkRollbackBytes && s_linkRollbackSubject != nullptr &&
        !s_linkRollbackSubject->m_certificate.empty())
    {
        ++s_linkRollbackRejected;
        return FALSE;
    }
    return TRUE;
}
#endif

/** 配置末尾claims及key复制各失败一次，失败不得保留密钥，同实例解除故障可重试
@param [in] node 本测试签发的合法身份，生命周期覆盖全部尝试
*/
static void DeadlineLinkConfigurationRollback(const NetInterfaceLinkOptions& node)
{
#if defined(_WIN32) && defined(_DEBUG)
    const uint8_t claims[] = {1, 2, 3, 4};
    NetInterfaceLinkOptions options = node;
    options.m_claims = claims; options.m_claimsSize = sizeof(claims);
    NetTransportDeadlineEvents events;
    for (uint32_t kind = 0; kind != 2; ++kind)
    {
        NetDeadlineLinkState subject((NetLinkTransportConfig()));
        s_linkRollbackSubject = &subject;
        s_linkRollbackBytes = kind == 0 ? sizeof(claims) : options.m_tls.privateKeySize;
        s_linkRollbackRejected = 0;
        int32_t result = NI_OK;
        {
            NetGatewayCrtHookScope scope;
            s_linkRollbackOwner.store(GetCurrentThreadId(), std::memory_order_relaxed);
            _CrtSetAllocHook(DeadlineLinkAllocationHook);
            result = subject.configure(options, &events);
        }
        s_linkRollbackOwner.store(0, std::memory_order_relaxed);
        s_linkRollbackSubject = nullptr;
        const bool clean = result == NI_NO_MEMORY && s_linkRollbackRejected == 1 && !subject.m_started &&
            subject.m_privateKey.empty();
        std::printf("LINK_CONFIGURATION_ROLLBACK field=%s result=%d rejected=%u private_bytes=%u %s\n",
            kind == 0 ? "claims" : "key", result, s_linkRollbackRejected,
            static_cast<uint32_t>(subject.m_privateKey.size()), clean ? "PASS" : "FAIL");
        DeadlineRequire(clean, "failed Link configuration retained its private key");
        DeadlineRequire(subject.configure(options, &events) == NI_OK && subject.m_started &&
            subject.m_privateKey.size() == options.m_tls.privateKeySize &&
            std::memcmp(subject.m_privateKey.data(), options.m_tls.privateKey, options.m_tls.privateKeySize) == 0,
            "Link configuration retry did not own exact private key");
    }
#else
    (void)node;
    std::puts("LINK_CONFIGURATION_ROLLBACK NOT_EXECUTED requires_Windows_Debug_CRT");
#endif
}

/** 原始宿主poll耗时计入正在进行的真实TLS握手期限
@param [in] boundary -1截止前，0恰好，1之后
*/
static void DeadlineDirectHandshakePoll(int boundary)
{
    NetTransportDeadlineClock::m_now = 1000;
    NetTransportDeadlineWire wire;
    NetTransportDeadlineEvents events;
    {
        NetDeadlineDirect subject;
        DeadlineBindDirect(subject, wire);
        NetInterfaceTlsOptions options = NetInterfaceTlsTestPair::options(false, "localhost");
        options.handshakeTimeoutMs = 100;
        uint64_t peer = 0;
        DeadlineRequire(subject.connect("127.0.0.1", 9500, options, &events, peer) == NI_OK && peer == 1,
            "handshake poll actual dial");
        wire.m_connected(wire.m_observer, peer);
        subject.poll();
        DeadlineRequire(events.m_ready == 0 && events.m_closes == 0 && !wire.m_output.empty(),
            "handshake poll did not begin actual TLS");
        NetTransportDeadlineClock::m_now = 1099;
        wire.m_pollReturnAt = 1100 + boundary;
        subject.poll();
        // 原始关闭同步提交，运输关闭通知在后续宿主事件派发；先锁定本轮判定。
        const bool closedInPoll = wire.m_closes == 1;
        subject.poll();
        const bool passed = closedInPoll == (boundary >= 0) && !wire.m_bad && !events.m_bad && events.m_ready == 0 &&
            (boundary < 0 ? events.m_closes == 0 : events.m_closes == 1 &&
                events.m_reason == NET_INTERFACE_TLS_TIMEOUT && wire.m_closes == 1);
        std::printf("DIRECT_HANDSHAKE_POLL boundary=%d closes=%u reason=%d %s\n",
            boundary, events.m_closes, events.m_reason, passed ? "PASS" : "FAIL");
        subject.shutdown();
        DeadlineRequire(passed, "host poll extended original TLS handshake deadline");
    }
    DeadlineRequire(!wire.m_live && wire.m_destroys == 1, "handshake poll resources");
}


NetDeadlineSenderRaw::NetDeadlineSenderRaw(NetSenderLocalInbox& inbox) : NetSenderLocal(inbox) {}
int32_t NetDeadlineSenderRaw::sendRecord(uint64_t, const NetInterfaceTunnelRecord&) { return NI_LIMIT_EXCEEDED; }
NetDeadlineAuthLink* NetDeadlineAuthLink::m_target = nullptr;
uint64_t NetDeadlineAuthLink::m_afterReady = 0;
NetDeadlineAuthLink::NetDeadlineAuthLink(const NetInterfaceLinkOptions& options, const NetInterfaceLinkPools& pools) :
NetInterfaceLink(options, pools) {}
int32_t NetDeadlineAuthLink::progress(uint64_t now)
{
    const int32_t result = NetInterfaceLink::progress(now);
    if (result == NI_READY && m_target == this)
    {
        NetTransportDeadlineClock::m_now = m_afterReady;
        m_target = nullptr;
    }
    return result;
}

/** 两种实际运输状态使用相同真实TLS/管理认证输入，固定预期不依赖实现内部时间。
@param [in,out] subject 唯一协议执行者，真实原始运输就绪由白盒事件安排
@param [in] node 独立测试节点身份
@param [in] origin 起点0或1000
@param [in] elapsed 真实认证末步完成时的经过毫秒
@return 到期不得交付READY，未到期交付一次
*/
template<class State, class Peer>
static bool DeadlineAuthCompletion(State& subject, const NetInterfaceLinkOptions& node, uint64_t origin, uint32_t elapsed)
{
    NetTransportDeadlineClock::m_now = origin;
    NetTransportDeadlineEvents events;
    NetInterfaceLinkOptions options = node;
    options.m_tls.handshakeTimeoutMs = 100;
    DeadlineRequire(subject.configure(options, &events) == NI_OK, "auth deadline configure");
    NetObjectReference<Peer> peer;
    DeadlineRequire(subject.m_peerPool->create(peer, options, NetInterfaceLinkPools()) == NI_OK, "auth deadline peer");
    Peer* owned = peer.get();
    owned->m_connected = true;
    subject.m_peers.insert(std::make_pair(UINT64_C(1), std::move(peer)));
    NetInterfaceLinkOptions client = {};
    client.m_version = 3; client.m_role = NI_LINK_CLIENT;
    client.m_tls.entropy = NetInterfaceTlsTestPair::strongRandom;
    client.m_tls.handshakeTimeoutMs = 100;
    NetInterfaceLink remote(client);
    NetDeadlineAuthLink::m_target = &owned->m_link;
    NetDeadlineAuthLink::m_afterReady = origin + elapsed;
    try
    {
        for (uint32_t step = 0; step < 512 && NetDeadlineAuthLink::m_target != nullptr; ++step)
        {
            DeadlineRequire(remote.progress(origin) >= 0, "auth deadline remote progress");
            DeadlineLinkTransfer(remote, owned->m_link);
            subject.pump(1, *owned);
            if (!owned->m_closing)
            {
                DeadlineLinkTransfer(owned->m_link, remote);
            }
        }
        const bool passed = NetDeadlineAuthLink::m_target == nullptr &&
            events.m_ready == (elapsed < 100 ? 1U : 0U) && owned->m_closing == (elapsed >= 100) &&
            (elapsed < 100 || owned->m_reason == NI_TIMEOUT);
        NetDeadlineAuthLink::m_target = nullptr;
        subject.m_listener = nullptr;
        subject.m_peers.clear();
        return passed;
    }
    catch (...)
    {
        NetDeadlineAuthLink::m_target = nullptr;
        subject.m_listener = nullptr;
        subject.m_peers.clear();
        throw;
    }
}

/** 实际管理认证最后一步计入总期限，两个运输及两个起点共12场景
@param [in] node 本测试有效的节点认证配置，借用范围覆盖全部场景
*/
static void DeadlineAuthBoundaries(const NetInterfaceLinkOptions& node)
{
    bool passed = true;
    for (uint32_t kind = 0; kind < 2; ++kind)
        for (uint32_t origin = 0; origin < 2; ++origin)
            for (uint32_t elapsed = 99; elapsed <= 101; ++elapsed)
            {
                bool result;
                if (kind == 0)
                {
                    NetDeadlineLinkState subject((NetLinkTransportConfig()));
                    result = DeadlineAuthCompletion<NetDeadlineLinkState, NetDeadlineLinkPeer>(subject, node, origin * 1000, elapsed);
                }
                else
                {
                    NetSenderLocalInbox inbox;
                    NetDeadlineSenderState subject(inbox);
                    result = DeadlineAuthCompletion<NetDeadlineSenderState, NetDeadlineSenderPeer>(subject, node, origin * 1000, elapsed);
                }
                std::printf("AUTH_COMPLETION kind=%u origin=%u elapsed=%u %s\n",
                    kind, origin * 1000, elapsed, result ? "PASS" : "FAIL");
                passed = passed && result;
            }
    DeadlineRequire(passed, "late authenticated readiness");
}


NetDeadlineTlsConnection* NetDeadlineTlsConnection::m_target = nullptr;
uint64_t NetDeadlineTlsConnection::m_afterReady = 0;
NetDeadlineTlsConnection::NetDeadlineTlsConnection(const NetInterfaceTlsOptions& options, uint32_t limit,
    const NetConnectionPoolConfig& pools, const CEncodeDecodeTlsQueueLimits& queues) :
NetInterfaceConnection(options, limit, pools, queues) {}
int32_t NetDeadlineTlsConnection::progress(uint64_t now)
{
    const int32_t result = NetInterfaceConnection::progress(now);
    if (result == NET_INTERFACE_TLS_READY && m_target == this)
    {
        NetTransportDeadlineClock::m_now = m_afterReady;
        m_target = nullptr;
    }
    return result;
}

/** 真实公开直连运输、字节宿主及实际TLS在末步越过原始期限。
@param [in] origin 合法单调起点0或1000
@param [in] elapsed 末步耗时99/100/101
@return 就绪/关闭次数、原始TLS超时原因及资源回收符合预期
*/
static bool DeadlineDirectTlsCompletion(uint64_t origin, uint32_t elapsed)
{
    NetTransportDeadlineClock::m_now = origin;
    NetTransportDeadlineWire wire;
    NetTransportDeadlineEvents events;
    bool passed = false;
    {
        NetDeadlineDirect subject;
        DeadlineBindDirect(subject, wire);
        NetInterfaceTlsOptions options = NetInterfaceTlsTestPair::options(false, "localhost");
        options.handshakeTimeoutMs = 100;
        uint64_t id = 0;
        DeadlineRequire(subject.connect("127.0.0.1", 9500, options, &events, id) == NI_OK && id == 1, "TLS completion dial");
        wire.m_connected(wire.m_observer, id);
        subject.poll();
        NetDeadlineDirectState& state = *(subject.*netTransportDeadlineMember(NetTransportDeadlineDirectTag()));
        DeadlineRequire(state.m_peers.count(id) == 1 && state.m_peers[id]->m_connection, "TLS completion started");
        NetDeadlineTlsConnection::m_target = state.m_peers[id]->m_connection.get();
        NetDeadlineTlsConnection::m_afterReady = origin + elapsed;
        NetInterfaceConnection remote(NetInterfaceTlsTestPair::options(true, "localhost"));
        try
        {
            for (uint32_t step = 0; step < 512 && NetDeadlineTlsConnection::m_target; ++step)
            {
                if (!wire.m_output.empty())
                {
                    uint32_t used = 0;
                    DeadlineRequire(remote.feed(wire.m_output.data(), static_cast<uint32_t>(wire.m_output.size()), used) >= 0,
                        "TLS completion peer input");
                    wire.m_output.erase(wire.m_output.begin(), wire.m_output.begin() + used);
                }
                DeadlineRequire(remote.progress(origin) >= 0, "TLS completion peer progress");
                const uint8_t* bytes = nullptr; uint32_t size = 0;
                DeadlineRequire(remote.peekOutput(bytes, size) >= 0, "TLS completion peer output");
                if (size != 0)
                {
                    size = (std::min)(size, uint32_t(16384));
                    wire.m_data(wire.m_observer, id, bytes, size);
                    DeadlineRequire(remote.consumeOutput(size) >= 0, "TLS completion output consumption");
                }
                subject.poll();
            }
            passed = NetDeadlineTlsConnection::m_target == nullptr;
            NetDeadlineTlsConnection::m_target = nullptr;
            subject.poll();
            const bool expired = elapsed >= 100;
            passed = passed && events.m_ready == (expired ? 0U : 1U) && events.m_closes == (expired ? 1U : 0U) &&
                (!expired || events.m_reason == NET_INTERFACE_TLS_TIMEOUT) && !wire.m_bad && !events.m_bad;
        }
        catch (...) { NetDeadlineTlsConnection::m_target = nullptr; throw; }
        subject.shutdown();
    }
    passed = passed && !wire.m_live && wire.m_destroys == 1 && events.m_closes == 1;
    std::printf("DIRECT_TLS_COMPLETION origin=%llu elapsed=%u %s\n",
        static_cast<unsigned long long>(origin), elapsed, passed ? "PASS" : "FAIL");
    return passed;
}


/** 在未启动的真实宿主适配器前插入正式跨线程桥
@param [in,out] socket 尚未拥有宿主资源的适配器
@param [in,out] provider 原始宿主函数表，寿命覆盖运输销毁
*/
static void DeadlineBindBridge(NetHostSocket& socket, NetHostFunctions& provider)
{
    NetHostFunctions wrapper = provider;
    wrapper.context = &provider;
    wrapper.create = NetWorkHostBridge::create; wrapper.listen = NetWorkHostBridge::listen;
    wrapper.connect = NetWorkHostBridge::connect; wrapper.poll = NetWorkHostBridge::poll;
    wrapper.write = NetWorkHostBridge::write; wrapper.pauseRead = NetWorkHostBridge::pauseRead;
    wrapper.close = NetWorkHostBridge::close; wrapper.shutdown = NetWorkHostBridge::shutdown;
    wrapper.destroy = NetWorkHostBridge::destroy; wrapper.localPort = NetWorkHostBridge::localPort;
    wrapper.peerCount = NetWorkHostBridge::peerCount;
    NetHostSocketState& state = *(socket.*netTransportDeadlineMember(NetTransportDeadlineHostTag()));
    DeadlineRequire(state.m_phase == NET_HOST_IDLE && state.m_instance == nullptr, "bridge binding after start");
    state.m_functions = wrapper;
}

/** 正式中继输出期间同步接纳完整尾部和EOF，负返回与异常都不得提前丢输入
@param [in] fault 1尾部EOF后负返回，2尾部EOF后抛异常，3无EOF抛异常
@param [in] pause true在恢复读取时注入，false在输出时注入
*/
static void DeadlineRelayWriteTail(uint32_t fault, bool pause)
{
    NetTransportDeadlineClock::m_now = 1000;
    NetTransportDeadlineWire wire;
    NetHostFunctions provider = wire.functions();
    NetTransportDeadlineEvents events;
    events.m_acceptRecord = 2;
    {
        NetDeadlineRelay subject;
        DeadlineBindBridge((subject.*netTransportDeadlineMember(NetTransportDeadlineRelayTag()))->m_channel, provider);
        uint64_t peer = 0;
        DeadlineRequire(subject.connect("127.0.0.1", 9500, &events, peer) == NI_OK && peer == 1, "bridge relay dial");
        wire.m_connected(wire.m_observer, peer);
        subject.poll();
        DeadlineRequire(events.m_ready == 1 && events.m_closes == 0, "bridge relay ready");
        DeadlineAppendRecord(1, wire.m_writeTail);
        DeadlineAppendRecord(2, wire.m_writeTail);
        const uint8_t body[] = {1, 83, 0};
        const NetInterfaceTunnelRecord record = {NI_TUNNEL_BYTES, 7, 1, body, sizeof(body)};
        if (pause)
        {
            NetHostSocket& channel = (subject.*netTransportDeadlineMember(NetTransportDeadlineRelayTag()))->m_channel;
            DeadlineRequire(channel.pauseRead(peer, true) == NI_OK, "bridge relay initial read pause");
            wire.m_pauseFault = fault;
            const int32_t resumed = channel.pauseRead(peer, false);
            DeadlineRequire(resumed == (fault == 3 ? NI_INVALID_STATE : NI_OK), "bridge relay raw read resume");
        }
        else
        {
            wire.m_writeFault = fault;
            DeadlineRequire(subject.send(peer, record) == NI_OK, "bridge relay submit");
        }
        for (uint32_t step = 0; step < 16; ++step) { subject.poll(); }
        const bool passed = !wire.m_bad && !events.m_bad && wire.m_writeFault == 0 && wire.m_pauseFault == 0 && wire.m_writes == (pause ? 0U : 1U) &&
            events.m_closes == 1 && events.m_reason == NI_INVALID_STATE &&
            events.m_records.size() == (fault == 3 ? 0U : 2U) && wire.m_closes == (fault == 3 ? 1U : 0U);
        std::printf("BRIDGE_HOST_TAIL relay pause=%u fault=%u records=%u closes=%u %s\n", pause ? 1U : 0U, fault,
            static_cast<uint32_t>(events.m_records.size()), events.m_closes, passed ? "PASS" : "FAIL");
        DeadlineRequire(passed, "bridge relay write failure discarded queued tail or lost terminal");
        subject.shutdown();
    }
    DeadlineRequire(!wire.m_live && wire.m_destroys == 1, "bridge relay final ownership");
}

/** 真实TLS握手和加密正文经过正式桥，write异常不能抢先覆盖原始EOF及诊断
@param [in] fault 1尾部EOF后负返回，2尾部EOF后抛异常，3无EOF抛异常
@param [in] pause true在恢复读取时注入，false在输出时注入
*/
static void DeadlineDirectWriteTail(uint32_t fault, bool pause)
{
    NetTransportDeadlineClock::m_now = 1000;
    NetTransportDeadlineWire wire;
    NetHostFunctions provider = wire.functions();
    NetTransportDrainEvents events;
    events.m_after = 1000;
    {
        NetDeadlineDirect subject;
        DeadlineBindBridge((subject.*netTransportDeadlineMember(NetTransportDeadlineDirectTag()))->m_channel, provider);
        const NetInterfaceTlsOptions options = NetInterfaceTlsTestPair::options(false, "localhost");
        NetInterfaceConnection remote(NetInterfaceTlsTestPair::options(true, "localhost"));
        uint64_t peer = 0;
        DeadlineRequire(subject.connect("127.0.0.1", 9500, options, &events, peer) == NI_OK && peer == 1, "bridge TLS dial");
        wire.m_connected(wire.m_observer, peer);
        for (uint32_t step = 0; step < 512; ++step)
        {
            subject.poll();
            if (!wire.m_output.empty())
            {
                uint32_t used = 0;
                DeadlineRequire(remote.feed(wire.m_output.data(), static_cast<uint32_t>(wire.m_output.size()), used) >= 0,
                    "bridge TLS input");
                wire.m_output.erase(wire.m_output.begin(), wire.m_output.begin() + used);
            }
            DeadlineRequire(remote.progress(1000) >= 0, "bridge TLS progress");
            const uint8_t* bytes = nullptr; uint32_t size = 0;
            DeadlineRequire(remote.peekOutput(bytes, size) >= 0, "bridge TLS output");
            if (size != 0)
            {
                size = (std::min)(size, uint32_t(16384));
                wire.m_data(wire.m_observer, peer, bytes, size);
                DeadlineRequire(remote.consumeOutput(size) == NI_OK, "bridge TLS consume");
            }
            if (events.m_ready == 1 && remote.status() == NET_INTERFACE_TLS_READY && size == 0 && wire.m_output.empty()) { break; }
        }
        DeadlineRequire(events.m_ready == 1 && remote.status() == NET_INTERFACE_TLS_READY && events.m_closes == 0,
            "bridge actual TLS handshake incomplete");
        const uint8_t body = 0x52;
        NetInterfaceFrame frame = {};
        frame.m_kind = NI_REQUEST; frame.m_productId = 101; frame.m_messageType = 7;
        frame.m_payload = &body; frame.m_payloadSize = 1;
        for (uint64_t request = 1; request <= 2; ++request)
        {
            frame.m_requestId = request;
            DeadlineRequire(remote.send(frame) == NI_OK, "bridge TLS tail send");
        }
        for (uint32_t step = 0; step < 32; ++step)
        {
            DeadlineRequire(remote.progress(1000) >= 0, "bridge TLS tail progress");
            const uint8_t* bytes = nullptr; uint32_t size = 0;
            DeadlineRequire(remote.peekOutput(bytes, size) >= 0, "bridge TLS tail output");
            if (size == 0) { break; }
            wire.m_writeTail.insert(wire.m_writeTail.end(), bytes, bytes + size);
            DeadlineRequire(remote.consumeOutput(size) == NI_OK, "bridge TLS tail consumption");
        }
        DeadlineRequire(!wire.m_writeTail.empty() && remote.outputState() == NI_OK, "bridge missing encrypted tail");
        const uint32_t writes = wire.m_writes;
        if (pause)
        {
            NetHostSocket& channel = (subject.*netTransportDeadlineMember(NetTransportDeadlineDirectTag()))->m_channel;
            DeadlineRequire(channel.pauseRead(peer, true) == NI_OK, "bridge TLS initial read pause");
            wire.m_pauseFault = fault;
            const int32_t resumed = channel.pauseRead(peer, false);
            DeadlineRequire(resumed == (fault == 3 ? NI_INVALID_STATE : NI_OK), "bridge TLS raw read resume");
        }
        else
        {
            wire.m_writeFault = fault;
            DeadlineRequire(subject.send(peer, frame) == NI_OK, "bridge TLS reverse submit");
        }
        for (uint32_t step = 0; step < 16; ++step) { subject.poll(); }
        const bool passed = !wire.m_bad && !events.m_bad && wire.m_writeFault == 0 && wire.m_pauseFault == 0 && wire.m_writes == writes + (pause ? 0U : 1U) &&
            events.m_closedByPeer[0] == 1 && events.m_reasons[0] == NI_INVALID_STATE &&
            events.m_framesByPeer[0] == (fault == 3 ? 0U : 2U) &&
            (fault == 3 || events.m_details[0] == -83) && wire.m_closes == (fault == 3 ? 1U : 0U);
        std::printf("BRIDGE_HOST_TAIL direct pause=%u fault=%u frames=%u closes=%u detail=%d %s\n", pause ? 1U : 0U, fault,
            events.m_framesByPeer[0], events.m_closedByPeer[0], events.m_details[0], passed ? "PASS" : "FAIL");
        DeadlineRequire(passed, "bridge TLS write failure discarded queued tail or changed original diagnostic");
        subject.shutdown();
    }
    DeadlineRequire(!wire.m_live && wire.m_destroys == 1, "bridge TLS final ownership");
}

void NetTransportDeadlineTest::run()
{
    uint32_t failures = 0;
    for (uint32_t operation = 0; operation < 2; ++operation)
    {
        for (uint32_t fault = 1; fault <= 3; ++fault)
        {
            try { DeadlineRelayWriteTail(fault, operation != 0); }
            catch (const std::exception& error) { ++failures; std::fprintf(stderr, "BRIDGE_RELAY_TAIL pause=%u fault=%u FAIL %s\n", operation, fault, error.what()); }
            try { DeadlineDirectWriteTail(fault, operation != 0); }
            catch (const std::exception& error) { ++failures; std::fprintf(stderr, "BRIDGE_DIRECT_TAIL pause=%u fault=%u FAIL %s\n", operation, fault, error.what()); }
        }
    }
    for (uint32_t origin = 0; origin < 2; ++origin)
        for (uint32_t elapsed = 99; elapsed <= 101; ++elapsed)
            if (!DeadlineDirectTlsCompletion(origin * 1000, elapsed))
            {
                ++failures;
            }
    for (int boundary = -1; boundary <= 1; ++boundary)
    {
        DeadlineScenario(0, 100000, boundary, nullptr, failures);
        DeadlineScenario(1, 100000, boundary, nullptr, failures);
        DeadlineScenario(2, 0, boundary, nullptr, failures);
        DeadlineScenario(2, 100000, boundary, nullptr, failures);
    }
    for (int boundary = -1; boundary <= 1; ++boundary)
    {
        try { DeadlineDirectHandshakePoll(boundary); }
        catch (const std::exception& error) { ++failures; std::fprintf(stderr, "HANDSHAKE_POLL FAIL %s\n", error.what()); }
    }
    NetTransportDeadlineIdentity identity;
    const NetInterfaceLinkOptions node = identity.options();
    try { DeadlineAuthBoundaries(node); }
    catch (const std::exception& error) { ++failures; std::fprintf(stderr, "AUTH_COMPLETION FAIL %s\n", error.what()); }
    DeadlinePeerPoolStartup(node);
    try { DeadlineLinkConfigurationRollback(node); }
    catch (const std::exception& error) { ++failures; std::fprintf(stderr, "LINK_ROLLBACK FAIL %s\n", error.what()); }
    try { DeadlineRelayPhysicalPools(); }
    catch (const std::exception& error) { ++failures; std::fprintf(stderr, "RELAY_POOL_STARTUP FAIL %s\n", error.what()); }
    for (int boundary = -1; boundary <= 1; ++boundary)
    {
        DeadlineScenario(3, 100000, boundary, &node, failures);
        DeadlineScenario(4, 100000, boundary, &node, failures);
    }

    for (int boundary = -1; boundary <= 1; ++boundary)
    {
        for (uint32_t kind = 0; kind < 6; ++kind)
        {
            try
            {
                if (kind < 2)
                {
                    DeadlineDirectDrain(kind != 0, boundary);
                }
                else
                {
                    DeadlineLinkDrain(node, kind - 2, boundary);
                }
            }
            catch (const std::exception& error)
            {
                ++failures;
                std::fprintf(stderr, "TRANSPORT_DRAIN kind=%u boundary=%d FAIL %s\n", kind, boundary, error.what());
            }
        }
    }
    for (int boundary = 0; boundary <= 1; ++boundary)
    {
        for (uint32_t raw = 0; raw < 2; ++raw)
        {
            try { DeadlineRelayBackpressure(1000, boundary, raw == 0 ? NI_OK : NI_INVALID_STATE); }
            catch (const std::exception& error)
            {
                ++failures;
                std::fprintf(stderr, "RELAY_FIRST_TERMINAL raw=%u boundary=%d FAIL %s\n", raw, boundary, error.what());
            }
        }
    }
    for (int boundary = -1; boundary <= 1; ++boundary)
    {
        for (uint32_t ready = 0; ready < 2; ++ready)
        {
            try { DeadlineDirectDrain(ready != 0, boundary, NI_INVALID_STATE); }
            catch (const std::exception& error)
            {
                ++failures;
                std::fprintf(stderr, "DIRECT_FIRST_TERMINAL ready=%u boundary=%d FAIL %s\n", ready, boundary, error.what());
            }
        }
    }
    if (failures != 0)
    {
        throw std::runtime_error("transport deadline failed scenarios=" + std::to_string(failures));
    }
    std::puts("TRANSPORT_DEADLINES_PASS startup=6 relay=6 link=6 zeroClock=3 newerHead=4");
}
#endif