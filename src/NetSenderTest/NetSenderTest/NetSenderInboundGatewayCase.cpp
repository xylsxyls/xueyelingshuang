#include "NetSenderInboundGatewayCase.h"
#include "NetServiceRegistrationHeapScope.h"
#include <chrono>
#include <thread>

template struct NetServiceTestMember<SenderInboundControl, &NetSenderServiceGateway::onLinkControl>;
template struct NetServiceTestMember<SenderInboundRecord, &NetSenderServiceGateway::onLinkRecord>;
template struct NetServiceTestMember<SenderInboundEnd, &NetSenderServiceGateway::onLinkClosed>;
template struct NetServiceTestMember<SenderInboundTls, &NetInterfaceConnection::m_tls>;

NetSenderInboundGatewayCase::NetSenderInboundGatewayCase()
: m_frames(0), m_closed(0), m_reason(NI_OK), m_tries(0), m_serviceClosed(0), m_serviceReady(0), m_serviceReason(NI_OK), m_refuse(false), m_refusalTime(nullptr), m_bad(false),
    m_holdUntil(0), m_entered(0), m_readyChannel(0), m_clockPassed(true), m_delayGrowth(false)
{
}

void NetSenderInboundGatewayCase::onGatewayServiceReady()
{
    ++m_serviceReady;
}

void NetSenderInboundGatewayCase::onGatewayClientReady(uint64_t channel, uint32_t, const NetInterfaceOrigin&)
{
    m_readyChannel = channel;
}

void NetSenderInboundGatewayCase::waitForDeadline()
{
    m_entered = NetInterface::monotonicMilliseconds();
    while (NetInterface::monotonicMilliseconds() < m_holdUntil) { std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
}

bool NetSenderInboundGatewayCase::onGatewayClientFrame(uint64_t, uint32_t, const NetInterfaceFrame& frame, const NetInterfaceOrigin&)
{
    ++m_tries;
    if (m_holdUntil && !m_delayGrowth && m_tries == 1) { waitForDeadline(); }
    if (m_refuse)
    {
        if (m_refusalTime)
        {
            const uint64_t entered = NetInterface::monotonicMilliseconds();
            do
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            while (NetInterface::monotonicMilliseconds() == entered);
            *m_refusalTime = NetInterface::monotonicMilliseconds();
        }
        return false;
    }
    m_bad = m_bad || m_closed != 0 || frame.m_kind != NI_EVENT || frame.m_messageType != 701 ||
        frame.m_requestId != m_frames + 1 || frame.m_payloadSize != 1 || frame.m_payload[0] != 0xa5;
    ++m_frames;
    return true;
}

void NetSenderInboundGatewayCase::onGatewayClientClosed(uint64_t, int32_t reason)
{
    ++m_closed; m_reason = reason;
}

void NetSenderInboundGatewayCase::onGatewayServiceClosed(int32_t reason)
{
    ++m_serviceClosed; m_serviceReason = reason;
}

void NetSenderInboundGatewayCase::run(NetInterfaceLinkTestIdentity& identity)
{
    const int32_t responses[] = {NI_OK, NI_NOT_FOUND, NI_READY, NI_PROTOCOL_ERROR};
    for (auto response : responses)
    {
        checkRegistration(response, false);
        checkRegistration(response, true);
    }
    checkRegistration(NI_PROTOCOL_ERROR, false, true);
    checkRegistration(NI_PROTOCOL_ERROR, true, true);
#if defined(_WIN32) && defined(_DEBUG)
    checkRegistration(NI_OK, false, false, true);
    checkRegistration(NI_NOT_FOUND, false, false, true);
    checkRegistration(NI_PROTOCOL_ERROR, false, true, true);
#endif
#if defined(_WIN32) && defined(_DEBUG)
    for (SenderInboundScenario test : {SenderInboundScenario::LateReadyIdle, SenderInboundScenario::LateReadyHandshake})
    {
        NetSenderInboundGatewayCase listener;
        listener.exercise(identity, test);
        check(listener.m_clockPassed, "ready publication deadline");
    }
#endif
    const SenderInboundScenario cases[] = { SenderInboundScenario::Oversized, SenderInboundScenario::Truncated, SenderInboundScenario::Blocked, SenderInboundScenario::LateRecord, SenderInboundScenario::PeerFailure, SenderInboundScenario::PeerFailureBlocked, SenderInboundScenario::Authenticated,
        SenderInboundScenario::HalfFrame, SenderInboundScenario::ManagementEnd, SenderInboundScenario::ExplicitShutdown, SenderInboundScenario::LateDelivery, SenderInboundScenario::BudgetGap, SenderInboundScenario::ByteBudgetGap, SenderInboundScenario::RefusalRecovery, SenderInboundScenario::RefusalClock, SenderInboundScenario::EmptyInput,
        SenderInboundScenario::TimelyReply, SenderInboundScenario::LateReply, SenderInboundScenario::LateTls, SenderInboundScenario::LateReplySubmission,
        SenderInboundScenario::LateBatchEvent, SenderInboundScenario::DrainingBatchEvent, SenderInboundScenario::TlsRecordTail };
    bool clocks = true;
    for (auto test : cases)
    {
        NetSenderInboundGatewayCase listener;
        listener.exercise(identity, test);
        clocks = listener.m_clockPassed && clocks;
    }
    check(clocks, "gateway endpoint handshake or pending input clock");
    std::printf("SERVICE_INBOUND_GATEWAY window=65536 oversized_rejected=1 frames_before_close=2 blocked_reason=%d idle_reason=%d authenticated=%d half_frame=%d management_frames=2 budget_gap_frames=2 refusal_recovery=2 empty_eof=1 PASS\n",
        NI_TIMEOUT, NI_TIMEOUT, NI_OK, NI_TRUNCATED);
}

void NetSenderInboundGatewayCase::check(bool condition, const char* message)
{
    if (!condition) { throw std::runtime_error(message); }
}

void NetSenderInboundGatewayCase::checkRegistration(int32_t result, bool expired, bool omitCode, bool delayDecode)
{
    NetSenderInboundGatewayCase listener;
    NetSenderLocalInbox inbox;
    NetSenderServiceGateway gateway(inbox);
    NetSenderServiceGatewayState& state = *(gateway.*netServiceTestMember(NetServiceTestGatewayState()));
    state.m_listener = &listener;
    state.m_peer = 1;
    state.m_phase = NET_SERVICE_REGISTERING;
    const uint64_t now = NetInterface::monotonicMilliseconds();
    state.m_registrationDeadline = expired ? now : now + 60000;
    ProtoMessage reply;
    std::string bytes;
    if (omitCode)
    {
        reply.setKeyValue(NI_GATEWAY_WEIGHT, Variant(int32_t(1)));
        check(reply.toString(bytes) && !bytes.empty(), "registration fixture contains a field");
    }
    else if (result != NI_PROTOCOL_ERROR)
    {
        reply.setCode(result, "registration");
        check(reply.toString(bytes), "registration fixture encodes status");
    }
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_RESPONSE;
    frame.m_requestId = 1;
    frame.m_messageType = NI_GATEWAY_SERVICE_READY;
    frame.m_payload = reinterpret_cast<const uint8_t*>(bytes.data());
    frame.m_payloadSize = static_cast<uint32_t>(bytes.size());
    const auto control = netServiceTestMember(SenderInboundControl());
#if defined(_WIN32) && defined(_DEBUG)
    if (delayDecode)
    {
        const NetServiceRegistrationHeapScope heap(-1, false, 200);
        state.m_registrationDeadline = NetInterface::monotonicMilliseconds() + 100;
        const bool accepted = (gateway.*control)(1, frame);
        check(accepted && heap.attempts() > 0 && NetInterface::monotonicMilliseconds() >= state.m_registrationDeadline,
            "registration decoding did not cross the deadline");
    }
    else
#endif
    {
        check((gateway.*control)(1, frame), "management registration delivery");
    }
    const int32_t expected = expired || delayDecode ? NI_TIMEOUT : (result > NI_OK ? NI_PROTOCOL_ERROR : result);
    if (expected == NI_OK)
    {
        check(gateway.ready() && listener.m_serviceReady == 1 && !listener.m_serviceClosed, "management registration ready");
    }
    else
    {
        check(!gateway.poll() && !gateway.poll() && !gateway.ready() && !listener.m_serviceReady &&
            listener.m_serviceClosed == 1 && listener.m_serviceReason == expected, "management registration terminal reason");
    }
}

void NetSenderInboundGatewayCase::move(NetInterfaceConnection& from, NetInterfaceConnection& to)
{
    uint32_t size = 0, used = 0;
    const uint8_t* bytes = nullptr;
    check(from.peekOutput(bytes, size) >= 0, "inbound TLS peekOutput");
    if (size == 0) { return; }
    check(to.feed(bytes, size, used) >= 0 && from.consumeOutput(used) >= 0, "inbound TLS transfer");
}

void NetSenderInboundGatewayCase::negotiate(NetSenderServiceGatewayClient& client, uint64_t now, uint32_t timeoutMs)
{
    NetInterfaceHandshakeOptions options = {};
    options.m_platform = 1;
    options.m_capabilities = 1;
    options.m_maxRequests = 8;
    options.m_maxChunk = 4096;
    options.m_timeoutMs = timeoutMs;
    options.m_nonce[0] = 1;
    options.m_device[0] = 2;
    NetInterfaceHandshake caller(options, now);
    options.m_server = 1;
    options.m_nonce[0] = 3;
    options.m_device[0] = 0;
    options.m_platform = 0;
    client.m_handshake.reset(new NetInterfaceHandshake(options, now));
    NetInterfaceFrame hello = {};
    check(caller.peekOutput(hello) == NI_READY && client.m_handshake->accept(hello, now) == NI_NEED_MORE &&
        caller.consumeOutput() == NI_NEED_MORE && client.m_handshake->peekOutput(hello) == NI_READY &&
        caller.accept(hello, now) == NI_READY && client.m_handshake->consumeOutput() == NI_READY, "inbound application handshake");
}

void NetSenderInboundGatewayCase::crossClientDeadline(NetInterfaceLinkTestIdentity& identity,
    NetSenderServiceGatewayState& state, uint64_t first, NetInterfaceConnection& caller, SenderInboundScenario test)
{
    const bool tlsOnly = test == SenderInboundScenario::LateTls;
    const bool late = test != SenderInboundScenario::TimelyReply;
    const uint32_t timeout = late ? 250 : 5000;
    NetInterfaceTlsOptions server = identity.options(true).m_tls;
    server.handshakeTimeoutMs = tlsOnly ? timeout : 5000;
    NetObjectReference<NetSenderServiceGatewayClient> entry;
    m_delayGrowth = test == SenderInboundScenario::LateReplySubmission;
    NetConnectionPoolConfig pools;
    if (m_delayGrowth)
    {
        pools.m_controlRecords.initialCapacity = 0;
        pools.m_controlRecords.m_onGrowth = [this](size_t, uint64_t) { if (m_holdUntil) { waitForDeadline(); } };
    }
    check(state.m_clientPool->create(entry, server, NI_LINK_CLIENT, pools, CEncodeDecodeTlsQueueLimits()) == NI_OK, "second endpoint allocation");
    const uint64_t second = first + 1;
    state.m_clients.insert(std::make_pair(second, std::move(entry)));
    NetSenderServiceGatewayClient& peer = *state.m_clients.find(second)->second;
    // 保留应答密文供真实对端读取，避免无管理链路的独立夹具发布隧道记录。
    while (peer.m_credit.available()) { check(peer.m_credit.sent(16384) == NI_OK, "second endpoint credit"); }
    NetInterfaceTlsOptions tls = identity.options(false).m_tls;
    tls.authority = NetInterface::trustAuthority(&tls.authoritySize);
    tls.hostname = "node.gateway";
    NetInterfaceConnection remote(tls);
    if (!tlsOnly)
    {
        for (unsigned i = 0; i < 1000 && (peer.m_connection.status() != NET_INTERFACE_TLS_READY || remote.status() != NET_INTERFACE_TLS_READY); ++i)
        {
            const uint64_t tick = NetInterface::monotonicMilliseconds();
            check(peer.m_connection.progress(tick) >= 0 && remote.progress(tick) >= 0, "second endpoint TLS negotiation");
            move(remote, peer.m_connection);
            move(peer.m_connection, remote);
        }
        check(peer.m_connection.status() == NET_INTERFACE_TLS_READY && remote.status() == NET_INTERFACE_TLS_READY, "second endpoint TLS ready");
    }
    const uint8_t byte = 0xa5;
    NetInterfaceFrame event = {7, 1, 701, NI_EVENT, 1, &byte};
    check(caller.send(event) == NI_OK && caller.progress(NetInterface::monotonicMilliseconds()) >= 0, "first endpoint event");
    move(caller, state.m_clients.find(first)->second->m_connection);
    const uint64_t start = NetInterface::monotonicMilliseconds();
    uint32_t replyWait = 0;
    NetInterfaceHandshakeOptions options = {};
    options.m_platform = 1;
    options.m_capabilities = 1;
    options.m_maxRequests = 8;
    options.m_maxChunk = 4096;
    options.m_timeoutMs = 5000;
    options.m_nonce[0] = 1;
    options.m_device[0] = 2;
    NetInterfaceHandshake callerHello(options, start);
    NetInterfaceFrame hello = {};
    if (tlsOnly)
    {
        check(peer.m_connection.progress(start) == NET_INTERFACE_TLS_HANDSHAKE && remote.progress(start) == NET_INTERFACE_TLS_HANDSHAKE,
            "second endpoint pending TLS");
        move(remote, peer.m_connection);
    }
    else
    {
        state.m_config.m_handshakeMs = timeout;
        check(callerHello.peekOutput(hello) == NI_READY && remote.send(hello) == NI_OK && callerHello.consumeOutput() == NI_NEED_MORE &&
            remote.progress(start) >= 0, "second endpoint sends HELLO");
        move(remote, peer.m_connection);
        NetExecution execution;
        NetExecutionScope scope(execution);
        execution.beginLocal();
        state.pump(second, peer, start);
        check(peer.m_handshake && peer.m_handshake->peekOutput(hello) == NI_READY && !peer.m_ready, "second endpoint has pending HELLO_REPLY");
        replyWait = execution.remainingWaitMs(100);
    }
    if (late) { m_holdUntil = NetInterface::monotonicMilliseconds() + timeout + 5; }
    state.advance();
    bool ok = !m_bad && m_tries == 1 && m_frames == 1 && (tlsOnly || replyWait == 0);
    if (late)
    {
        ok = ok && m_entered >= start && m_entered < start + timeout && peer.m_closing && !peer.m_ready && m_readyChannel == first &&
            peer.m_reason == (tlsOnly ? NET_INTERFACE_TLS_TIMEOUT : NI_TIMEOUT);
        if (!tlsOnly)
        {
            move(peer.m_connection, remote);
            ok = ok && remote.progress(NetInterface::monotonicMilliseconds()) >= 0 && remote.peek(hello) == NI_NEED_MORE;
        }
    }
    else
    {
        move(peer.m_connection, remote);
        const uint64_t tick = NetInterface::monotonicMilliseconds();
        ok = ok && !peer.m_closing && peer.m_ready && m_readyChannel == second && remote.progress(tick) >= 0 &&
            remote.peek(hello) == NI_READY && callerHello.accept(hello, tick) == NI_READY;
    }
    std::printf("SERVICE_HANDSHAKE_CLOCK tls=%u late=%u slow_enqueue=%u frames=%u ready=%u closing=%u reason=%d reply_wait=%u %s\n",
        tlsOnly ? 1U : 0U, late ? 1U : 0U, m_delayGrowth ? 1U : 0U, m_frames, peer.m_ready ? 1U : 0U, peer.m_closing ? 1U : 0U, peer.m_reason, replyWait, ok ? "PASS" : "FAIL");
    m_clockPassed = ok;
}

void NetSenderInboundGatewayCase::exercise(NetInterfaceLinkTestIdentity& identity, SenderInboundScenario test)
{
    uint32_t truncatedCiphertext = 0;
    NetSenderLocalInbox inbox;
    NetSenderServiceGateway gateway(inbox);
    check(gateway.configureReceiveWindow(65536) == NI_OK, "inbound configure window");
    NetSenderServiceGatewayState& state = *(gateway.*netServiceTestMember(NetServiceTestGatewayState()));
    state.m_phase = NET_SERVICE_READY;
    state.m_listener = this;
    state.m_peer = 1;
    state.m_product = 7;
    state.m_limit = 8;
    state.m_config.m_readFrames = test == SenderInboundScenario::ByteBudgetGap ? 8 : 1;
    if (test == SenderInboundScenario::ByteBudgetGap) { state.m_config.m_readBytes = 33; }
    state.m_certificate = identity.m_certificate;
    state.m_key = identity.m_key;
    const uint64_t channel = UINT64_C(0x8000000000000003);
    ProtoMessage open;
    const char* windowBytes = test == SenderInboundScenario::Oversized ? "\x00\x00\x02\x00" : "\x00\x00\x01\x00";
    open.setKeyValue(NI_GATEWAY_WINDOW, Variant(std::string(windowBytes, 4), Variant::INT32, true));
    open.setKeyValue(NI_GATEWAY_CHANNEL, Variant(std::string("\x03\0\0\0\0\0\0\x80", 8), Variant::UINT64, true));
    open.setKeyValue(NI_GATEWAY_SOURCE_ROLE, Variant(std::string("\x01\0\0\0", 4), Variant::INT32, true));
    open.setKeyValue(NI_GATEWAY_TARGET_PRODUCT, Variant(std::string("\x07\0\0\0\0\0\0\0", 8), Variant::UINT64, true));
    const std::string payload = open.toString();
    NetInterfaceFrame control = {};
    control.m_kind = NI_EVENT;
    control.m_messageType = NI_GATEWAY_SERVICE_OPEN;
    control.m_payload = reinterpret_cast<const uint8_t*>(payload.data());
    control.m_payloadSize = static_cast<uint32_t>(payload.size());
    check((gateway.*netServiceTestMember(SenderInboundControl()))(1, control), "inbound open admission");
    if (test == SenderInboundScenario::Oversized)
    {
        check(state.closing() && state.m_reason == NI_PROTOCOL_ERROR && state.m_clients.empty() &&
            state.m_clientPool->statistics().occupied == 0, "inbound window exceeded local limit");
        return;
    }
    check(gateway.ready() && state.m_clients.size() == 1, "inbound exact window admission");
    NetSenderServiceGatewayClient& client = *state.m_clients.begin()->second;
    check(client.m_credit.capacity() == 65536, "inbound actual credit");
    NetInterfaceTlsOptions tls = identity.options(false).m_tls;
    tls.authority = NetInterface::trustAuthority(&tls.authoritySize);
    tls.hostname = "node.gateway";
    NetInterfaceConnection caller(tls);
    const uint64_t now = NetInterface::monotonicMilliseconds();
    for (unsigned i = 0; i < 1000 && (client.m_connection.status() != NET_INTERFACE_TLS_READY ||
        caller.status() != NET_INTERFACE_TLS_READY); ++i)
    {
        check(caller.progress(now) >= 0 && client.m_connection.progress(now) >= 0, "inbound TLS handshake");
        move(caller, client.m_connection);
        move(client.m_connection, caller);
    }
    check(caller.status() == NET_INTERFACE_TLS_READY && client.m_connection.status() == NET_INTERFACE_TLS_READY, "inbound TLS ready");
    negotiate(client, now, test == SenderInboundScenario::LateReadyHandshake ? 100 : 5000);
#if defined(_WIN32) && defined(_DEBUG)
    if (test == SenderInboundScenario::LateReadyIdle || test == SenderInboundScenario::LateReadyHandshake)
    {
        state.m_compressionTypes.push_back(701);
        state.m_config.m_idleMs = test == SenderInboundScenario::LateReadyIdle ? 100 : 5000;
        client.m_lastReceive = NetInterface::monotonicMilliseconds();
        const NetServiceRegistrationHeapScope heap(-1, false, 200);
        state.pump(channel, client, client.m_lastReceive);
        m_clockPassed = heap.attempts() > 0 && client.m_origin.m_endpoint != 0 && client.m_closing && !client.m_ready &&
            client.m_reason == NI_TIMEOUT && m_readyChannel == 0;
        std::printf("SERVICE_READY_DEADLINE handshake=%u ready=%u reason=%d %s\n",
            test == SenderInboundScenario::LateReadyHandshake ? 1U : 0U, client.m_ready ? 1U : 0U,
            client.m_reason, m_clockPassed ? "PASS" : "FAIL");
        return;
    }
#endif
    // 排空场景的端点先完成真实就绪发布，再开始注入业务或推进排空时间。
    state.pump(channel, client, NetInterface::monotonicMilliseconds());
    check(client.m_ready && !client.m_closing, "inbound ready before business");
    if (test == SenderInboundScenario::TimelyReply || test == SenderInboundScenario::LateReply ||
        test == SenderInboundScenario::LateTls || test == SenderInboundScenario::LateReplySubmission)
    {
        crossClientDeadline(identity, state, channel, caller, test);
        return;
    }
    if (test == SenderInboundScenario::EmptyInput)
    {
        const uint32_t idle = state.m_config.m_idleMs;
        state.m_config.m_idleMs = 500;
        client.m_lastReceive = NetInterface::monotonicMilliseconds();
        NetExecution execution;
        NetExecutionScope scope(execution);
        execution.begin();
        state.pump(channel, client, client.m_lastReceive);
        const uint32_t wait = execution.remainingWaitMs(60000);
        check(client.m_ready && !client.m_closing && wait > 0 && wait <= 500, "inbound idle wait");
        state.m_config.m_idleMs = idle;
    }
    const uint8_t body = 0xa5;
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_EVENT;
    frame.m_messageType = 701;
    frame.m_productId = 7;
    frame.m_payload = &body;
    frame.m_payloadSize = 1;
    for (uint64_t id = 1; test != SenderInboundScenario::EmptyInput && id <= 2; ++id)
    {
        frame.m_requestId = id;
        check(caller.send(frame) == NI_OK, "inbound send business frame");
    }
    check(caller.progress(now) >= 0, "inbound encrypt business frames");
    if (test == SenderInboundScenario::LateBatchEvent || test == SenderInboundScenario::DrainingBatchEvent)
    {
        const bool draining = test == SenderInboundScenario::DrainingBatchEvent;
        move(caller, client.m_connection);
        state.m_config.m_readFrames = 2;
        state.m_config.m_idleMs = 250;
        client.m_lastReceive = NetInterface::monotonicMilliseconds();
        m_holdUntil = client.m_lastReceive + state.m_config.m_idleMs + 5;
        if (draining) { state.endInput(channel, NI_OK); }
        state.pump(channel, client, client.m_lastReceive);
        m_clockPassed = !m_bad && (draining ? m_frames == 2 : m_frames == 1 && client.m_closing && client.m_reason == NI_TIMEOUT);
        std::printf("SERVICE_BATCH_CLOCK draining=%u accepted=%u reason=%d %s\n", draining ? 1U : 0U, m_frames,
            client.m_reason, m_clockPassed ? "PASS" : "FAIL");
        return;
    }
    NetInterfaceTunnelRecord record = {};
    record.m_kind = NI_TUNNEL_BYTES;
    record.m_product = 7;
    record.m_channel = channel;
    if (test == SenderInboundScenario::LateRecord)
    {
        state.m_config.m_idleMs = 1;
        client.m_lastReceive = NetInterface::monotonicMilliseconds();
        while (NetInterface::monotonicMilliseconds() == client.m_lastReceive)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    const auto transfer = [&]() {
        check(caller.peekOutput(record.m_data, record.m_size) >= 0 && record.m_size != 0 &&
            (gateway.*netServiceTestMember(SenderInboundRecord()))(1, record) &&
            caller.consumeOutput(record.m_size) == NI_OK, "inbound deliver TLS bytes");
    };
    if (test != SenderInboundScenario::EmptyInput) { transfer(); }
    if (test == SenderInboundScenario::LateDelivery)
    {
        state.pump(channel, client, client.m_lastReceive + state.m_config.m_idleMs);
    }
    if (test == SenderInboundScenario::LateRecord || test == SenderInboundScenario::LateDelivery)
    {
        check(client.m_closing && client.m_reason == NI_TIMEOUT && m_frames == 0, "inbound bytes revived idle client");
        return;
    }
    if (test == SenderInboundScenario::TlsRecordTail)
    {
        frame.m_requestId = 3;
        check(caller.send(frame) == NI_OK && caller.progress(now) >= 0, "inbound third frame encrypts successfully");
        check(caller.peekOutput(record.m_data, record.m_size) >= 0 && record.m_data != nullptr && record.m_size > 5,
            "inbound third frame has TLS ciphertext");
        const uint32_t declared = (static_cast<uint32_t>(record.m_data[3]) << 8) | record.m_data[4];
        check(record.m_data[0] == 23 && declared + 5 == record.m_size,
            "inbound tail is one complete generated TLS application-data record before truncation");
        truncatedCiphertext = record.m_size;
        --record.m_size;
        check((gateway.*netServiceTestMember(SenderInboundRecord()))(1, record) &&
            caller.consumeOutput(truncatedCiphertext) == NI_OK, "inbound TLS record missing exactly one final byte delivered");
        check(m_frames == 0 && m_closed == 0 && !client.m_closing && state.m_clientPool->statistics().occupied == 1,
            "inbound complete prefix and truncated ciphertext remain pending before EOF");
    }
    if (test == SenderInboundScenario::HalfFrame)
    {
        uint8_t wire[128] = {};
        uint32_t size = 0, accepted = 0;
        check(NetInterface::encode(frame, wire, sizeof(wire), size) == NI_OK &&
            (caller.*netServiceTestMember(SenderInboundTls())).append(wire, 2, accepted) >= 0 && accepted == 2 &&
            caller.progress(now) >= 0, "inbound half application frame");
        transfer();
    }
    const bool authenticated = test == SenderInboundScenario::Authenticated || test == SenderInboundScenario::BudgetGap ||
        test == SenderInboundScenario::ByteBudgetGap || test == SenderInboundScenario::RefusalRecovery;
    if (authenticated || test == SenderInboundScenario::HalfFrame)
    {
        check((caller.*netServiceTestMember(SenderInboundTls())).close() == NET_INTERFACE_TLS_OK, "inbound TLS close_notify");
        transfer();
    }
    if (test == SenderInboundScenario::ExplicitShutdown)
    {
        gateway.shutdown();
        check(m_closed == 1 && m_serviceClosed == 1 && m_reason == NI_OK && m_frames == 0, "inbound explicit shutdown");
        return;
    }
    const int32_t outerReason = test == SenderInboundScenario::PeerFailure || test == SenderInboundScenario::PeerFailureBlocked ? NI_CANCELLED : NI_OK;
    const uint32_t code = static_cast<uint32_t>(outerReason);
    const uint8_t end[] = {static_cast<uint8_t>(code >> 24), static_cast<uint8_t>(code >> 16),
        static_cast<uint8_t>(code >> 8), static_cast<uint8_t>(code)};
    record.m_kind = NI_TUNNEL_CLOSE;
    record.m_data = end;
    record.m_size = sizeof(end);
    if (test == SenderInboundScenario::ManagementEnd)
    {
        (gateway.*netServiceTestMember(SenderInboundEnd()))(1, NI_OK);
        (gateway.*netServiceTestMember(SenderInboundEnd()))(1, NI_TIMEOUT);
        for (unsigned step = 0; step < 12 && m_serviceClosed == 0; ++step)
        {
            gateway.poll();
        }
        check(!m_bad && state.m_clients.empty() && m_frames == 2 && m_reason == NI_TRUNCATED && m_serviceClosed == 1 &&
            !gateway.poll() && m_closed == 1, "inbound management EOF bypassed business prefix or duplicated close");
        return;
    }
    else
    {
        check((gateway.*netServiceTestMember(SenderInboundRecord()))(1, record), "inbound deliver close");
        const uint8_t duplicate[] = {0xff, 0xff, 0xff, 0xf7};
        record.m_data = duplicate;
        check((gateway.*netServiceTestMember(SenderInboundRecord()))(1, record), "inbound duplicate close");
    }
    uint64_t tick = NetInterface::monotonicMilliseconds();
    if (test == SenderInboundScenario::RefusalClock)
    {
        state.m_config.m_backpressureMs = 2;
        uint64_t refused = 0;
        m_refuse = true;
        m_refusalTime = &refused;
        gateway.poll();
        m_refusalTime = nullptr;
        check(refused != 0 && client.m_blocked && !client.m_closing && m_tries == 1, "inbound first refusal");
        const bool startsAtRefusal = client.m_blockedSince >= refused;
        // 用仍在期限内的轮询起点推进，但实际抵达该端点时已到期。
        tick = client.m_blockedSince;
        while (NetInterface::monotonicMilliseconds() - tick < state.m_config.m_backpressureMs)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        m_refuse = false;
        state.pump(channel, client, tick);
        state.collectClosed(NetInterface::monotonicMilliseconds());
        state.collectClosed(NetInterface::monotonicMilliseconds());
        std::printf("SERVICE_INBOUND_REFUSAL_CLOCK starts_at_refusal=%u tries=%u frames=%u closed=%u reason=%d\n",
            startsAtRefusal ? 1U : 0U, m_tries, m_frames, m_closed, m_reason);
        check(startsAtRefusal && m_tries == 1 && m_frames == 0 && m_closed == 1 && m_reason == NI_TIMEOUT,
            "inbound refusal used poll start instead of delivery time");
        return;
    }
    const uint64_t timeout = state.m_config.m_backpressureMs;
    m_refuse = test == SenderInboundScenario::Blocked || test == SenderInboundScenario::PeerFailureBlocked || test == SenderInboundScenario::RefusalRecovery;
    if (test == SenderInboundScenario::RefusalRecovery)
    {
        // 首次拒收在对端 END 许久之后才发生，距真正拒收期限一毫秒时允许恢复。
        tick += timeout + 1;
        state.pump(channel, client, tick);
        check(m_tries == 1 && m_frames == 0 && !client.m_closing, "inbound refusal deadline started at END");
        tick = client.m_blockedSince + timeout - 1;
        m_refuse = false;
    }
    if (test == SenderInboundScenario::BudgetGap ||
        test == SenderInboundScenario::ByteBudgetGap || test == SenderInboundScenario::RefusalRecovery)
    {
        NetExecution execution;
        NetExecutionScope scope(execution);
        execution.beginLocal();
        state.pump(channel, client, tick);
        check(execution.remainingWaitMs(100) == 0, "buffered next frame must continue after read budget");
        check(m_frames == 1 && !client.m_closing, "inbound frame budget did not yield after one frame");
        tick += timeout + 1;
        state.pump(channel, client, tick);
        check(m_frames == 2 && !m_bad, "inbound poll gap discarded second accepted frame");
    }
    if (m_refuse)
    {
        state.pump(channel, client, tick);
        tick = client.m_blockedSince;
        state.pump(channel, client, tick + timeout - 1);
        check(m_tries == 2 && !client.m_closing && m_frames == 0, "inbound blocked prefix lost");
        tick += timeout;
        state.pump(channel, client, tick);
        check(client.m_closing, "inbound refusal exceeded its deadline");
    }
    else
    {
        for (unsigned i = 0; i < 12 && !client.m_closing; ++i)
        {
            state.pump(channel, client, tick);
        }
    }
    check(client.m_closing, "inbound drain did not finish");
    state.collectClosed(NetInterface::monotonicMilliseconds());
    state.collectClosed(NetInterface::monotonicMilliseconds());
    const int32_t expected = outerReason != NI_OK ? outerReason : m_refuse ? NI_TIMEOUT :
        authenticated ? NI_OK : NI_TRUNCATED;
    check(!m_bad && state.m_clients.empty() && m_closed == 1 && m_frames == (m_refuse || test == SenderInboundScenario::EmptyInput ? 0U : 2U) &&
        m_reason == expected, "inbound close bypassed business prefix or lost reason");
    if (test == SenderInboundScenario::TlsRecordTail)
    {
        state.collectClosed(NetInterface::monotonicMilliseconds());
        check(!m_bad && m_tries == 2 && m_frames == 2 && m_closed == 1 && m_reason == NI_TRUNCATED &&
            state.m_clients.empty() && state.m_clientPool->statistics().occupied == 0,
            "inbound truncated TLS tail must preserve prefix, exact terminal reason and resource release");
        std::printf("SERVICE_INBOUND_TLS_TAIL ciphertext=%u supplied=%u frames=%u closed=%u reason=%d occupied=0 PASS\n",
            truncatedCiphertext, truncatedCiphertext - 1, m_frames, m_closed, m_reason);
    }
}