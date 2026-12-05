#include "NetSenderServiceWhiteBoxCases.h"
#include "NetSenderTlsDeadlineCase.h"
#include "NetServiceRegistrationHeapScope.h"
#include <ctime>

template struct NetServiceTestMember<SenderManagedReason, &NetSenderServiceManaged::m_reason>;
template struct NetServiceTestMember<SenderManagedGateway, &NetSenderServiceManaged::m_gateway>;
template struct NetServiceTestMember<SenderManagedDependency, &NetSenderServiceManaged::m_internalChannel>;
template struct NetServiceTestMember<SenderManagedChannelState, &NetGatewayClientChannel::m_state>;
template struct NetServiceTestMember<SenderManagedEndpoint, &NetSenderServiceManaged::m_internalEndpoint>;
template struct NetServiceTestMember<SenderManagedGeneration, &NetSenderServiceManaged::m_generation>;

template struct NetServiceTestMember<SenderWireLinkState, &NetSenderLink::m_state>;
template struct NetServiceTestMember<SenderWireGatewayControl, &NetSenderServiceGateway::onLinkControl>;
template struct NetServiceTestMember<SenderOutgoingServerTls, &NetInterfaceConnection::m_tls>;

NetSenderLinkState& NetSenderServiceWhiteBoxCases::linkState(NetSenderLink& link)
{
    return *(link.*netServiceTestMember(SenderWireLinkState()));
}

bool NetSenderServiceWhiteBoxCases::acceptProxyFrame(NetSenderServiceProxy& proxy, const NetInterfaceFrame& frame,
    const NetInterfaceOrigin& origin, bool immediate)
{
    NetExecution execution;
    NetSenderExecutionScope scope(execution);
    execution.begin();
    return proxy.accept(frame, origin) && execution.remainingWaitMs(100) == (immediate ? 0U : 100U);
}

bool NetSenderServiceWhiteBoxCases::rejectedLinkStart(int32_t pid, NetInterfaceLinkOptions options)
{
    NetSenderLocalInbox inbox;
    NetSenderLinkAuditListener listener;
    NetSenderLink link(inbox);
    NetSenderLinkState& state = linkState(link);
    listener.m_state = &state;
    options.m_tls.entropyContext = &state;
    // 在真实原始运输申请代次时注入无效的协议推进预算，连接前的配置校验保持有效。
    options.m_tls.entropy = [](void* context, uint8_t* bytes, uint32_t size) -> int32_t {
        NetSenderLinkState& linkState = *static_cast<NetSenderLinkState*>(context);
        if (NetSenderManagedAccountCase::localState(linkState.m_raw).m_started)
        {
            linkState.m_linkPools->m_controlStepBudget = 0;
        }
        return CSystem::secureRandomBytesCallback(nullptr, bytes, size);
    };
    uint64_t peer = UINT64_MAX;
    const int32_t result = link.connect(pid, options, &listener, peer);
    link.shutdown();
    link.poll();
    return result == NI_INVALID_ARGUMENT && !peer && !state.m_linkPools->m_controlStepBudget &&
        state.m_peers.empty() && !state.m_raw.peerCount() && !listener.m_ready && !listener.m_closed;
}

SenderLinkInputProbe::SenderLinkInputProbe(bool rejectFirst)
: m_controlAttempts(0), m_recordAttempts(0), m_order(0), m_controlDelayMs(0), m_rejectFirst(rejectFirst)
{

}

bool SenderLinkInputProbe::onLinkControl(uint64_t peer, const NetInterfaceFrame& frame)
{
    ++m_controlAttempts;
    if (m_controlDelayMs) { CSystem::Sleep(m_controlDelayMs); }
    if (m_rejectFirst && m_controlAttempts == 1) { return false; }
    m_order = m_order * 10 + 2;
    return NetSenderLinkAuditListener::onLinkControl(peer, frame);
}

bool SenderLinkInputProbe::onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& record)
{
    ++m_recordAttempts;
    if (m_rejectFirst && m_recordAttempts == 1) { return false; }
    m_order = m_order * 10 + 1;
    return NetSenderLinkAuditListener::onLinkRecord(peer, record);
}

bool NetSenderServiceWhiteBoxCases::outboundReady(NetSenderLinkState& state, uint64_t id)
{
    NetObjectReference<NetSenderLinkPeer> peer;
    if (state.m_peerPool->create(peer, state.m_options, *state.m_linkPools) != NI_OK ||
        !state.m_peers.insert(std::make_pair(id, std::move(peer))).second) { return false; }
    state.onRawLocalReady(id, 0);
    return state.m_peers.find(id)->second->m_connected;
}

bool NetSenderServiceWhiteBoxCases::linkInput(NetInterfaceLinkTestIdentity& identity, SenderLinkInputScenario scenario)
{
    const auto failure = [scenario](int line) {
        std::fprintf(stderr, "Sender link input scenario=%u failed at line %d\n", static_cast<unsigned>(scenario), line);
        return false;
    };
    const bool backpressure = scenario == SenderLinkTwoRefusals || scenario == SenderLinkControlExpired ||
        scenario == SenderLinkRecordExpired;
    const bool checkPong = scenario == SenderLinkTimelyPong || scenario == SenderLinkLatePong;
    const bool split = scenario == SenderLinkSplitControl;
    const bool heartbeat = scenario == SenderLinkHeartbeatControl || scenario == SenderLinkHeartbeatOnly;
    const bool controlFrame = scenario != SenderLinkHeartbeatOnly;
    NetSenderLocalInbox inbox;
    SenderLinkInputProbe listener(backpressure);
    NetSenderLinkState state(inbox);
    if (!backpressure) { state.m_linkPools->m_controlStepBudget = 1; }
    if (checkPong)
    {
        state.m_linkPools->m_pingIntervalMs = 30;
        state.m_linkPools->m_pongTimeoutMs = 300;
        listener.m_controlDelayMs = scenario == SenderLinkLatePong ? 350 : 0;
    }
    listener.m_state = &state;
    if (state.configure(identity.options(false), &listener) != NI_OK) { return failure(__LINE__); }
    if (!outboundReady(state, 1) || state.m_peers.size() != 1) { return failure(__LINE__); }
    NetSenderLinkPeer& peer = *state.m_peers.begin()->second;
    NetInterfaceLink& client = peer.m_link;
    NetInterfaceLink server(identity.options(true));
    const uint64_t now = NetInterface::monotonicMilliseconds();
    for (unsigned step = 0; step < 10000 && (client.status() != NI_READY || server.status() != NI_READY); ++step)
    {
        if (client.progress(now) < 0 || server.progress(now) < 0 ||
            NetInterfaceLinkTestPair::move(client, server) < 0 || NetInterfaceLinkTestPair::move(server, client) < 0)
        {
            return failure(__LINE__);
        }
    }
    if (client.status() != NI_READY || server.status() != NI_READY) { return failure(__LINE__); }
    const uint8_t bytes[] = {9, 7, 5, 3};
    NetInterfaceFrame control = {0, 0, 991, NI_EVENT, sizeof(bytes), bytes};
    if (checkPong)
    {
        CSystem::Sleep(40);
        const uint64_t pingAt = NetInterface::monotonicMilliseconds();
        // 先排用户控制帧，再让真实服务端解出 PING 并将匹配的 PONG 排在用户帧之后。
        if (server.sendControl(control) != NI_OK || client.progress(pingAt) != NI_READY)
        {
            return failure(__LINE__);
        }
        for (unsigned step = 0; step < 16; ++step)
        {
            if (NetInterfaceLinkTestPair::move(client, server) < 0 || server.progress(pingAt) < 0 ||
                NetInterfaceLinkTestPair::move(server, client) < 0) { return failure(__LINE__); }
        }
        state.pump(1, peer);
        const bool expired = peer.m_closing && peer.m_reason == NI_TIMEOUT;
        // 按时的 PONG 已释放旧编号；推进超过其原截止仍须保持就绪。
        const bool passed = listener.m_valid && listener.m_controls == 1 &&
            (scenario == SenderLinkLatePong ? expired : !peer.m_closing && client.progress(pingAt + 301) == NI_READY);
        std::printf("SENDER_LINK_PONG delayed=%u controls=%u reason=%d %s\n",
            listener.m_controlDelayMs, listener.m_controls, peer.m_reason, passed ? "PASS" : "FAIL");
        return passed;
    }
    NetInterfaceTunnelRecord data = {};
    data.m_kind = NI_TUNNEL_BYTES;
    data.m_channel = 1;
    data.m_product = 7;
    data.m_size = sizeof(bytes);
    data.m_data = bytes;
    // 独立推进发送端单调时钟，令真实协议产生 PING，无需让测试进程睡到心跳期限。
    if ((heartbeat && server.progress(now + 60000) < 0) || (controlFrame && server.sendControl(control) != NI_OK) ||
        server.sendRecord(data) != NI_OK) { return failure(__LINE__); }
    std::vector<uint8_t> ciphertext;
    NetInterfaceTunnelRecord wire = {};
    // 运输允许把连续管理密文放入同一个 CONTROL。只合并真实 TLS 字节并保留业务记录的位置。
    while (server.peekOutput(wire) == NI_READY && wire.m_kind == NI_TUNNEL_CONTROL)
    {
        if (wire.m_size == 0 || wire.m_size > NET_INTERFACE_TUNNEL_PAYLOAD_LIMIT - ciphertext.size()) { return failure(__LINE__); }
        ciphertext.insert(ciphertext.end(), wire.m_data, wire.m_data + wire.m_size);
        if (server.consumeOutput() != NI_OK) { return failure(__LINE__); }
    }
    if (wire.m_kind != NI_TUNNEL_BYTES || ciphertext.size() < 4) { return failure(__LINE__); }
    NetInterfaceTunnelRecord fragment = {};
    fragment.m_kind = NI_TUNNEL_CONTROL;
    fragment.m_data = ciphertext.data();
    fragment.m_size = split ? 3 : static_cast<uint32_t>(ciphertext.size());
    if (!state.onRawLocalRecord(1, fragment) || !state.onRawLocalRecord(1, wire) ||
        server.consumeOutput() != NI_OK || server.outputState() != NI_OK) { return failure(__LINE__); }
    if (split)
    {
        fragment.m_data += fragment.m_size;
        fragment.m_size = static_cast<uint32_t>(ciphertext.size()) - fragment.m_size;
        if (state.onRawLocalRecord(1, fragment)) { return failure(__LINE__); }
        for (unsigned step = 0; step < 16 && !listener.m_records && !peer.m_closing; ++step) { state.pump(1, peer); }
        if (listener.m_order != 1 || peer.m_closing || !state.onRawLocalRecord(1, fragment)) { return failure(__LINE__); }
    }
    state.onRawLocalClosed(1, NI_OK);
    if (!backpressure)
    {
        for (unsigned step = 0; step < 16 && !peer.m_closing; ++step) { state.pump(1, peer); }
        state.collectClosed();
        const unsigned expected = split ? 12 : controlFrame ? 21 : 1;
        if (!listener.m_valid || listener.m_ready != 1 || listener.m_closed != 1 || listener.m_reason != NI_TRUNCATED ||
            listener.m_controls != (controlFrame ? 1U : 0U) || listener.m_records != 1 || listener.m_order != expected)
        {
            std::fprintf(stderr, "link input scenario=%u callbacks=%u expected=%u closes=%u reason=%d\n",
                static_cast<unsigned>(scenario), listener.m_order, expected, listener.m_closed, listener.m_reason);
            return failure(__LINE__);
        }
        return true;
    }
    if (scenario == SenderLinkControlExpired) { state.m_backpressureMs = 1; }
    state.pump(1, peer);
    if (listener.m_controlAttempts != 1 || listener.m_recordAttempts || !peer.m_inputDeadline || peer.m_closing)
    {
        return failure(__LINE__);
    }
    if (scenario == SenderLinkControlExpired || scenario == SenderLinkRecordExpired)
    {
        if (scenario == SenderLinkRecordExpired)
        {
            state.m_backpressureMs = 1;
            state.pump(1, peer);
            if (listener.m_controls != 1 || listener.m_recordAttempts != 1 || listener.m_records) { return failure(__LINE__); }
        }
        CSystem::Sleep(32);
        state.pump(1, peer);
        state.collectClosed();
        const bool control = scenario == SenderLinkControlExpired;
        const bool good = listener.m_controlAttempts == (control ? 1U : 2U) &&
            listener.m_recordAttempts == (control ? 0U : 1U) && listener.m_records == 0 &&
            listener.m_closed == 1 && listener.m_reason == NI_TIMEOUT;
        std::printf("SENDER_LINK_REFUSAL control=%u attempts=%u,%u delivered=%u reason=%d %s\n",
            control ? 1U : 0U, listener.m_controlAttempts, listener.m_recordAttempts, listener.m_records,
            listener.m_reason, good ? "PASS" : "FAIL");
        return good;
    }
    // 仅缩短已由真实拒收产生的截止时间。两次 pump 可处于同一时钟刻度，断言不依赖线程睡眠。
    const uint64_t resumed = NetInterface::monotonicMilliseconds();
    peer.m_inputDeadline = resumed + 1000;
    state.pump(1, peer);
    if (listener.m_controlAttempts != 2 || listener.m_controls != 1 || listener.m_recordAttempts != 1 ||
        listener.m_records || peer.m_closing || peer.m_inputDeadline < resumed + state.m_backpressureMs)
    {
        std::fprintf(stderr, "link second refusal inherited first timer, controls=%u records=%u\n",
            listener.m_controlAttempts, listener.m_recordAttempts);
        return failure(__LINE__);
    }
    state.pump(1, peer);
    return listener.m_valid && listener.m_ready == 1 && listener.m_recordAttempts == 2 &&
        listener.m_records == 1 && listener.m_controls == 1;
}

SenderQueueRefusalListener::SenderQueueRefusalListener()
: m_attempts(0), m_accept(false), m_marker(0)
{

}

bool SenderQueueRefusalListener::onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin&)
{
    ++m_attempts;
    NetInterfaceRpcView rpc = {};
    if (m_accept && frame.m_kind == NI_REQUEST && NetInterfaceRpc::parse(frame, rpc) == NI_OK && rpc.m_size == 1)
    {
        m_marker = rpc.m_data[0];
    }
    return m_accept;
}

bool NetSenderServiceWhiteBoxCases::queueRefusal(unsigned lane, bool expired, bool direct)
{
    NetSenderLocalInbox inbox;
    NetGatewayChannelTestTransport wire;
    SenderQueueRefusalListener listener;
    NetSenderInboundGatewayCase gatewayListener;
    NetSenderServiceConfig config;
    config.m_backpressureMs = expired ? 1 : 5000;
    NetSenderServiceManaged service(inbox, config);
    service.*netServiceTestMember(NetServiceTestManagedListener()) = &listener;
    service.*netServiceTestMember(NetServiceTestManagedProduct()) = 101;
    NetEndpointRouter& router = service.*netServiceTestMember(NetServiceTestManagedRouter());
    NetSenderServiceQueue& queue = service.*netServiceTestMember(NetServiceTestManagedQueue());
    const auto pump = [&]() { (service.*netServiceTestMember(NetServiceTestManagedPump()))(lane); };
    NetInterfaceOrigin origin = {};
    origin.m_endpoint = 41;
    origin.m_platform = 1;
    origin.m_device[0] = 7;
    const uint32_t fields[4] = {1, 31, 32, 4096};
    uint64_t endpoint = 0;
    if (router.addHandler(101, 32, service.*netServiceTestMember(NetServiceTestManagedHandler())) != NI_OK ||
        (service.*netServiceTestMember(NetServiceTestManagedAdd()))(7, NI_LINK_CLIENT, origin, fields, endpoint) != NI_OK) { return false; }
    uint8_t body[32] = {};
    NetInterfaceFrame frame = {101, 19, 701, NI_REQUEST, 0, body};
    if (lane == 0 && direct)
    {
        frame.m_kind = NI_EVENT;
        frame.m_payloadSize = 1;
        if ((service.*netServiceTestMember(NetServiceTestManagedPush()))(0, endpoint, frame, origin) != NI_OK) { return false; }
        pump();
        if (listener.m_attempts != 1 || queue.size(0) != 1) { return false; }
        if (expired) { CSystem::Sleep(32); }
        listener.m_accept = true;
        pump();
        return listener.m_attempts == (expired ? 1U : 2U) && queue.size(0) == 0 &&
            service.*netServiceTestMember(SenderManagedReason()) == (expired ? NI_TIMEOUT : NI_OK);
    }
    if (lane == 0)
    {
        if (NetInterfaceRpc::encode(NI_REQUEST, 5000, 0, nullptr, 0, body, sizeof(body), frame.m_payloadSize) != NI_OK ||
            router.receiveClient(endpoint, frame) != NI_OK) { return false; }
        router.poll();
        if (queue.size(0) != 1) { return false; }
        pump();
        if (listener.m_attempts != 1 || queue.size(0) != 1) { return false; }
        if (expired)
        {
            // 后到的同源请求第一次被选择时应获得自己的交付机会。
            const uint8_t marker = 73;
            frame.m_requestId = 20;
            if (NetInterfaceRpc::encode(NI_REQUEST, 5000, 0, &marker, 1, body, sizeof(body), frame.m_payloadSize) != NI_OK ||
                router.receiveClient(endpoint, frame) != NI_OK) { return false; }
            router.poll();
            if (queue.size(0) != 2) { return false; }
            CSystem::Sleep(32);
        }
        listener.m_accept = true;
        pump();
        if (expired) { pump(); }
        router.poll();
        if (!expired) { return listener.m_attempts == 2 && queue.size(0) == 0 && queue.size(1) == 0; }
        const NetSenderServiceManagedFrame* reply = queue.get(queue.first(1));
        NetInterfaceRpcView rpc = {};
        std::vector<uint8_t> scratch;
        return listener.m_attempts == 2 && listener.m_marker == 73 && queue.size(0) == 0 && queue.size(1) == 1 && reply &&
            reply->view(NetInterface::monotonicMilliseconds(), frame, scratch) == NI_READY &&
            frame.m_kind == NI_RESPONSE && frame.m_requestId == 19 &&
            NetInterfaceRpc::parse(frame, rpc) == NI_OK && rpc.m_value == NI_RPC_BUSY;
    }
    NetConnectionPoolConfig pools;
    pools.m_controlRecords.initialCapacity = pools.m_controlRecords.maximumCapacity = 1;
    const NetInterfaceTlsOptions tls = NetInterfaceTlsTestPair::options(true, "localhost");
    NetInterfaceConnection other(NetInterfaceTlsTestPair::options(false, "localhost"));
    NetSenderServiceGatewayClient* gatewayClient = nullptr;
    NetGatewayClientChannelState* dependency = nullptr;
    NetInterfaceConnection* connection = nullptr;
    if (lane == 1)
    {
        NetSenderServiceGateway& gateway = service.*netServiceTestMember(SenderManagedGateway());
        NetSenderServiceGatewayState& state = *(gateway.*netServiceTestMember(NetServiceTestGatewayState()));
        NetObjectReference<NetSenderServiceGatewayClient> client;
        if (state.m_clientPool->create(client, tls, static_cast<uint32_t>(NI_LINK_CLIENT), pools, state.m_tlsLimits) != NI_OK) { return false; }
        gatewayClient = client.get();
        gatewayClient->m_ready = true;
        state.m_clients.insert(std::make_pair(UINT64_C(7), std::move(client)));
        state.m_listener = &gatewayListener;
        state.m_phase = NET_SERVICE_READY;
        state.m_product = 101;
        connection = &gatewayClient->m_connection;
    }
    else
    {
        std::unique_ptr<NetGatewayClientChannel>& client = service.*netServiceTestMember(SenderManagedDependency());
        client.reset(new NetGatewayClientChannel(0, &wire));
        dependency = (*client).*netServiceTestMember(SenderManagedChannelState());
        dependency->m_connection.reset(new NetInterfaceConnection(tls, 65536, pools));
        dependency->m_phase = NET_GATEWAY_CLIENT_ACTIVE;
        service.*netServiceTestMember(SenderManagedEndpoint()) = endpoint;
        connection = dependency->m_connection.get();
    }
    for (unsigned step = 0; step < 1000 && (connection->status() != NET_INTERFACE_TLS_READY || other.status() != NET_INTERFACE_TLS_READY); ++step)
    {
        const uint64_t now = NetInterface::monotonicMilliseconds();
        if (connection->progress(now) < 0 || other.progress(now) < 0 ||
            !NetSenderTlsDeadlineCase::moveCiphertext(*connection, other) || !NetSenderTlsDeadlineCase::moveCiphertext(other, *connection)) { return false; }
    }
    frame.m_kind = NI_EVENT;
    frame.m_payloadSize = 1;
    if (connection->send(frame) != NI_OK || connection->send(frame) != NI_LIMIT_EXCEEDED ||
        (service.*netServiceTestMember(NetServiceTestManagedPush()))(lane, endpoint, frame, origin) != NI_OK) { return false; }
    if (direct) { queue.get(queue.first(lane))->m_channel = 7; }
    pump();
    if (queue.size(lane) != 1 || connection->progress(NetInterface::monotonicMilliseconds()) < 0) { return false; }
    // 移走第一帧并确认单槽已重新可用。被拒项仍在受管队列中。
    if (connection->send(frame) != NI_OK || connection->progress(NetInterface::monotonicMilliseconds()) < 0) { return false; }
    if (expired) { CSystem::Sleep(32); }
    pump();
    const bool closed = gatewayClient ? gatewayClient->m_closing : dependency->m_phase == NET_GATEWAY_CLIENT_CLOSING;
    const int32_t reason = gatewayClient ? gatewayClient->m_reason : dependency->m_reason;
    return queue.size(lane) == 0 && closed == expired && reason == (expired ? NI_TIMEOUT : NI_OK);
}

/** 用真实文件授权和有限记录池检查撤销失败、原地重试及通知顺序。
@param [in] product 零为有跨通道广播的通用服务
@return 文件表与转发队列共同提交时为真
*/
static bool SenderRevokeCapacity(uint32_t product)
{
    NetSenderLocalInbox inbox;
    NetSenderService facade(inbox);
    NetSenderServiceState& state = *(facade.*netServiceTestMember(NetServiceTestServiceState()));
    state.m_managed.reset(new NetSenderServiceManaged(inbox));
    NetSenderServiceManaged& managed = *state.m_managed;
    managed.*netServiceTestMember(SenderManagedGeneration()) = 1;
    state.m_product = managed.*netServiceTestMember(NetServiceTestManagedProduct()) = product;
    NetEndpointRouter& router = managed.*netServiceTestMember(NetServiceTestManagedRouter());
    NetSenderServiceQueue& queue = managed.*netServiceTestMember(NetServiceTestManagedQueue());
    LockFreeHashMapPoolConfig records = NetSenderServiceQueue::defaultRecords();
    records.initialCapacity = records.maximumCapacity = product == 0 ? 3 : 2;
    uint64_t& handler = managed.*netServiceTestMember(NetServiceTestManagedHandler());
    uint64_t client = 0;
    NetInterfaceOrigin origin = {};
    origin.m_endpoint = 41;
    origin.m_platform = origin.m_device[0] = 1;
    const uint32_t fields[] = {1, 7, 32, 4096};
    if (managed.configureQueuePools(NetBufferPoolConfig(), records) != NI_OK ||
        router.addHandler(product, 32, handler) != NI_OK ||
        (managed.*netServiceTestMember(NetServiceTestManagedAdd()))(7, NI_LINK_SERVICE, origin, fields, client) != NI_OK)
    {
        return false;
    }
    uint8_t payload[16 + NET_INTERFACE_FILE_INFO_SIZE] = {};
    NetInterfaceFrame frame = {101, 1, NI_FILE_OPEN_UPLOAD, NI_REQUEST, 0, payload};
    if (NetInterfaceRpc::encode(NI_REQUEST, 60000, 0, nullptr, 0, payload, sizeof(payload), frame.m_payloadSize) != NI_OK ||
        router.receiveClient(client, frame) != NI_OK || queue.size(0) != 1) { return false; }
    frame.m_requestId = queue.get(queue.first(0))->m_frame.m_requestId;
    queue.clear();
    NetInterfaceFileInfo info = {};
    info.direction = 1;
    info.state = NI_FILE_TRANSFERRING;
    info.chunk = 1024;
    info.window = 2;
    info.total = 4096;
    info.stream = 83;
    info.expiresUtc = static_cast<uint64_t>(std::time(nullptr)) + 1200;
    info.transfer[0] = info.token[0] = info.scope[0] = 1;
    uint8_t metadata[NET_INTERFACE_FILE_INFO_SIZE] = {};
    frame.m_kind = NI_RESPONSE;
    if (NetInterfaceFile::encodeInfo(info, metadata, sizeof(metadata)) != NI_OK ||
        NetInterfaceRpc::encode(NI_RESPONSE, NI_RPC_SUCCESS, 0, metadata, sizeof(metadata), payload,
            sizeof(payload), frame.m_payloadSize) != NI_OK || facade.send(frame) != NI_OK || queue.size(1) != 1) { return false; }
    // 保留已接纳的 OPEN 回复占用一个槽。失败后它应当仍在原位置，原文件授权也可完整重试。
    const uint32_t original = queue.first(1);
    NetExecution execution;
    NetExecutionScope scope(execution);
    const auto revoke = [&]() { execution.begin(); return facade.sendEvent(0, 101, NI_FILE_REVOKE_SCOPE, info.scope, sizeof(info.scope), true); };
    const int32_t result = revoke();
    std::printf("SENDER_SCOPE_CAPACITY product=%u result=%d endpoint=%llu queued=%u\n", product, result,
        static_cast<unsigned long long>(facade.endpoint()), queue.size());
    if (result != NI_LIMIT_EXCEEDED || facade.endpoint() == 0 || queue.size() != 1 || queue.first(1) != original) { return false; }
    queue.release(original);
    if (revoke() != NI_OK || execution.remainingWaitMs(100) != 0 || queue.size(0) != 1 || queue.size(1) != (product == 0 ? 2U : 1U)) { return false; }
    const NetSenderServiceManagedFrame& local = *queue.get(queue.first(0));
    const NetSenderServiceManagedFrame& remote = *queue.get(queue.first(1));
    if (local.m_frame.m_messageType != NI_FILE_CANCEL || local.m_frame.m_requestId != info.stream ||
        remote.m_frame.m_messageType != NI_FILE_CANCEL || remote.m_endpoint != client ||
        (product == 0 && (queue.get(queue.last(1))->m_channel != 7 ||
        queue.get(queue.last(1))->m_frame.m_messageType != NI_FILE_REVOKE_SCOPE))) { return false; }
    queue.clear();
    return revoke() == NI_OK && queue.size() == (product == 0 ? 1U : 0U);
}

bool NetSenderServiceWhiteBoxCases::scopeRevocation()
{
    const bool genericRevoke = SenderRevokeCapacity(0);
    const bool productRevoke = SenderRevokeCapacity(101);
    return genericRevoke && productRevoke;
}

bool NetSenderServiceWhiteBoxCases::managementWire(NetInterfaceLinkTestIdentity& identity)
{
    const bool controlExpired = linkInput(identity, SenderLinkControlExpired);
    const bool recordExpired = linkInput(identity, SenderLinkRecordExpired);
    bool queuesPassed = true;
    for (unsigned lane = 0; lane != 3; ++lane)
    {
        for (unsigned mode = 0; mode < (lane == 2 ? 2U : 4U); ++mode)
        {
            const bool good = queueRefusal(lane, (mode & 1) != 0, mode >= 2);
            std::printf("SENDER_MANAGED_REFUSAL lane=%u expired=%u direct=%u %s\n",
                lane, mode & 1, mode >= 2 ? 1U : 0U, good ? "PASS" : "FAIL");
            queuesPassed = good && queuesPassed;
        }
    }
    if (!queuesPassed || !controlExpired || !recordExpired || !linkInput(identity, SenderLinkTwoRefusals)) { return false; }
    std::puts("SENDER_LINK_BACKPRESSURE first_control=1 second_record=1 independent_timer=1 PASS");
    if (!linkInput(identity, SenderLinkHeartbeatControl) || !linkInput(identity, SenderLinkHeartbeatOnly) ||
        !linkInput(identity, SenderLinkSplitControl) || !linkInput(identity, SenderLinkTimelyPong) ||
        !linkInput(identity, SenderLinkLatePong)) { return false; }
    std::puts("SENDER_LINK_CONTROL_BUDGET steps=1 heartbeat_control=21 heartbeat_only=1 split_control=12 PASS");
    NetSenderInboundGatewayCase::run(identity);
    NetSenderLocalInbox inbox;
    NetSenderLinkAuditListener linkListener;
    NetSenderServiceGateway gateway(inbox);
    NetSenderServiceGatewayState& state = *(gateway.*netServiceTestMember(NetServiceTestGatewayState()));
    NetSenderServiceGatewayTest listener(state);
    state.m_listener = &listener;
    const auto stop = [](NetSenderServiceGateway* service) { service->shutdown(); };
    std::unique_ptr<NetSenderServiceGateway, decltype(stop)> guard(&gateway, stop);
    NetSenderLinkState& link = *(state.m_link.*netServiceTestMember(SenderWireLinkState()));
    linkListener.m_state = &link;
    if (link.configure(identity.options(false), &linkListener) != NI_OK) { return false; }
    state.m_peer = 1;
    if (!outboundReady(link, state.m_peer) || link.m_peers.size() != 1) { return false; }
    NetInterfaceLink& sender = link.m_peers.begin()->second->m_link;
    const NetInterfaceLinkOptions node = identity.options(true);
    NetInterfaceLink remote(node);
    const uint64_t now = NetInterface::monotonicMilliseconds();
    const auto transfer = [&]() {
        return sender.progress(now) >= 0 && remote.progress(now) >= 0 &&
            NetInterfaceLinkTestPair::move(sender, remote) >= 0 && NetInterfaceLinkTestPair::move(remote, sender) >= 0;
    };
    for (uint32_t i = 0; i < 10000 && (sender.status() != NI_READY || remote.status() != NI_READY); ++i)
    {
        if (!transfer()) { return false; }
    }
    if (sender.status() != NI_READY || remote.status() != NI_READY) { return false; }
    state.m_phase = NET_SERVICE_READY;
    const uint64_t channel = UINT64_C(0x8102030405060708);
    const std::string channelBytes("\x08\x07\x06\x05\x04\x03\x02\x81", 8);
    NetObjectReference<NetSenderServiceGatewayClient> client;
    if (state.m_clientPool->create(client, node.m_tls, NI_LINK_CLIENT) != NI_OK ||
        client->m_connection.status() < 0 || client->m_credit.sent(0x1234) != NI_OK) { return false; }
    state.m_clients.insert(std::make_pair(channel, std::move(client)));
    listener.m_expectedClients = 1;
    listener.m_expectedChannels[0] = channel;
    ProtoMessage credit;
    credit.setKeyValue(NI_GATEWAY_CHANNEL, Variant(channelBytes, Variant::UINT64, true));
    credit.setKeyValue(NI_GATEWAY_CREDIT_BYTES, Variant(std::string("\x34\x12\x00\x00", 4), Variant::INT32, true));
    const std::string encoded = credit.toString();
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_EVENT;
    frame.m_messageType = NI_GATEWAY_CREDIT;
    frame.m_payload = reinterpret_cast<const uint8_t*>(encoded.data());
    frame.m_payloadSize = static_cast<uint32_t>(encoded.size());
    const NetInterfaceCredit& window = state.m_clients.begin()->second->m_credit;
    if (window.available() != window.capacity() - 0x1234 ||
        !(gateway.*netServiceTestMember(SenderWireGatewayControl()))(state.m_peer, frame) ||
        !gateway.ready() || window.available() != window.capacity()) { return false; }
    NetExecution execution;
    NetSenderExecutionScope scope(execution);
    execution.begin();
    gateway.close(channel, NI_TIMEOUT);
    if (execution.remainingWaitMs(100) != 0) { return false; }
    execution.begin();
    gateway.close(channel, NI_CANCELLED);
    gateway.close(0, NI_CANCELLED);
    if (execution.remainingWaitMs(100) != 100) { return false; }
    state.collectClosed(now);
    if (!listener.allClientsClosed() || listener.m_bad || !state.m_clients.empty()) { return false; }
    for (uint32_t i = 0; i < 10000 && remote.peekControl(frame) != NI_READY; ++i)
    {
        if (!transfer()) { return false; }
    }
    ProtoMessage closed;
    Variant id, reason;
    return remote.peekControl(frame) == NI_READY && frame.m_kind == NI_EVENT && frame.m_messageType == NI_GATEWAY_CHANNEL_CLOSE &&
        closed.from(std::string(reinterpret_cast<const char*>(frame.m_payload), frame.m_payloadSize)) &&
        closed.getKeyValue(NI_GATEWAY_CHANNEL, id) && id.type() == Variant::UINT64 && id.size() == 8 &&
        std::memcmp(id.data(), channelBytes.data(), 8) == 0 &&
        closed.getKeyValue(NI_GATEWAY_REASON, reason) && reason.type() == Variant::INT32 && reason.size() == 4 &&
        std::memcmp(reason.data(), "\xf7\xff\xff\xff", 4) == 0;
}

bool NetSenderServiceWhiteBoxCases::linkClosedBeforeReady(const NetInterfaceLinkOptions& options)
{
    NetSenderLocalInbox inbox;
    NetSenderLinkAuditListener listener;
    NetSenderLinkState state(inbox);
    listener.m_state = &state;
    if (state.configure(options, &listener) != NI_OK)
    {
        return false;
    }
    const uint64_t peer = 1;
    const size_t occupied = state.m_peerPool->statistics().occupied;
    NetObjectReference<NetSenderLinkPeer> entry;
    if (state.m_peerPool->create(entry, state.m_options, *state.m_linkPools) != NI_OK ||
        entry->m_link.status() < 0 || entry->m_connected || entry->m_announced || entry->m_closing || entry->m_closed)
    {
        return false;
    }
    state.m_peers.insert(std::make_pair(peer, std::move(entry)));
    if (state.m_peerPool->statistics().occupied != occupied + 1)
    {
        return false;
    }
    state.onRawLocalClosed(peer, NI_TIMEOUT);
    state.onRawLocalClosed(peer, NI_CANCELLED);
    if (listener.m_closed != 0 || state.m_peers.size() != 1)
    {
        return false;
    }
    state.collectClosed();
    state.collectClosed();
    return state.m_peers.empty() && state.m_peerPool->statistics().occupied == occupied && listener.m_valid &&
        listener.m_closed == 1 && listener.m_closedPeer == peer && listener.m_reason == NI_TIMEOUT &&
        listener.m_ready == 0 && listener.m_records == 0 && listener.m_controls == 0;
}

bool NetSenderServiceWhiteBoxCases::queueBudget(NetSenderServiceQueueTest& listener, bool& allowFirst, const uint32_t& healthy,
        const std::vector<uint8_t>& seen)
{
    NetSenderLocalInbox inbox;
    NetSenderServiceConfig config;
    config.m_queueBudget = 1;
    config.m_backpressureMs = 10000;
    NetSenderServiceManaged service(inbox, config);
    service.*netServiceTestMember(NetServiceTestManagedListener()) = &listener;
    NetInterfaceOrigin origin = {};
    origin.m_platform = 1;
    origin.m_device[0] = 7;
    uint8_t bytes[17] = {};
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_REQUEST;
    frame.m_productId = 101;
    frame.m_messageType = 700;
    frame.m_payload = bytes;
    for (uint8_t index = 0; index != 3; ++index)
    {
        origin.m_endpoint = index == 2 ? 42 : 41;
        frame.m_requestId = index + 1;
        if (NetInterfaceRpc::encode(NI_REQUEST, 5000, 0, &index, 1, bytes, sizeof(bytes), frame.m_payloadSize) != NI_OK ||
            (service.*netServiceTestMember(NetServiceTestManagedPush()))(0, 1, frame, origin) != NI_OK)
        {
            return false;
        }
    }
    NetExecution execution;
    NetExecutionScope scope(execution);
    const auto pump = [&]() {
        execution.begin();
        (service.*netServiceTestMember(NetServiceTestManagedPump()))(0);
        return execution.remainingWaitMs(60000);
    };
    NetSenderServiceQueue& queue = service.*netServiceTestMember(NetServiceTestManagedQueue());
    if (pump() != 0 || healthy || !seen.empty() || queue.size() != 3) { return false; }
    const uint32_t waitAfterHealthy = pump();
    if (!waitAfterHealthy || waitAfterHealthy > config.m_backpressureMs) { return false; }
    if (healthy != 1 || !seen.empty() || queue.size() != 2) { return false; }
    const uint32_t waitWhileBlocked = pump();
    if (!waitWhileBlocked || waitWhileBlocked > config.m_backpressureMs) { return false; }
    if (healthy != 1 || !seen.empty() || queue.size() != 2) { return false; }
    allowFirst = true;
    if (pump() != 0) { return false; }
    if (seen.size() != 1 || seen[0] != 0 || queue.size() != 1) { return false; }
    if (pump() != 60000) { return false; }
    return seen.size() == 2 && seen[1] == 1 && healthy == 1 && queue.size() == 0 && queue.bytes() == 0;
}

bool NetSenderServiceWhiteBoxCases::outgoingTlsClose(const uint8_t (&wire)[4], bool authenticatedClose, int32_t expected)
{
    NetGatewayReceiveTest receiver;
    NetGatewayClientChannel channel(101, &receiver);
    receiver.m_channel = &channel;
    NetInterfaceTlsOptions options = {};
    options.entropy = NetInterfaceTlsTestPair::strongRandom;
    options.handshakeTimeoutMs = 5000;
    uint64_t peer = 0;
    if (channel.connect("local", 1, options, &receiver, peer) != NI_OK) { return false; }
    for (uint32_t step = 0; !receiver.m_ready && step < 1000; ++step)
    {
        if (!channel.poll()) { return false; }
    }
    if (receiver.m_ready != 1 || !receiver.m_listener) { return false; }

    NetSenderLocalInbox inbox;
    NetSenderServiceGateway gateway(inbox);
    NetSenderServiceOutgoingTest::prepare(gateway);
    // 与握手夹具的管理代次 7 一致，向相同的网关监听者交付剩余字节及 CLOSE。
    (gateway.*netServiceTestMember(NetServiceTestGatewayState()))->m_highestOutgoing = 6;
    NetSenderServiceOutgoingTransport outgoing(gateway);
    NetInterfaceLinkOptions management = {};
    management.m_version = 3;
    management.m_role = NI_LINK_CLIENT;
    if (outgoing.connect("local", 1, management, receiver.m_listener, peer) != NI_OK || peer != 7) { return false; }
    outgoing.*netServiceTestMember(NetServiceTestOutgoingPhase()) = NET_SERVICE_OUTGOING_OPEN;
    outgoing.*netServiceTestMember(NetServiceTestOutgoingProduct()) = 101;
    NetInterfaceConnection& server = *receiver.m_server;
    NetInterfaceFrame prefix = {101, 1, 77, NI_DATA, 6, reinterpret_cast<const uint8_t*>("123456")};
    if (server.send(prefix) != NI_OK || server.progress(NetSenderSubmission::now()) < 0) { return false; }
    if (authenticatedClose && (server.*netServiceTestMember(SenderOutgoingServerTls())).close() != NET_INTERFACE_TLS_OK)
    {
        return false;
    }
    NetInterfaceTunnelRecord record = {};
    record.m_kind = NI_TUNNEL_BYTES;
    record.m_product = 101;
    record.m_channel = peer;
    for (;;)
    {
        if (server.peekOutput(record.m_data, record.m_size) < 0) { return false; }
        if (record.m_size == 0) { break; }
        if (!(outgoing.*netServiceTestMember(NetServiceTestOutgoingRecord()))(record) ||
            server.consumeOutput(record.m_size) != NI_OK) { return false; }
    }
    record.m_kind = NI_TUNNEL_CLOSE;
    record.m_data = wire;
    record.m_size = sizeof(wire);
    if (receiver.m_received || receiver.m_closed || !(outgoing.*netServiceTestMember(NetServiceTestOutgoingRecord()))(record))
    {
        return false;
    }
    for (uint32_t step = 0; !receiver.m_closed && step < 1000; ++step) { channel.poll(); }
    const bool stopped = !channel.poll();
    if (!stopped || receiver.m_received != 1 || receiver.m_callbacks != 1 || receiver.m_closed != 1 || receiver.m_reason != expected)
    {
        std::fprintf(stderr, "outgoing TLS notify=%d frames=%u closes=%u reason=%d expected=%d\n",
            static_cast<int>(authenticatedClose), receiver.m_received, receiver.m_closed, receiver.m_reason, expected);
        return false;
    }
    return true;
}


#if defined(_WIN32) && defined(_DEBUG)
/** 拒绝实际默认输出池构造分配，原始IPC两种启动方向必须在占用收件箱前报告失败
@return 实际故障被触发、失败保持停用且重新配置后监听成功
*/
static bool DefaultRawOutputPoolFailure()
{
    uint32_t allocations = 0;
    {
        NetSenderLocalInbox inbox;
        std::unique_ptr<NetSenderLocal> local;
        NetServiceRegistrationHeapScope heap(-1);
        local.reset(new NetSenderLocal(inbox));
        allocations = heap.attempts();
    }
    for (uint32_t mode = 0; mode != 2; ++mode)
    {
        bool exercised = false;
        for (uint32_t budget = 0; budget < allocations; ++budget)
        {
            NetSenderLocalInbox inbox;
            NetSenderLinkState observer(inbox);
            std::unique_ptr<NetSenderLocal> local;
            {
                NetServiceRegistrationHeapScope heap(static_cast<int32_t>(budget), true);
                try { local.reset(new NetSenderLocal(inbox)); }
                catch (const std::bad_alloc&) {}
            }
            if (!local) { continue; }
            NetSenderLocalState& state = NetSenderManagedAccountCase::localState(*local);
            const int32_t failed = state.m_outputPool->status();
            if (failed == NI_OK) { continue; }
            // client方向进入connectRaw共用的启动函数，不创建外部PID连接。
            const int32_t result = mode == 0 ?
                local->listenRaw(CSystem::secureRandomBytesCallback, nullptr, &observer) :
                state.configureRaw(CSystem::secureRandomBytesCallback, nullptr, &observer, false, 1);
            const bool rejected = result == failed && !state.m_started && state.m_rawListener == nullptr && state.m_peers.empty();
            std::printf("RAW_DEFAULT_OUTPUT_POOL mode=%u allocation=%u pool=%d started=%d %s\n",
                mode, budget, failed, result, rejected ? "PASS" : "FAIL");
            if (!rejected) { return false; }
            if (local->configureOutputPool(NetBufferPoolConfig()) != NI_OK ||
                local->listenRaw(CSystem::secureRandomBytesCallback, nullptr, &observer) != NI_OK)
            {
                return false;
            }
            local->shutdown();
            exercised = true;
            break;
        }
        if (!exercised) { return false; }
    }
    return true;
}
#endif

bool NetSenderServiceWhiteBoxCases::defaultLinkPoolFailure(const NetInterfaceLinkOptions& options)
{
#if defined(_WIN32) && defined(_DEBUG)
    if (!DefaultRawOutputPoolFailure()) { return false; }
    uint32_t allocations = 0;
    {
        NetSenderLocalInbox inbox;
        std::unique_ptr<NetSenderLink> link;
        {
            NetServiceRegistrationHeapScope heap(-1);
            link.reset(new NetSenderLink(inbox));
            allocations = heap.attempts();
        }
    }
    for (uint32_t budget = 0; budget < allocations; ++budget)
    {
        NetSenderLocalInbox inbox;
        std::unique_ptr<NetSenderLink> link;
        {
            NetServiceRegistrationHeapScope heap(static_cast<int32_t>(budget), true);
            try { link.reset(new NetSenderLink(inbox)); }
            catch (const std::bad_alloc&) { }
        }
        if (!link) { continue; }
        NetSenderLinkState& state = linkState(*link);
        const int32_t failed = state.m_peerPool->status();
        if (failed == NI_OK) { continue; }
        NetSenderLinkAuditListener listener;
        listener.m_state = &state;
        const int32_t result = link->listen(options, &listener);
        const bool rejected = result == failed && !state.m_started &&
            !NetSenderManagedAccountCase::localState(state.m_raw).m_started &&
            state.m_peers.empty() && listener.m_ready == 0;
        std::printf("SENDER_DEFAULT_POOL budget=%u allocations=%u pool=%d listen=%d rejected=%u\n",
            budget, allocations, failed, result, rejected ? 1U : 0U);
        if (!rejected) { return false; }
        LockFreeHashMapPoolConfig recovered;
        if (link->configurePeerPool(recovered) != NI_OK || link->listen(options, &listener) != NI_OK)
        {
            return false;
        }
        link->shutdown();
        return true;
    }
    std::fprintf(stderr, "default link pool fault was not exercised allocations=%u\n", allocations);
    return false;
#else
    (void)options;
    std::puts("SENDER_DEFAULT_POOL_FAULT NOT_EXECUTED requires_Windows_Debug_CRT");
    return true;
#endif
}