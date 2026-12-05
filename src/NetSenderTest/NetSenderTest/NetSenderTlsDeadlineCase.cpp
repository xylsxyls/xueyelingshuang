#include "NetSenderTlsDeadlineCase.h"

#include "NetServiceTestAccess.h"
#include "ProcessWork/ProcessWorkAPI.h"
#include <stdexcept>

NetSenderTlsDeadlineCase::NetSenderTlsDeadlineCase() :
m_frameDelay(0), m_readyDelay(0), m_ready(0), m_frames(0), m_closed(0), m_reason(NI_OK), m_valid(true)
{
}

void NetSenderTlsDeadlineCase::onLocalReady(uint64_t peer, int32_t)
{
    ++m_ready;
    if (m_readyDelay) { CSystem::Sleep(m_readyDelay); }
    m_valid = m_valid && peer == 1;
}

bool NetSenderTlsDeadlineCase::onLocalFrame(uint64_t peer, const NetInterfaceFrame& frame)
{
    ++m_frames;
    if (m_frames == 1 && m_frameDelay) { CSystem::Sleep(m_frameDelay); }
    m_valid = m_valid && peer == 1 && m_closed == 0 && frame.m_kind == NI_EVENT && frame.m_productId == 7 &&
        frame.m_messageType == 19 && frame.m_requestId == 23 && frame.m_payloadSize == 1 &&
        frame.m_payload && frame.m_payload[0] == 0x5a;
    return true;
}

void NetSenderTlsDeadlineCase::onLocalClosed(uint64_t peer, int32_t reason)
{
    ++m_closed;
    m_valid = m_valid && peer == 1;
    m_reason = reason;
}

bool NetSenderTlsDeadlineCase::run()
{
    bool passed = true;
    for (unsigned kind = 0; kind != 2; ++kind)
    {
        for (unsigned elapsed = 9; elapsed <= 11; ++elapsed)
        {
            NetSenderTlsDeadlineCase observer;
            if (!observer.scenario(kind == 0, elapsed, NET_LOCAL_ACTIVE)) { passed = false; }
        }
    }
    for (unsigned i = SenderLatePong; i <= SenderDrainingPrefix; ++i)
    {
        NetSenderTlsDeadlineCase test;
        const bool ok = test.callbackDeadline(static_cast<SenderCallbackDeadline>(i));
        std::printf("TLS callback clock mode=%u accepted=%u reason=%d %s\n", i, test.m_frames, test.m_reason, ok ? "PASS" : "FAIL");
        passed = ok && passed;
    }
    NetSenderTlsDeadlineCase draining, ended;
    const bool drained = draining.scenario(false, 11, NET_LOCAL_DRAINING);
    const bool orderedEnd = ended.scenario(false, 11, NET_LOCAL_ENDED);
    for (unsigned reply = 0; reply < 2; ++reply)
    {
        for (unsigned end = SenderCapacityRecover; end <= SenderCapacityError; ++end)
        {
            NetSenderTlsDeadlineCase observer;
            const bool ok = observer.capacity(reply != 0, static_cast<SenderCapacityEnd>(end));
            std::printf("SENDER_HEARTBEAT_CAPACITY reply=%u end=%u %s\n", reply, end, ok ? "PASS" : "FAIL");
            passed = ok && passed;
        }
    }
    return passed && drained && orderedEnd;
}

bool NetSenderTlsDeadlineCase::callbackDeadline(SenderCallbackDeadline mode)
{
    ProcessWorkChannel wire;
    if (!wire.openReceiver(kNetSenderLocalReceiveBytes, 2, 0, 0, 0, 0)) { return false; }
    wire.publish();
    NetSenderLocalInbox inbox;
    NetSenderLocalState state(inbox);
    state.m_listener = this;
    state.m_started = true;
    NetObjectReference<NetSenderLocalPeer> entry;
    if (state.preparePeers(1) != NI_OK || state.m_peerPool->create(entry) != NI_OK) { return false; }
    entry->m_pid = state.m_pid;
    if (entry->m_sender.open(state.m_pid, state.m_pid, 16440) != NET_SENDER_IPC_ACCEPTED) { return false; }
    entry->m_connection.reset(new NetInterfaceConnection(NetInterfaceTlsTestPair::options(false, "localhost")));
    state.m_peers.insert(std::make_pair(UINT64_C(1), std::move(entry)));
    NetSenderLocalPeer& peer = *state.m_peers.begin()->second;
    NetInterfaceConnection& client = *peer.m_connection;
    NetInterfaceConnection remote(NetInterfaceTlsTestPair::options(true, nullptr));
    const auto exchange = [&]() {
        const uint64_t current = NetInterface::monotonicMilliseconds();
        return client.progress(current) >= 0 && remote.progress(current) >= 0 &&
            moveCiphertext(client, remote) && moveCiphertext(remote, client);
    };
    for (unsigned i = 0; i < 4096 && (client.status() != NET_INTERFACE_TLS_READY || remote.status() != NET_INTERFACE_TLS_READY); ++i)
    {
        if (!exchange()) { return false; }
    }
    if (client.status() != NET_INTERFACE_TLS_READY || remote.status() != NET_INTERFACE_TLS_READY) { return false; }
    if (mode != SenderAfterReady)
    {
        state.m_now = NetInterface::monotonicMilliseconds();
        state.pumpTls(1, peer);
        if (m_ready != 1) { return false; }
    }
    const uint8_t body = 0x5a;
    NetInterfaceFrame event = {7, 23, 19, NI_EVENT, 1, &body};
    NetInterfaceFrame second = event;
    if (mode == SenderLatePong)
    {
        second = NetInterfaceFrame();
        second.m_kind = NI_PONG;
        second.m_requestId = 37;
        peer.m_pingId = second.m_requestId;
    }
    if (remote.send(event) != NI_OK || (mode != SenderAfterReady && remote.send(second) != NI_OK)) { return false; }
    for (unsigned i = 0; i < 24; ++i) { if (!exchange()) { return false; } }
    NetInterfaceFrame pending = {};
    if (client.peek(pending) != NI_READY || pending.m_kind != NI_EVENT) { return false; }
    state.m_policy.m_pongTimeoutMs = 200;
    state.m_policy.m_idleTimeoutMs = mode == SenderLatePong ? 5000 : 200;
    state.m_policy.m_drainTimeoutMs = 5000;
    peer.m_activity = peer.m_pingTime = NetInterface::monotonicMilliseconds();
    if (mode == SenderDrainingPrefix) { peer.drain(peer.m_activity, false); }
    if (mode == SenderAfterReady) { m_readyDelay = 260; } else { m_frameDelay = 260; }
    state.poll();
    if (mode == SenderDrainingPrefix) { return m_valid && m_frames == 2 && !m_closed; }
    state.shutdown();
    return m_valid && m_ready == 1 && m_frames == (mode == SenderAfterReady ? 0U : 1U) && m_closed == 1 && m_reason == NI_TIMEOUT;
}

bool NetSenderTlsDeadlineCase::capacity(bool reply, SenderCapacityEnd end)
{
    ProcessWorkChannel wire;
    ProcessWorkReceiveQueue queue;
    std::atomic<int32_t> full(0);
    if (!wire.openReceiver(kNetSenderLocalReceiveBytes, 1, 0, 0, 0, 0)) { return false; }
    wire.publish();
    NetSenderLocalInbox inbox;
    NetSenderLocalState state(inbox);
    state.m_listener = this;
    state.m_policy.m_peerSteps = 1;
    state.m_policy.m_pingIntervalMs = 60000;
    state.m_policy.m_idleTimeoutMs = 60000;
    state.m_policy.m_backpressureMs = end == SenderCapacityTimeout ? 2 : 5000;
    state.m_now = NetInterface::monotonicMilliseconds();
    NetConnectionPoolConfig config;
    config.m_controlRecords.initialCapacity = config.m_controlRecords.maximumCapacity = 1;
    config.m_controlPayloadLimit = -1;
    if (end == SenderCapacityError)
    {
        config.m_controlBytes.m_classes[0].initialCapacity = 0;
        config.m_controlBytes.m_classes[0].growPolicy = [](const LockFreeHashMapGrowContext&) -> size_t {
            throw std::runtime_error("control buffer growth");
        };
    }
    NetObjectReference<NetSenderLocalPeer> entry;
    if (state.preparePeers(1) != NI_OK || state.m_peerPool->create(entry) != NI_OK) { return false; }
    entry->m_connection.reset(new NetInterfaceConnection(NetInterfaceTlsTestPair::options(false, "localhost"), 1048576, config));
    entry->m_local[0] = 13;
    entry->m_remote[0] = 29;
    entry->m_remoteKnown = true;
    if (entry->m_sender.open(state.m_pid, state.m_pid, 16440) != NET_SENDER_IPC_ACCEPTED) { return false; }
    state.m_peers.insert(std::make_pair(UINT64_C(1), std::move(entry)));
    NetSenderLocalPeer& peer = *state.m_peers.begin()->second;
    NetInterfaceConnection& client = *peer.m_connection;
    NetInterfaceConnection remote(NetInterfaceTlsTestPair::options(true, nullptr));
    for (unsigned i = 0; i < 4096 && (client.status() != NET_INTERFACE_TLS_READY || remote.status() != NET_INTERFACE_TLS_READY); ++i)
    {
        if (client.progress(NetInterface::monotonicMilliseconds()) < 0 || remote.progress(NetInterface::monotonicMilliseconds()) < 0 ||
            !moveCiphertext(client, remote) || !moveCiphertext(remote, client)) { return false; }
    }
    if (client.status() != NET_INTERFACE_TLS_READY || remote.status() != NET_INTERFACE_TLS_READY) { return false; }
    state.pumpTls(1, peer);
    if (!m_valid || m_ready != 1) { return false; }
    NetInterfaceFrame request = {};
    request.m_kind = NI_PING;
    request.m_requestId = 47;
    if (reply)
    {
        NetInterfaceFrame incoming = {};
        if (remote.send(request) != NI_OK) { return false; }
        for (unsigned i = 0; i < 64 && client.peek(incoming) != NI_READY; ++i)
        {
            if (remote.progress(NetInterface::monotonicMilliseconds()) < 0 || !moveCiphertext(remote, client) || client.progress(NetInterface::monotonicMilliseconds()) < 0) { return false; }
        }
        if (client.peek(incoming) != NI_READY || incoming.m_kind != NI_PING || incoming.m_requestId != 47) { return false; }
    }
    if (!reply) { state.m_policy.m_pingIntervalMs = 1; CSystem::Sleep(32); }
    const uint64_t originalPing = peer.m_pingTime;
    if (end == SenderCapacityError)
    {
        if (client.send(request) != NI_INVALID_STATE) { return false; }
        state.pumpTls(1, peer);
        state.shutdown();
        return m_closed == 1 && m_reason == NI_INVALID_STATE && state.m_peers.empty();
    }
    // 大事件超过 TLS 的输出容量，仍占用唯一控制槽；尝试第二次入队应当明确背压。
    std::vector<uint8_t> body(262144, 0x5a);
    NetInterfaceFrame prefix = {7, 23, 19, NI_EVENT, static_cast<uint32_t>(body.size()), body.data()};
    if (client.send(prefix) != NI_OK || client.send(prefix) != NI_LIMIT_EXCEEDED) { return false; }
    state.pumpTls(1, peer);
    if (peer.m_phase != NET_LOCAL_ACTIVE || peer.m_pingId || state.m_lastPing || peer.m_pingTime != originalPing)
    {
        std::printf("Sender heartbeat first refusal phase=%d reason=%d last=%llu outstanding=%llu\n",
            static_cast<int>(peer.m_phase), peer.m_reason, static_cast<unsigned long long>(state.m_lastPing),
            static_cast<unsigned long long>(peer.m_pingId));
        return false;
    }
    if (end == SenderCapacityTimeout)
    {
        if (reply) { state.m_policy.m_idleTimeoutMs = 1; }
        CSystem::Sleep(32);
        state.pumpTls(1, peer);
        state.shutdown();
        return m_closed == 1 && m_reason == NI_TIMEOUT && state.m_peers.empty();
    }
    if (end == SenderCapacityStop)
    {
        state.shutdown();
        state.shutdown();
        return m_closed == 1 && m_reason == NI_CANCELLED && state.m_peers.empty();
    }
    unsigned events = 0, heartbeats = 0;
    for (unsigned i = 0; i < 256; ++i)
    {
        state.pumpTls(1, peer);
        if (peer.m_phase != NET_LOCAL_ACTIVE) { return false; }
        wire.pump(queue, full);
        char* packet = nullptr;
        if (queue.take(&packet, 0))
        {
            int32_t header[3] = {};
            std::memcpy(header, packet, sizeof(header));
            NetSenderLocalPacketView view = {};
            uint32_t used = 0;
            const bool fed = NetSenderLocalPacket::parse(reinterpret_cast<const uint8_t*>(packet + 12), header[2], view) == NI_OK &&
                view.m_kind == NET_LOCAL_DATA && remote.feed(view.m_data, view.m_size, used) >= 0 && used == view.m_size;
            queue.release(packet);
            if (!fed) { return false; }
        }
        if (remote.progress(NetInterface::monotonicMilliseconds()) < 0) { return false; }
        NetInterfaceFrame received = {};
        if (remote.peek(received) == NI_READY)
        {
            if (!events && received.m_kind == NI_EVENT && received.m_payloadSize == body.size() &&
                std::memcmp(received.m_payload, body.data(), body.size()) == 0) { ++events; }
            else if (events == 1 && received.m_kind == (reply ? NI_PONG : NI_PING) && received.m_requestId == (reply ? 47U : 1U)) { ++heartbeats; }
            else { return false; }
            if (remote.consume() != NI_OK) { return false; }
        }
    }
    return events == 1 && heartbeats == 1 && peer.m_pingId == (reply ? 0U : 1U) &&
        state.m_lastPing == peer.m_pingId && !m_frames && !m_closed;
}

bool NetSenderTlsDeadlineCase::moveCiphertext(NetInterfaceConnection& from, NetInterfaceConnection& to)
{
    const uint8_t* bytes = nullptr;
    uint32_t size = 0, used = 0;
    if (from.peekOutput(bytes, size) < 0) { return false; }
    return size == 0 || (to.feed(bytes, size, used) >= 0 && from.consumeOutput(used) == NI_OK);
}

bool NetSenderTlsDeadlineCase::scenario(bool pong, uint32_t elapsed, NetSenderLocalPhase phase)
{
    NetSenderLocalInbox inbox;
    NetSenderLocalState state(inbox);
    state.m_listener = this;
    state.m_policy.m_pingIntervalMs = 60000;
    state.m_policy.m_pongTimeoutMs = 60000;
    state.m_policy.m_idleTimeoutMs = 60000;
    if (state.preparePeers(1) != NI_OK) { return false; }
    NetObjectReference<NetSenderLocalPeer> entry;
    if (state.m_peerPool->create(entry) != NI_OK) { return false; }
    entry->m_connection.reset(new NetInterfaceConnection(NetInterfaceTlsTestPair::options(false, "localhost")));
    state.m_peers.insert(std::make_pair(UINT64_C(1), std::move(entry)));
    NetSenderLocalPeer& peer = *state.m_peers.begin()->second;
    NetInterfaceConnection& client = *peer.m_connection;
    NetInterfaceConnection remote(NetInterfaceTlsTestPair::options(true, nullptr));
    state.m_now = NetInterface::monotonicMilliseconds();
    const auto exchange = [&]() {
        return client.progress(NetInterface::monotonicMilliseconds()) >= 0 && remote.progress(NetInterface::monotonicMilliseconds()) >= 0 &&
            moveCiphertext(client, remote) && moveCiphertext(remote, client);
    };
    for (uint32_t i = 0; i < 4096 && (client.status() != NET_INTERFACE_TLS_READY || remote.status() != NET_INTERFACE_TLS_READY); ++i)
    {
        if (!exchange()) { return false; }
    }
    if (client.status() != NET_INTERFACE_TLS_READY || remote.status() != NET_INTERFACE_TLS_READY) { return false; }
    state.pumpTls(1, peer);
    if (!m_valid || m_ready != 1 || peer.m_phase != NET_LOCAL_ACTIVE || peer.m_activity < state.m_now) { return false; }
    const uint8_t body = 0x5a;
    NetInterfaceFrame reply = {7, 23, 19, NI_EVENT, 1, &body};
    if (pong)
    {
        state.m_policy.m_pingIntervalMs = 1;
        CSystem::Sleep(32);
        state.pumpTls(1, peer);
        state.m_policy.m_pingIntervalMs = 60000;
        NetInterfaceFrame ping = {};
        for (uint32_t i = 0; i < 64 && remote.peek(ping) != NI_READY; ++i)
        {
            if (!exchange()) { return false; }
        }
        if (remote.peek(ping) != NI_READY || ping.m_kind != NI_PING || ping.m_requestId != 1 ||
            NetInterfaceRpc::control(ping, reply) != NI_READY || reply.m_kind != NI_PONG ||
            remote.consume() != NI_OK || peer.m_pingId != 1) { return false; }
    }
    if (remote.send(reply) != NI_OK) { return false; }
    NetInterfaceFrame pending = {};
    for (uint32_t i = 0; i < 64 && client.peek(pending) != NI_READY; ++i)
    {
        if (!exchange()) { return false; }
    }
    if (client.peek(pending) != NI_READY || pending.m_kind != reply.m_kind || pending.m_requestId != reply.m_requestId) { return false; }
    if (phase != NET_LOCAL_ACTIVE) { peer.drain(state.m_now, phase == NET_LOCAL_ENDED); }
    const uint64_t origin = pong ? peer.m_pingTime : peer.m_activity;
    uint32_t& timeout = pong ? state.m_policy.m_pongTimeoutMs : state.m_policy.m_idleTimeoutMs;
    timeout = 10;
    // 直接按完整帧准入用的判据核对 9/10/11 ms；驱动真实 TLS 时留足调度余量。
    const bool timedOut = state.expireHeartbeat(1, peer, origin + elapsed);
    timeout = 60000;
    if (!timedOut) { state.pumpTls(1, peer); }
    const bool expired = phase == NET_LOCAL_ACTIVE && elapsed >= 10;
    const bool acknowledged = peer.m_pingId == 0;
    const bool keptOpen = peer.m_phase == NET_LOCAL_ACTIVE;
    state.collect();
    state.collect();
    const bool correct = m_valid && m_ready == 1 && m_frames == (!pong && !expired ? 1U : 0U) &&
        (expired ? m_closed == 1 && m_reason == NI_TIMEOUT && state.m_peers.empty() :
            phase == NET_LOCAL_ACTIVE ? keptOpen && !m_closed && acknowledged : m_reason != NI_TIMEOUT);
    if (!correct)
    {
        std::printf("Sender TLS deadline pong=%u elapsed=%u phase=%u frames=%u closed=%u reason=%d\n",
            pong ? 1U : 0U, elapsed, static_cast<unsigned>(phase), m_frames, m_closed, m_reason);
    }
    return correct;
}

bool NetSenderAckDeadlineCase::run()
{
    bool passed = true;
    NetSenderAckDeadlineCase delayed;
    const bool endWait = delayed.callbackClose();
    std::printf("END callback clock accepted=%u reason=%d %s\n", delayed.m_records, delayed.m_reason, endWait ? "PASS" : "FAIL");
    passed = endWait && passed;
    for (unsigned prior = 0; prior != 2; ++prior)
    {
        NetSenderAckDeadlineCase test;
        const bool ok = test.callbackAck(prior != 0);
        std::printf("ACK callback clock prior=%u accepted=%u reason=%d %s\n", prior, test.m_records, test.m_reason, ok ? "PASS" : "FAIL");
        passed = ok && passed;
    }
    const SenderRawBudgetCase budgets[] = {SenderBudgetInput, SenderBudgetEnded, SenderBudgetPartial, SenderBudgetRefused, SenderBudgetOutputSteps, SenderBudgetOutputBytes, SenderBudgetNumberExhausted, SenderBudgetOutputBlocked,
        SenderBudgetHeaderTail, SenderBudgetBodyTail};
    for (SenderRawBudgetCase scenario : budgets)
    {
        NetSenderAckDeadlineCase test;
        const bool ok = test.rawBudget(scenario);
        std::printf("SENDER_RAW_BUDGET scenario=%d %s\n", static_cast<int>(scenario), ok ? "PASS" : "FAIL");
        passed = ok && passed;
    }
    const uint32_t packets[] = {NET_LOCAL_OPEN, NET_LOCAL_DATA, NET_LOCAL_ACK};
    for (unsigned tls = 0; tls < 2; ++tls)
    {
        for (uint32_t kind : packets)
        {
            NetSenderTlsDeadlineCase observer;
            NetSenderAckDeadlineCase test;
            const bool ok = test.ipcRetry(tls != 0, kind, observer);
            std::printf("SENDER_IPC_RETRY tls=%u kind=%u %s\n", tls, kind, ok ? "PASS" : "FAIL");
            passed = ok && passed;
        }
    }
    for (unsigned mode = 0; mode < 10; ++mode)
    {
        NetSenderAckDeadlineCase test;
        if (!test.closeEnd(mode))
        {
            std::printf("Sender END failure mode=%u closed=%u reason=%d\n", mode, test.m_closed, test.m_reason);
            passed = false;
        }
    }
    if (passed)
    {
        std::puts("SENDER_END_RETRY slots=1 data_before_end=1 opening_ack=1 opening_data=1 reentrant_shutdown=1 deadline=1 PASS");
    }
    ProcessWork& receiver = ProcessWork::instance();
    if (!receiver.initReceive(kNetSenderLocalReceiveBytes, 32)) { return false; }
    const auto stop = [](ProcessWork* work) { work->uninitReceive(); };
    std::unique_ptr<ProcessWork, decltype(stop)> guard(&receiver, stop);
    for (unsigned expired = 0; expired < 2; ++expired)
    {
        NetSenderAckDeadlineCase test;
        const bool good = test.rawRefusal(expired != 0);
        std::printf("SENDER_RAW_REFUSAL expired=%u attempts=%u delivered=%u reason=%d %s\n",
            expired, test.m_attempts, test.m_records, test.m_reason, good ? "PASS" : "FAIL");
        passed = good && passed;
    }
    for (unsigned elapsed = 9; elapsed <= 11; ++elapsed)
    {
        for (unsigned ack = 1; ack <= 2; ++ack)
        {
            NetSenderAckDeadlineCase test;
            if (!test.start() || !test.active(elapsed, ack))
            {
                std::printf("Sender ACK failure elapsed=%u ack=%u closed=%u reason=%d\n", elapsed, ack, test.m_closed, test.m_reason);
                passed = false;
            }
        }
    }
    for (unsigned mode = 0; mode < 3; ++mode)
    {
        NetSenderAckDeadlineCase test;
        if (!test.start() || !test.drain(mode))
        {
            std::printf("Sender ACK drain failure mode=%u records=%u closed=%u reason=%d\n", mode, test.m_records, test.m_closed, test.m_reason);
            passed = false;
        }
    }
    return passed;
}

template struct NetServiceTestMember<SenderAckTransportState, &NetSenderLocal::m_state>;

NetSenderAckDeadlineCase::NetSenderAckDeadlineCase()
: m_state(m_inbox), m_recordSize(0), m_ready(0), m_records(0), m_closed(0), m_reason(NI_OK), m_valid(true), m_stopOnClose(false),
    m_refuse(false), m_attempts(0), m_recordDelay(0), m_afterDelay(0), m_closeInRecord(false)
{
}

void NetSenderAckDeadlineCase::onRawLocalReady(uint64_t id, int32_t pid)
{
    m_valid = m_valid && id == 1 && pid == m_state.m_pid;
    ++m_ready;
}

bool NetSenderAckDeadlineCase::onRawLocalRecord(uint64_t id, const NetInterfaceTunnelRecord& record)
{
    m_valid = m_valid && id == 1 && !m_closed && record.m_kind == NI_TUNNEL_BYTES && record.m_channel == 9 &&
        record.m_product == 7 && record.m_size == 1 && record.m_data && record.m_data[0] == 0x5a;
    ++m_attempts;
    if (m_refuse) { return false; }
    ++m_records;
    if (m_recordDelay)
    {
        CSystem::Sleep(m_recordDelay);
        m_afterDelay = NetInterface::monotonicMilliseconds();
        if (m_closeInRecord) { m_state.close(id, NI_CANCELLED); }
    }
    return true;
}

void NetSenderAckDeadlineCase::onRawLocalClosed(uint64_t id, int32_t reason)
{
    m_valid = m_valid && id == 1;
    ++m_closed;
    m_reason = reason;
    if (m_stopOnClose)
    {
        m_valid = m_valid && m_state.m_peers.find(id) == m_state.m_peers.end();
        m_state.shutdown();
    }
}

bool NetSenderAckDeadlineCase::prepare(unsigned count)
{
    const uint8_t data = 0x5a;
    NetInterfaceTunnelRecord record = {};
    record.m_kind = NI_TUNNEL_BYTES;
    record.m_channel = 9;
    record.m_product = 7;
    record.m_data = &data;
    record.m_size = 1;
    if (NetInterfaceTunnel::encode(record, m_record, sizeof(m_record), m_recordSize) != NI_OK) { return false; }
    m_state.m_now = NetInterface::monotonicMilliseconds();
    m_state.m_policy.m_ackTimeoutMs = 10;
    m_state.m_policy.m_drainTimeoutMs = 20;
    m_state.m_rawListener = this;
    NetObjectReference<NetSenderLocalPeer> entry;
    if (m_state.preparePeers(1) != NI_OK || m_state.m_peerPool->create(entry) != NI_OK) { return false; }
    entry->m_local[0] = 13;
    entry->m_remote[0] = 29;
    entry->m_remoteKnown = true;
    entry->m_rawDecoder.reset(new NetInterfaceTunnel());
    entry->m_pid = m_state.m_pid;
    if (entry->m_sender.open(entry->m_pid, m_state.m_pid, 16440) != NET_SENDER_IPC_ACCEPTED) { return false; }
    for (unsigned i = 0; i < count; ++i)
    {
        NetSenderLocalChunk chunk;
        if (chunk.m_bytes.allocate(*m_state.m_outputPool, m_recordSize) != NI_OK) { return false; }
        std::memcpy(chunk.m_bytes.data(), m_record, m_recordSize);
        entry->m_rawOutput.push_back(std::move(chunk));
    }
    m_state.m_peers.insert(std::make_pair(UINT64_C(1), std::move(entry)));
    return true;
}

bool NetSenderAckDeadlineCase::start()
{
    if (!prepare(2)) { return false; }
    m_state.m_policy.m_ackTimeoutMs = 60000;
    NetSenderLocalPeer& peer = *m_state.m_peers.begin()->second;
    const uint64_t startTime = NetInterface::monotonicMilliseconds();
    do
    {
        m_state.pump(1, peer);
        if (peer.m_window.outstanding() == 2)
        {
            // 固定后续 ACK 判据的开始时刻，并单独核对真实首包的发布时间。
            const bool published = peer.m_ackTime >= startTime && peer.m_ackTime <= NetInterface::monotonicMilliseconds();
            peer.m_ackTime = 1000;
            m_state.m_policy.m_ackTimeoutMs = 10;
            return m_valid && m_ready == 1 && peer.m_phase == NET_LOCAL_ACTIVE && published;
        }
        CSystem::Sleep(1);
    } while (peer.m_phase == NET_LOCAL_ACTIVE && NetInterface::monotonicMilliseconds() - startTime < 3000);
    return false;
}

bool NetSenderAckDeadlineCase::receive(uint32_t kind, uint64_t number, bool wrongPid, uint8_t target)
{
    NetSenderLocalPacketView packet = {};
    packet.m_kind = kind;
    packet.m_packet = number;
    packet.m_source[0] = 29;
    packet.m_target[0] = target;
    if (kind == NET_LOCAL_DATA) { packet.m_data = m_record; packet.m_size = m_recordSize; }
    NetSenderLocalInput input;
    input.m_pid = wrongPid ? (m_state.m_pid == 1 ? 2 : 1) : m_state.m_pid;
    input.m_peer = 1;
    const uint32_t size = 56 + packet.m_size;
    uint32_t required = 0;
    if (input.m_bytes.allocate(*m_state.m_outputPool, size) != NI_OK ||
        NetSenderLocalPacket::encode(packet, input.m_bytes.data(), size, required) != NI_OK || required != size) { return false; }
    m_state.accept(input);
    return true;
}

bool NetSenderAckDeadlineCase::takePacket(ProcessWorkReceiveQueue& queue, uint32_t kind)
{
    char* packet = nullptr;
    if (!queue.take(&packet, 0)) { return false; }
    int32_t header[3] = {};
    std::memcpy(header, packet, sizeof(header));
    NetSenderLocalPacketView view = {};
    NetSenderLocalInput input;
    input.m_peer = 1;
    input.m_pid = header[0];
    const bool valid = input.m_pid == m_state.m_pid && header[1] == NET_SENDER_LOCAL_MESSAGE && header[2] >= 56 &&
        NetSenderLocalPacket::parse(reinterpret_cast<const uint8_t*>(packet + 12), header[2], view) == NI_OK &&
        view.m_kind == kind && input.m_bytes.allocate(*m_state.m_outputPool, header[2]) == NI_OK;
    if (valid) { std::memcpy(input.m_bytes.data(), packet + 12, header[2]); }
    queue.release(packet);
    if (valid) { m_state.accept(input); }
    return valid;
}

bool NetSenderAckDeadlineCase::rawRefusal(bool expired)
{
    if (!prepare(0)) { return false; }
    NetSenderLocalPeer& peer = *m_state.m_peers.begin()->second;
    m_state.m_policy.m_backpressureMs = expired ? 1 : 5000;
    m_state.m_now = NetInterface::monotonicMilliseconds();
    m_refuse = true;
    if (!receive(NET_LOCAL_DATA, 1) || !receive(NET_LOCAL_DATA, 2)) { return false; }
    m_state.pump(1, peer);
    if (m_attempts != 1 || m_records || peer.m_phase != NET_LOCAL_ACTIVE) { return false; }
    if (expired) { CSystem::Sleep(32); }
    m_refuse = false;
    m_state.m_now = NetInterface::monotonicMilliseconds();
    m_state.pump(1, peer);
    if (!expired) { return m_attempts == 3 && m_records == 2 && peer.m_phase == NET_LOCAL_ACTIVE; }
    m_state.close(1, NI_CANCELLED);
    m_state.shutdown();
    return m_attempts == 1 && finalized(NI_TIMEOUT, 0);
}

template struct NetServiceTestMember<SenderWindowSentNumber, &NetSenderLocalWindow::m_sent>;

bool NetSenderAckDeadlineCase::rejectsExhaustedRecord(NetSenderLocal& transport, uint64_t id,
    const NetInterfaceTunnelRecord& record)
{
    NetSenderLocalState& state = *(transport.*netServiceTestMember(SenderAckTransportState()));
    const auto entry = state.m_peers.find(id);
    if (entry == state.m_peers.end()) { return false; }
    NetSenderLocalPeer& peer = *entry->second;
    uint64_t& sent = peer.m_window.*netServiceTestMember(SenderWindowSentNumber());
    const uint64_t original = sent;
    const size_t queued = peer.m_rawOutput.size();
    sent = UINT64_MAX;
    const int32_t result = transport.sendRecord(id, record);
    sent = original;
    return result == NI_LIMIT_EXCEEDED && peer.m_rawOutput.size() == queued;
}

bool NetSenderAckDeadlineCase::rawBudget(SenderRawBudgetCase scenario)
{
    ProcessWorkChannel wire;
    ProcessWorkReceiveQueue queue;
    std::atomic<int32_t> full(0);
    if (!wire.openReceiver(kNetSenderLocalReceiveBytes, scenario == SenderBudgetOutputBlocked ? 1 : 8, 0, 0, 0, 0)) { return false; }
    wire.publish();
    const bool output = scenario == SenderBudgetOutputSteps || scenario == SenderBudgetOutputBytes || scenario == SenderBudgetNumberExhausted || scenario == SenderBudgetOutputBlocked;
    if (!prepare(output ? (scenario == SenderBudgetOutputBytes ? 1 : 2) : 0)) { return false; }
    NetSenderLocalPeer& peer = *m_state.m_peers.begin()->second;
    // 完成真实 IPC 首次生产者登记并清空预备包，后续观测只反映该场景本身。
    int32_t sent = m_state.transmit(peer, NET_LOCAL_ACK, 99, nullptr, 0);
    if (NetSenderIpcChannel::retryable(sent))
    {
        wire.pump(queue, full);
        sent = m_state.transmit(peer, NET_LOCAL_ACK, 99, nullptr, 0);
    }
    char* warmup = nullptr;
    if (sent != NET_SENDER_IPC_ACCEPTED || wire.pump(queue, full) != 1 || !queue.take(&warmup, 0)) { return false; }
    queue.release(warmup);
    m_state.m_policy.m_peerSteps = scenario == SenderBudgetOutputBytes ? 4 : 1;
    m_state.m_policy.m_ackTimeoutMs = 10000;
    m_state.m_policy.m_drainTimeoutMs = 10000;
    NetExecution execution;
    NetExecutionScope scope(execution);
    const auto pump = [&]() {
        execution.beginLocal();
        m_state.pump(1, peer);
        return execution.remainingWaitMs(100);
    };
    if (output)
    {
        if (scenario == SenderBudgetOutputBytes) { m_state.m_policy.m_outputBytes = m_recordSize - 1; }
        if (scenario == SenderBudgetNumberExhausted)
        {
            peer.m_window.*netServiceTestMember(SenderWindowSentNumber()) = UINT64_MAX - 1;
            if (peer.m_window.acknowledge(UINT64_MAX - 1) != NI_OK) { return false; }
        }
        const uint32_t first = pump();
        std::printf("SENDER_RAW_OUTPUT mode=%d after_first=%u\n", static_cast<int>(scenario), first);
        if (peer.m_window.outstanding() != 1 || peer.m_rawOutput.size() != 1) { return false; }
        if (scenario == SenderBudgetNumberExhausted)
        {
            if (first != 100 || peer.m_window.next() != 0 || pump() != 100 || peer.m_rawOutput.size() != 1 ||
                wire.pump(queue, full) != 1) { return false; }
            // 模拟末包在发布时即收到确认，使用同一单调时钟刻度。
            m_state.m_now = peer.m_ackTime;
            if (!receive(NET_LOCAL_ACK, UINT64_MAX)) { return false; }
            pump();
            return peer.m_phase == NET_LOCAL_CLOSED && finalized(NI_LIMIT_EXCEEDED, 0);
        }
        if (scenario == SenderBudgetOutputBlocked)
        {
            const uint64_t at = NetInterface::monotonicMilliseconds();
            const uint32_t blocked = pump();
            std::printf("SENDER_RAW_OUTPUT_FULL wait=%u\n", blocked);
            if (blocked > 1 || (!blocked && at == NetInterface::monotonicMilliseconds()) ||
                peer.m_rawOutput.size() != 1 || peer.m_window.outstanding() != 1 || wire.pump(queue, full) != 1 ||
                !takePacket(queue, NET_LOCAL_DATA)) { return false; }
            return pump() == 100 && first == 0 && peer.m_window.outstanding() == 2 && peer.m_rawOutput.empty() &&
                wire.pump(queue, full) == 1 && takePacket(queue, NET_LOCAL_DATA) && wire.pump(queue, full) == 0;
        }
        if (scenario == SenderBudgetOutputBytes && peer.m_rawOutput.front().m_offset != m_recordSize - 1) { return false; }
        return first == 0 && pump() == 100 && peer.m_window.outstanding() == 2 && peer.m_rawOutput.empty() &&
            wire.pump(queue, full) == 2;
    }
    if (scenario == SenderBudgetHeaderTail || scenario == SenderBudgetBodyTail)
    {
        if (!receive(NET_LOCAL_DATA, 1)) { return false; }
        const uint8_t tail[] = {0x41, 0x42, 0x43};
        NetInterfaceTunnelRecord record = {};
        record.m_kind = NI_TUNNEL_BYTES;
        record.m_product = 7;
        record.m_channel = 9;
        record.m_data = tail;
        record.m_size = sizeof(tail);
        if (NetInterfaceTunnel::encode(record, m_record, sizeof(m_record), m_recordSize) != NI_OK ||
            m_recordSize != NET_INTERFACE_TUNNEL_HEADER_SIZE + sizeof(tail) || std::memcmp(m_record, "NTW3", 4) != 0)
        {
            return false;
        }
        m_recordSize = scenario == SenderBudgetHeaderTail ? NET_INTERFACE_TUNNEL_HEADER_SIZE - 1 : m_recordSize - 1;
        if (!receive(NET_LOCAL_DATA, 2) || !receive(NET_LOCAL_END, 0) || m_records || m_closed ||
            peer.m_input.size() != 2 || peer.m_phase != NET_LOCAL_ENDED || m_state.m_peerPool->statistics().occupied != 1)
        {
            return false;
        }
        // 完整前缀、截断后缀和END已经全部抵达；一轮一步验证交付不会被终态越过。
        for (unsigned step = 0; step < 8 && peer.m_phase != NET_LOCAL_CLOSED; ++step)
        {
            pump();
            if (!m_valid || m_records > 1 || m_closed) { return false; }
        }
        if (peer.m_phase != NET_LOCAL_CLOSED || m_records != 1 || m_attempts != 1 || !finalized(NI_TRUNCATED, 1) ||
            m_state.m_peerPool->statistics().occupied != 0)
        {
            return false;
        }
        if (!receive(NET_LOCAL_END, 0) || !finalized(NI_TRUNCATED, 1)) { return false; }
        for (uint32_t sizeClass = 0; sizeClass < 5; ++sizeClass)
        {
            if (m_state.m_outputPool->statistics(sizeClass).occupied != 0) { return false; }
        }
        std::printf("SENDER_NTW3_TAIL header=%u supplied=%u prefix=%u closed=%u reason=%d occupied=0 PASS\n",
            scenario == SenderBudgetHeaderTail ? 1U : 0U, m_recordSize, m_records, m_closed, m_reason);
        return true;
    }
    if (scenario == SenderBudgetPartial)
    {
        m_recordSize = 1;
        if (!receive(NET_LOCAL_DATA, 1) || pump() != 100 || !peer.m_input.empty() || m_records ||
            !receive(NET_LOCAL_END, 0)) { return false; }
        pump();
        return finalized(NI_TRUNCATED, 0);
    }
    if (!receive(NET_LOCAL_DATA, 1) || !receive(NET_LOCAL_DATA, 2) ||
        (scenario == SenderBudgetEnded && !receive(NET_LOCAL_END, 0))) { return false; }
    const uint32_t feedFirst = pump();
    if (m_records || peer.m_input.size() != 1) { return false; }
    if (scenario == SenderBudgetRefused)
    {
        m_refuse = true;
        const uint32_t refused = pump();
        std::printf("SENDER_RAW_INPUT_REFUSED wait=%u\n", refused);
        if (refused != 100 || m_attempts != 1 || m_records || peer.m_input.size() != 1) { return false; }
        m_refuse = false;
    }
    const uint32_t deliverFirst = pump();
    if (m_records != 1) { return false; }
    const uint32_t feedSecond = pump();
    if (m_records != 1 || !peer.m_input.empty()) { return false; }
    const uint32_t afterDelivery = pump();
    std::printf("SENDER_RAW_INPUT mode=%d waits=%u,%u,%u,%u\n", static_cast<int>(scenario),
        feedFirst, deliverFirst, feedSecond, afterDelivery);
    if (feedFirst || deliverFirst || feedSecond || m_records != 2 || !m_valid || m_closed) { return false; }
    if (scenario != SenderBudgetEnded) { return afterDelivery == 100; }
    if (afterDelivery != 0) { return false; }
    pump();
    return finalized(NI_OK, 2);
}

bool NetSenderAckDeadlineCase::ipcRetry(bool tls, uint32_t kind, NetSenderLocalListener& observer)
{
    ProcessWorkChannel wire;
    ProcessWorkReceiveQueue queue;
    std::atomic<int32_t> full(0);
    if (!wire.openReceiver(kNetSenderLocalReceiveBytes, 1, 0, 0, 0, 0)) { return false; }
    wire.publish();
    const bool ack = kind == NET_LOCAL_ACK;
    if (!prepare(tls || ack ? 0 : 1)) { return false; }
    NetSenderLocalPeer& peer = *m_state.m_peers.begin()->second;
    // 用同一生产者先发布一个不同编号的包，直到显式 pump 接收器前都保持物理槽占用。
    int32_t sent = m_state.transmit(peer, NET_LOCAL_ACK, 99, nullptr, 0);
    if (NetSenderIpcChannel::retryable(sent))
    {
        wire.pump(queue, full);
        sent = m_state.transmit(peer, NET_LOCAL_ACK, 99, nullptr, 0);
    }
    if (sent != NET_SENDER_IPC_ACCEPTED) { return false; }
    peer.m_remoteKnown = kind != NET_LOCAL_OPEN;
    std::vector<uint8_t> payload;
    if (tls)
    {
        m_state.m_rawListener = nullptr;
        m_state.m_listener = &observer;
        // 客户端会产生 ClientHello；服务端接收一个 TLS 头字节可触发 ACK 且无需发送握手应答。
        peer.m_connection.reset(new NetInterfaceConnection(NetInterfaceTlsTestPair::options(ack, ack ? nullptr : "localhost")));
        if (peer.m_connection->progress(m_state.m_now) < 0) { return false; }
        if (ack) { m_record[0] = 22; m_recordSize = 1; }
        else
        {
            const uint8_t* bytes = nullptr;
            uint32_t size = 0;
            if (peer.m_connection->peekOutput(bytes, size) < 0 || !size) { return false; }
            payload.assign(bytes, bytes + size);
        }
    }
    else if (!ack) { payload.assign(m_record, m_record + m_recordSize); }
    if (ack && !receive(NET_LOCAL_DATA, 1)) { return false; }
    NetExecution execution;
    NetExecutionScope scope(execution);
    m_state.pump(1, peer);
    uint32_t wait = 0;
    for (unsigned attempt = 0; attempt < 32; ++attempt)
    {
        // 取与查询同一时钟刻度内的观测，避免调度切换被误判为零等待忙轮询。
        execution.beginLocal();
        const uint64_t before = NetInterface::monotonicMilliseconds();
        m_state.pump(1, peer);
        wait = execution.remainingWaitMs(100);
        if (wait || NetInterface::monotonicMilliseconds() == before) { break; }
    }
    std::printf("SENDER_IPC_WAIT tls=%u kind=%u wait=%u\n", tls ? 1U : 0U, kind, wait);
    if (wait != 1 || peer.m_window.outstanding() != 0 || peer.m_ackPending != (ack ? 1U : 0U)) { return false; }
    const auto take = [&](uint32_t expectedKind, uint64_t number, const std::vector<uint8_t>& expected) {
        if (wire.pump(queue, full) != 1) { return false; }
        char* packet = nullptr;
        if (!queue.take(&packet, 0)) { return false; }
        int32_t header[3] = {};
        std::memcpy(header, packet, sizeof(header));
        NetSenderLocalPacketView view = {};
        const bool ok = header[0] == m_state.m_pid && header[1] == NET_SENDER_LOCAL_MESSAGE && header[2] >= 56 &&
            NetSenderLocalPacket::parse(reinterpret_cast<const uint8_t*>(packet + 12), header[2], view) == NI_OK &&
            view.m_kind == expectedKind && view.m_packet == number && view.m_size == expected.size() &&
            (expected.empty() || std::memcmp(view.m_data, expected.data(), expected.size()) == 0);
        queue.release(packet);
        return ok;
    };
    const std::vector<uint8_t> empty;
    if (!take(NET_LOCAL_ACK, 99, empty)) { return false; }
    m_state.pump(1, peer);
    if (!take(kind, 1, payload) || peer.m_ackPending || peer.m_window.outstanding() != (ack ? 0U : 1U)) { return false; }
    m_state.pump(1, peer);
    return wire.pump(queue, full) == 0 && peer.m_phase == NET_LOCAL_ACTIVE && !m_closed;
}

bool NetSenderAckDeadlineCase::callbackAck(bool published)
{
    ProcessWorkChannel wire;
    ProcessWorkReceiveQueue queue;
    std::atomic<int32_t> full(0);
    if (!wire.openReceiver(kNetSenderLocalReceiveBytes, 4, 0, 0, 0, 0)) { return false; }
    wire.publish();
    if (!prepare(1)) { return false; }
    NetSenderLocalPeer& peer = *m_state.m_peers.begin()->second;
    int32_t warm = m_state.transmit(peer, NET_LOCAL_ACK, 99, nullptr, 0);
    if (NetSenderIpcChannel::retryable(warm))
    {
        wire.pump(queue, full);
        warm = m_state.transmit(peer, NET_LOCAL_ACK, 99, nullptr, 0);
    }
    if (warm != NET_SENDER_IPC_ACCEPTED || wire.pump(queue, full) != 1) { return false; }
    char* packet = nullptr;
    if (!queue.take(&packet, 0)) { return false; }
    queue.release(packet);
    m_state.m_policy.m_ackTimeoutMs = 200;
    m_state.m_now = NetInterface::monotonicMilliseconds();
    if (published)
    {
        m_state.pump(1, peer);
        if (peer.m_window.outstanding() != 1) { return false; }
    }
    if (!receive(NET_LOCAL_DATA, 1)) { return false; }
    m_recordDelay = m_state.m_policy.m_ackTimeoutMs + 60;
    m_state.m_started = true;
    m_state.poll();
    if (!m_afterDelay || m_records != 1 || !m_valid) { return false; }
    if (published) { return finalized(NI_TIMEOUT, 1); }
    return !m_closed && !m_state.m_peers.empty() && peer.m_phase == NET_LOCAL_ACTIVE &&
        peer.m_window.outstanding() == 1 && peer.m_ackTime >= m_afterDelay;
}

bool NetSenderAckDeadlineCase::callbackClose()
{
    ProcessWorkChannel wire;
    ProcessWorkReceiveQueue queue;
    std::atomic<int32_t> full(0);
    if (!wire.openReceiver(kNetSenderLocalReceiveBytes, 1, 0, 0, 0, 0)) { return false; }
    wire.publish();
    NetSenderAckDeadlineCase other;
    if (!prepare(1) || !other.prepare(0)) { return false; }
    NetSenderLocalPeer& peer = *m_state.m_peers.begin()->second;
    m_state.m_policy.m_ackTimeoutMs = 5000;
    m_state.m_policy.m_drainTimeoutMs = 250;
    m_state.m_now = NetInterface::monotonicMilliseconds();
    m_state.pump(1, peer);
    wire.pump(queue, full);
    m_state.pump(1, peer);
    if (peer.m_window.outstanding() != 1 || !receive(NET_LOCAL_DATA, 1)) { return false; }
    m_closeInRecord = true;
    m_recordDelay = m_state.m_policy.m_drainTimeoutMs + 60;
    m_state.m_started = true;
    m_state.poll();
    if (!m_afterDelay || m_closed || m_state.m_peers.empty() || !peer.m_endPending) { return false; }
    const bool fullGrace = peer.m_drainSince >= m_afterDelay;
    if (wire.pump(queue, full) != 1 || !other.takePacket(queue, NET_LOCAL_DATA)) { return false; }
    m_state.poll();
    const bool delivered = wire.pump(queue, full) == 1 && other.takePacket(queue, NET_LOCAL_END);
    return fullGrace && delivered && finalized(NI_CANCELLED, 1) && wire.pump(queue, full) == 0;
}

bool NetSenderAckDeadlineCase::closeEnd(unsigned mode)
{
    // 测试进程独占已发布的接收器，每次显式 pump 才归还一个物理槽，保持 PID 存活。
    ProcessWorkChannel wire;
    ProcessWorkReceiveQueue queue;
    std::atomic<int32_t> full(0);
    if (!wire.openReceiver(kNetSenderLocalReceiveBytes, 1, 0, 0, 0, 0)) { return false; }
    wire.publish();
    NetSenderAckDeadlineCase other;
    if (!prepare(1) || !other.prepare(0)) { return false; }
    NetSenderLocalPeer& local = *m_state.m_peers.begin()->second;
    NetSenderLocalPeer& remote = *other.m_state.m_peers.begin()->second;
    const bool opening = (mode >= 3 && mode <= 6) || mode == 9;
    m_stopOnClose = mode == 0;
    local.m_remoteKnown = !opening;
    remote.m_local[0] = 29;
    remote.m_remote[0] = 13;
    if (mode != 6)
    {
        // 第一次发布登记生产者；接收端批准后同一数据片填满唯一槽。
        m_state.pump(1, local);
        wire.pump(queue, full);
        m_state.pump(1, local);
        if (local.m_window.outstanding() != 1) { return false; }
    }
    m_state.m_polling = true;
    NetExecution execution;
    NetExecutionScope scope(execution);
    execution.beginLocal();
    const uint64_t beforeClose = NetInterface::monotonicMilliseconds();
    m_state.close(1, NI_OK);
    m_state.close(1, NI_TIMEOUT);
    m_state.collect();
    if (mode == 6) { return m_closed == 1 && m_reason == NI_OK && m_ready == 0 && m_state.m_peers.empty(); }
    if (m_closed || m_state.m_peers.empty())
    {
        if (wire.pump(queue, full) == 1 && other.takePacket(queue, opening ? NET_LOCAL_OPEN : NET_LOCAL_DATA))
        {
            std::printf("Sender END lost mode=%u prefix=1 end=%d\n", mode, wire.pump(queue, full));
        }
        return false;
    }
    // 对端释放槽没有反向消息，事件循环必须在 20 毫秒截止前再次醒来。
    const uint32_t wait = execution.remainingWaitMs(100);
    if (wait > 10 || (wait == 0 && NetInterface::monotonicMilliseconds() - beforeClose < 10)) { return false; }
    m_state.m_now = local.m_drainSince + 19;
    m_state.pump(1, local);
    m_state.collect();
    if (m_closed || m_state.m_peers.empty()) { return false; }
    if (mode == 7 || mode == 9)
    {
        wire.stop();
        m_state.pump(1, local);
        return finalized(NI_OK, 0);
    }
    if (mode == 1 || mode == 5 || mode == 2)
    {
        if (mode == 2) { m_state.shutdown(); }
        else { m_state.m_now = local.m_drainSince + 20; m_state.pump(1, local); }
        return finalized(NI_OK, 0) && wire.pump(queue, full) == 1 &&
            other.takePacket(queue, opening ? NET_LOCAL_OPEN : NET_LOCAL_DATA) && wire.pump(queue, full) == 0;
    }
    if (wire.pump(queue, full) != 1 || !other.takePacket(queue, opening ? NET_LOCAL_OPEN : NET_LOCAL_DATA)) { return false; }
    if (mode == 8)
    {
        if (!receive(NET_LOCAL_END, 0)) { return false; }
        m_state.pump(1, local);
        return finalized(NI_OK, 0) && wire.pump(queue, full) == 0;
    }
    if (opening)
    {
        if (!receive(NET_LOCAL_ACK, 2) || !receive(NET_LOCAL_DATA, 2) || !receive(NET_LOCAL_ACK, 1, true) ||
            !receive(NET_LOCAL_ACK, 1, false, 14) || local.m_remoteKnown) { return false; }
        const uint32_t kind = mode == 3 ? NET_LOCAL_ACK : NET_LOCAL_DATA;
        const uint8_t* bytes = mode == 3 ? nullptr : m_record;
        const uint32_t size = mode == 3 ? 0 : m_recordSize;
        int32_t sent = other.m_state.transmit(remote, kind, 1, bytes, size);
        if (NetSenderIpcChannel::retryable(sent))
        {
            wire.pump(queue, full);
            sent = other.m_state.transmit(remote, kind, 1, bytes, size);
        }
        if (sent != NET_SENDER_IPC_ACCEPTED || wire.pump(queue, full) != 1 || !takePacket(queue, kind)) { return false; }
    }
    m_state.pump(1, local);
    if (!finalized(NI_OK, 0) || wire.pump(queue, full) != 1 || !other.takePacket(queue, NET_LOCAL_END)) { return false; }
    other.m_state.pump(1, remote);
    return other.finalized(NI_OK, 1) && wire.pump(queue, full) == 0 && (!m_stopOnClose || m_state.m_stopping);
}

bool NetSenderAckDeadlineCase::active(uint32_t elapsed, uint64_t ack)
{
    NetSenderLocalPeer& peer = *m_state.m_peers.begin()->second;
    m_state.m_now = 1000 + elapsed;
    if (!receive(NET_LOCAL_ACK, ack)) { return false; }
    const bool timely = elapsed < 10;
    const bool preserved = peer.m_phase == NET_LOCAL_ACTIVE && peer.m_window.outstanding() == (timely ? 2 - ack : 2) &&
        peer.m_ackTime == (timely ? m_state.m_now : 1000);
    m_state.checkTransportDeadline(1, peer, m_state.m_now);
    if (!timely) { return finalized(NI_TIMEOUT, 0) && preserved; }
    if (!preserved || peer.m_phase != NET_LOCAL_ACTIVE || m_closed) { return false; }
    // 完全确认后不再等待。部分确认后，重复编号 1 不能延长 1009 起算的期限。
    m_state.m_now = 1018;
    if (!receive(NET_LOCAL_ACK, ack) || peer.m_ackTime != 1009 || peer.m_window.outstanding() != 2 - ack) { return false; }
    m_state.checkTransportDeadline(1, peer, m_state.m_now);
    if (peer.m_phase != NET_LOCAL_ACTIVE) { return false; }
    m_state.m_now = 1019;
    m_state.checkTransportDeadline(1, peer, m_state.m_now);
    return ack == 1 ? finalized(NI_TIMEOUT, 0) : (peer.m_phase == NET_LOCAL_ACTIVE && !m_closed && !m_records && m_valid);
}

bool NetSenderAckDeadlineCase::drain(unsigned mode)
{
    NetSenderLocalPeer& peer = *m_state.m_peers.begin()->second;
    const uint64_t origin = NetInterface::monotonicMilliseconds();
    m_state.m_policy.m_drainTimeoutMs = 60000;
    // ACK 恰在当前时刻到期；真实 pump 时钟可以等于 origin，不能向状态注入未来时间。
    if (origin < m_state.m_policy.m_ackTimeoutMs) { return false; }
    const uint64_t acknowledgedAt = origin - m_state.m_policy.m_ackTimeoutMs;
    peer.m_ackTime = acknowledgedAt;
    m_state.m_now = origin;
    if (mode == 2)
    {
        peer.m_sender.close();
        m_state.pump(1, peer);
        if (peer.m_phase != NET_LOCAL_DRAINING || peer.m_drainSince < origin) { return false; }
    }
    if (!receive(NET_LOCAL_DATA, 1) || (mode == 1 && !receive(NET_LOCAL_END, 0))) { return false; }
    if (!receive(NET_LOCAL_ACK, 2)) { return false; }
    bool window = true;
    if (mode == 0)
    {
        window = peer.m_phase == NET_LOCAL_ACTIVE && peer.m_window.outstanding() == 2 && peer.m_ackTime == acknowledgedAt;
        if (!receive(NET_LOCAL_END, 0)) { return false; }
    }
    else
    {
        window = peer.m_window.outstanding() == 0 && peer.m_ackTime == origin && peer.m_drainSince >= origin;
    }
    m_state.pump(1, peer);
    if (mode != 2) { return finalized(NI_OK, 1) && window; }
    m_state.m_policy.m_drainTimeoutMs = 20;
    m_state.checkTransportDeadline(1, peer, peer.m_drainSince + 19);
    if (!window || m_records != 1 || peer.m_phase != NET_LOCAL_DRAINING || m_closed) { return false; }
    m_state.checkTransportDeadline(1, peer, peer.m_drainSince + 20);
    return finalized(NI_TRUNCATED, 1);
}

bool NetSenderAckDeadlineCase::finalized(int32_t reason, unsigned records)
{
    m_state.collect();
    m_state.collect();
    return m_valid && m_ready == 1 && m_records == records && m_closed == 1 && m_reason == reason && m_state.m_peers.empty();
}