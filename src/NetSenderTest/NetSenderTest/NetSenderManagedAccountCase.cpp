#include "NetSenderManagedAccountCase.h"
#include <chrono>
#include <thread>

template struct NetServiceTestMember<NetSenderAccountReceivedAt, &NetSenderServiceManaged::m_internalReceive>;
template struct NetServiceTestMember<NetSenderAccountGeneration, &NetSenderServiceManaged::m_generation>;
template struct NetServiceTestMember<NetSenderAccountEndpoint, &NetSenderServiceManaged::m_internalEndpoint>;
template struct NetServiceTestMember<NetSenderAccountPingTime, &NetSenderServiceManaged::m_pingAt>;
template struct NetServiceTestMember<NetSenderAccountPingId, &NetSenderServiceManaged::m_ping>;
template struct NetServiceTestMember<NetSenderAccountLimit, &NetSenderServiceManaged::m_limit>;
template struct NetServiceTestMember<NetSenderAccountWaiting, &NetSenderServiceManaged::m_waitingPong>;
template struct NetServiceTestMember<NetSenderAccountPump, &NetSenderServiceManaged::pumpInternal>;
template struct NetServiceTestMember<NetSenderAccountChannel, &NetGatewayClientChannel::m_state>;
template struct NetServiceTestMember<NetSenderAccountCompact, &NetInterfaceConnection::m_compact>;
template struct NetServiceTestMember<NetSenderAccountCompression, &NetInterfaceConnection::m_compressionTypes>;
template struct NetServiceTestMember<NetSenderRegistrationLocal, &NetSenderLocal::m_state>;
template struct NetServiceTestMember<NetSenderRegistrationFrame, &NetSenderService::onLocalFrame>;

NetSenderLocalState& NetSenderManagedAccountCase::localState(NetSenderLocal& local)
{
    return *(local.*netServiceTestMember(NetSenderRegistrationLocal()));
}

NetSenderRegistrationObserver::NetSenderRegistrationObserver()
: m_endpoint(0)
{

}

void NetSenderRegistrationObserver::onLocalReady(uint64_t, int32_t)
{
}

bool NetSenderRegistrationObserver::onLocalFrame(uint64_t, const NetInterfaceFrame&)
{
    return false;
}

void NetSenderRegistrationObserver::onLocalClosed(uint64_t, int32_t)
{
}

void NetSenderRegistrationObserver::onServiceReady(uint64_t endpoint)
{
    m_endpoint = endpoint;
}

bool NetSenderRegistrationObserver::onServiceFrame(const NetInterfaceFrame&, const NetInterfaceOrigin&)
{
    return false;
}

void NetSenderRegistrationObserver::onServiceClosed(int32_t)
{
}

NetSenderAccountTestTransport::NetSenderAccountTestTransport()
: account(0), client(nullptr)
{
}

int32_t NetSenderAccountTestTransport::configure(void* context, NetGatewayClientChannel& channel)
{
    NetSenderAccountTestTransport& transport = *static_cast<NetSenderAccountTestTransport*>(context);
    transport.client = channel.*netServiceTestMember(NetSenderAccountChannel());
    transport.client->m_transport = &transport.account;
    return NI_OK;
}

void NetSenderManagedAccountCase::check(bool condition, const char* message)
{
    if (!condition) { throw std::runtime_error(message); }
}

void NetSenderManagedAccountCase::registration()
{
    for (unsigned scenario = 0; scenario != 3; ++scenario)
    {
        NetSenderRegistrationObserver listener;
        NetSenderLocalInbox inbox;
        NetSenderService service(inbox);
        NetSenderServiceState& state = *(service.*netServiceTestMember(NetServiceTestServiceState()));
        NetSenderLocalState& local = localState(state.m_local);
        local.m_listener = &listener;
        NetObjectReference<NetSenderLocalPeer> peer;
        check(local.preparePeers(1) == NI_OK && local.m_peerPool->create(peer) == NI_OK, "direct registration peer");
        local.m_peers.insert(std::make_pair(UINT64_C(1), std::move(peer)));
        state.m_product = 7;
        state.m_peer = 1;
        state.m_listener = &listener;
        state.m_deadline = NetInterface::monotonicMilliseconds() + (scenario == 1 ? 0 : 60000);
        NetInterfaceFrame reply = {};
        reply.m_kind = NI_HELLO_REPLY;
        reply.m_messageType = scenario == 2 ? 4 : 3;
        reply.m_productId = 7;
        reply.m_requestId = 19;
        check((service.*netServiceTestMember(NetSenderRegistrationFrame()))(1, reply), "direct registration frame rejected");
        const NetSenderLocalPeer& record = *local.m_peers.begin()->second;
        if (scenario == 0)
        {
            check(listener.m_endpoint == 19 && service.endpoint() == 19 && record.m_phase == NET_LOCAL_ACTIVE,
                "direct registration timely reply");
        }
        else
        {
            check(listener.m_endpoint == 0 && service.endpoint() == 0 && record.m_phase == NET_LOCAL_CLOSED &&
                record.m_reason == (scenario == 1 ? NI_TIMEOUT : NI_PROTOCOL_ERROR), "direct registration terminal reason");
        }
    }
    std::puts("SERVICE_DIRECT_REGISTER ready=19 expired=-9 malformed=-2 PASS");
}

void NetSenderManagedAccountCase::exercise(bool expiredEvent)
{
    NetSenderAccountTestTransport transport;
    NetInterfaceConnection& server = *transport.account.m_server;
    NetSenderLocalInbox inbox;
    NetSenderServiceConfig config;
    config.m_dependencyCapabilities = 31;
    config.m_heartbeatMs = 1000;
    config.m_idleMs = 10000;
    // 刚开机时先等到能表示整段空闲期，随后再建立连接，回拨测试字段不会跨过时钟原点。
    uint64_t epoch = NetInterface::monotonicMilliseconds();
    while (epoch < config.m_idleMs)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(config.m_idleMs - epoch));
        epoch = NetInterface::monotonicMilliseconds();
    }
    config.m_context = &transport;
    config.m_configureDependency = NetSenderAccountTestTransport::configure;
    const std::vector<uint32_t> compression(1, 700);
    NetSenderServiceManaged managed(inbox, config, compression);
    managed.*netServiceTestMember(NetServiceTestManagedProduct()) = 101;
    managed.*netServiceTestMember(NetSenderAccountGeneration()) = 1;
    managed.*netServiceTestMember(NetSenderAccountLimit()) = 32;
    const auto pump = [&]() { (managed.*netServiceTestMember(NetSenderAccountPump()))(); };
    NetSenderServiceQueue& queue = managed.*netServiceTestMember(NetServiceTestManagedQueue());
    uint64_t& endpoint = managed.*netServiceTestMember(NetSenderAccountEndpoint());
    NetInterfaceOrigin origin = {};
    origin.m_endpoint = 41;
    origin.m_platform = 1;
    origin.m_device[0] = 7;
    const uint32_t fields[4] = {1, 31, 32, 4096};
    uint64_t clientEndpoint = 0;
    check((managed.*netServiceTestMember(NetServiceTestManagedAdd()))(7, NI_LINK_CLIENT, origin, fields, clientEndpoint) == NI_OK,
        "account register client");
    NetInterfaceHandshakeOptions options = {};
    options.m_server = 1;
    options.m_capabilities = 31;
    options.m_maxRequests = 32;
    options.m_maxChunk = 4096;
    options.m_timeoutMs = 5000;
    options.m_nonce[0] = 1;
    NetInterfaceHandshake hello(options, NetInterface::monotonicMilliseconds());
    NetInterfaceFrame frame = {};
    const auto receive = [&]() {
        for (uint32_t step = 0; step < 1000 && server.peek(frame) != NI_READY; ++step) { pump(); }
        return server.peek(frame) == NI_READY;
    };
    check(receive() && frame.m_kind == NI_HELLO && hello.accept(frame, NetInterface::monotonicMilliseconds()) == NI_NEED_MORE,
        "account receive actual HELLO");
    check(server.consume() == NI_OK && hello.peekOutput(frame) == NI_READY && server.send(frame) == NI_OK &&
        hello.consumeOutput() == NI_READY, "account enqueue HELLO_REPLY");
    check(server.configureCompression(compression.data(), 1, true) == NI_OK, "account server compression");
    server.configureCompact(true);
    const uint8_t payload = 73;
    uint8_t event[25] = {}, wrapped[80] = {};
    uint32_t size = 0;
    frame = NetInterfaceFrame();
    frame.m_kind = NI_EVENT;
    frame.m_productId = 101;
    frame.m_requestId = 1;
    frame.m_messageType = 701;
    frame.m_payload = wrapped;
    check(NetInterfaceEvent::encode(origin.m_endpoint, 0, &payload, 1, event, sizeof(event), size) == NI_OK &&
        NetInterfaceService::wrap(origin, event, size, wrapped, sizeof(wrapped), frame.m_payloadSize) == NI_OK &&
        server.send(frame) == NI_OK, "account enqueue compact event after HELLO_REPLY");
    const NetInterfaceFrame routedEvent = frame;
    for (uint32_t step = 0; step < 1000 && queue.size(1) == 0; ++step) { pump(); }
    check(endpoint != 0 && transport.client && transport.client->m_connection, "account route registration");
    NetInterfaceConnection& client = *transport.client->m_connection;
    check(client.*netServiceTestMember(NetSenderAccountCompact()) &&
        client.*netServiceTestMember(NetSenderAccountCompression()) == compression, "account negotiated client codecs");
    const NetSenderServiceManagedFrame* item = queue.get(queue.first(1));
    std::vector<uint8_t> scratch;
    check(queue.size(1) == 1 && item && item->m_endpoint == clientEndpoint &&
        item->view(NetInterface::monotonicMilliseconds(), frame, scratch) == NI_READY &&
        frame.m_messageType == 701 && frame.m_payloadSize == 1 && frame.m_payload[0] == payload, "account forwarded event");
    NetExecution execution;
    NetExecutionScope scope(execution);
    if (expiredEvent)
    {
        const uint64_t at = NetInterface::monotonicMilliseconds();
        managed.*netServiceTestMember(NetSenderAccountReceivedAt()) = at - (config.m_idleMs - 500);
        managed.*netServiceTestMember(NetSenderAccountPingTime()) = at;
        execution.begin();
        pump();
        const uint32_t wait = execution.remainingWaitMs(60000);
        check(wait > 0 && wait <= 500, "account receive idle wait");
        managed.*netServiceTestMember(NetSenderAccountReceivedAt()) = NetInterface::monotonicMilliseconds() - config.m_idleMs;
        check(transport.client->m_listener->onFrame(1, routedEvent) && endpoint == 0 &&
            transport.client->m_reason == NI_TIMEOUT && queue.size(1) == 1, "account accepted event after idle deadline");
        std::puts("SERVICE_ACCOUNT_IDLE_EVENT reason=-9 queued_events=1 PASS");
        return;
    }
    uint64_t& pingAt = managed.*netServiceTestMember(NetSenderAccountPingTime());
    const uint64_t& pingId = managed.*netServiceTestMember(NetSenderAccountPingId());
    const bool& waiting = managed.*netServiceTestMember(NetSenderAccountWaiting());
    const uint64_t registered = endpoint;
    pingAt = NetInterface::monotonicMilliseconds();
    execution.begin();
    pump();
    const uint32_t heartbeatWait = execution.remainingWaitMs(60000);
    check(heartbeatWait > 0 && heartbeatWait <= config.m_heartbeatMs && !waiting, "account next heartbeat wait");
    pingAt = NetInterface::monotonicMilliseconds() - config.m_heartbeatMs;
    check(receive() && frame.m_kind == NI_PING && frame.m_requestId == 1 && waiting, "account first PING");
    NetInterfaceFrame pong = {};
    check(NetInterfaceRpc::control(frame, pong) >= 0 && server.consume() == NI_OK, "account create matching PONG");
    pingAt = NetInterface::monotonicMilliseconds() - config.m_heartbeatMs - 1;
    pump();
    check(pingId == 1 && waiting && endpoint == registered && server.send(pong) == NI_OK, "account replaced pending PING");
    for (uint32_t step = 0; waiting && step < 1000; ++step) { pump(); }
    check(!waiting && endpoint == registered && pingId == 1, "account late matching PONG");
    pingAt = NetInterface::monotonicMilliseconds() - config.m_heartbeatMs;
    check(receive() && frame.m_kind == NI_PING && frame.m_requestId == 2 && waiting, "account next PING");
    pingAt = NetInterface::monotonicMilliseconds() - (config.m_idleMs - 500);
    execution.begin();
    pump();
    const uint32_t pongWait = execution.remainingWaitMs(60000);
    check(pongWait > 0 && pongWait <= 500 && waiting, "account unanswered PING wait");
    pingAt = NetInterface::monotonicMilliseconds() - config.m_idleMs;
    execution.begin();
    pump();
    check(endpoint == 0 && transport.client->m_reason == NI_TIMEOUT && execution.remainingWaitMs(60000) == 0,
        "account unanswered PING expired before deferred cleanup");
    execution.begin();
    pump();
    const uint32_t retryWait = execution.remainingWaitMs(60000);
    check(retryWait > 0 && retryWait <= config.m_retryInitialMs, "account reconnect wait");
    std::puts("SERVICE_MANAGED_ACCOUNT capabilities=31 event=701 pong=1 next_ping=2 idle_reason=-9 PASS");
}

void NetSenderManagedAccountCase::run()
{
    registration();
    exercise(false);
    exercise(true);
}