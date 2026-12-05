#include "NetSenderLinkOrderCase.h"

#include "NetSenderLinkIdentityCase.h"
#include "NetSenderTlsDeadlineCase.h"
#include "NetSenderManagedAccountCase.h"
#include "NetSenderServiceWhiteBoxCases.h"
#include "NetSender/NetSenderLinkState.h"
#include "../../NetGatewayTest/NetGatewayTest/NetSenderServiceGatewayTest.h"
#include "NetServiceTestAccess.h"
#include "../../NetGatewayTest/NetGatewayTest/NetInterfaceTlsTestCases.h"
#include "CStringManager/CStringManagerAPI.h"
#include <memory>
#ifdef _WIN32
#include <windows.h>
#endif

#include "NetSenderTestTemp.h"

SenderOrderInbox::SenderOrderInbox()
: m_command(0), m_capture(false), m_wire(0)
{
}

void SenderOrderInbox::receive(int32_t pid, const char* bytes, int32_t size, MessageType type)
{
    NetSenderLocalInbox::receive(pid, bytes, size, type);
    if (type == MessageType::MESSAGE && size == 4 && bytes && std::memcmp(bytes, "NSO", 3) == 0)
    {
        m_command.store(bytes[3]);
    }
    if (!m_capture.load() || static_cast<int32_t>(type) != NET_SENDER_LOCAL_MESSAGE || size < 56) { return; }
    NetSenderLocalPacketView packet = {};
    if (NetSenderLocalPacket::parse(reinterpret_cast<const uint8_t*>(bytes), size, packet) != NI_OK ||
        packet.m_kind != NET_LOCAL_DATA) { return; }
    NetInterfaceTunnel decoder;
    NetInterfaceTunnelRecord record = {};
    uint32_t consumed = 0;
    if (decoder.feed(packet.m_data, packet.m_size, consumed) == NI_READY && consumed == packet.m_size &&
        decoder.peek(record) == NI_READY)
    {
        // 本用例的两个小记录各自装入一个本地 IPC 消息，不测量吞吐。
        const int tag = record.m_kind == NI_TUNNEL_BYTES ? 1 : record.m_kind == NI_TUNNEL_CONTROL ? 2 : 9;
        m_wire.store(m_wire.load() * 10 + tag);
    }
}

SenderOrderReceiver::SenderOrderReceiver(SenderOrderInbox& inbox)
{
    ProcessWork& work = NetSender::backend().processWork();
    if (!work.addProcessReceiveCallback(&inbox)) { throw std::runtime_error("order register inbox"); }
    if (!work.initReceive(kNetSenderLocalReceiveBytes, 16))
    {
        work.uninitReceive();
        throw std::runtime_error("order start inbox");
    }
}

SenderOrderReceiver::~SenderOrderReceiver()
{
    NetSender::backend().processWork().uninitReceive();
}

// 仅用于登记本轮测试服务的公开样本。
static const uint8_t kDirectStopSecret[32] = {47};

void SenderDirectStopProbe::onLocalReady(uint64_t, int32_t)
{

}

void SenderDirectStopProbe::onLocalClosed(uint64_t, int32_t)
{

}

bool SenderDirectStopProbe::onLocalFrame(uint64_t peer, const NetInterfaceFrame& frame)
{
    if (frame.m_kind == NI_CANCEL)
    {
        return true;
    }
    uint32_t limit = 0;
    NetInterfaceFrame reply = {7, 19, 3, NI_HELLO_REPLY, 0, nullptr};
    NetInterfaceOrigin origin = {};
    origin.m_platform = 1;
    origin.m_endpoint = 47;
    origin.m_device[0] = 1;
    uint8_t bytes[32] = {};
    NetInterfaceFrame event = {7, 29, 37, NI_EVENT, 0, bytes};
    if (NetInterfaceService::authenticate(frame, kDirectStopSecret, limit) != NI_OK) { return false; }
    if (limit == 31) { return true; } // 等待登记超时的场景只接纳 HELLO。
    return limit == 32 &&
        NetInterfaceService::wrap(origin, nullptr, 0, bytes, sizeof(bytes), event.m_payloadSize) == NI_OK &&
        m_server->send(peer, reply) == NI_OK && m_server->send(peer, event) == NI_OK;
}

void SenderDirectStopProbe::onServiceReady(uint64_t endpoint)
{
    ++m_ready;
    const NetInterfaceFrame cancel = {7, 23, 37, NI_CANCEL, 0, nullptr};
    m_valid = m_valid && endpoint == 19 && m_service->endpoint() == endpoint && m_service->send(cancel) == NI_OK;
    if (m_at == SenderStopReady)
    {
        m_service->shutdown();
        m_valid = m_valid && m_closed == 0 && m_service->endpoint() == 0 && m_service->send(cancel) == NI_INVALID_STATE;
    }
}

bool SenderDirectStopProbe::onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin)
{
    ++m_frames;
    m_valid = m_valid && frame.m_kind == NI_EVENT && frame.m_requestId == 29 && origin.m_endpoint == 47;
    if (m_at == SenderStopFrame)
    {
        m_service->shutdown();
        m_valid = m_valid && m_closed == 0 && m_service->endpoint() == 0 && m_service->send(frame) == NI_INVALID_STATE;
    }
    return true;
}

void SenderDirectStopProbe::onServiceClosed(int32_t reason)
{
    ++m_closed;
    m_valid = m_valid && reason == (m_at == SenderRegistrationTimeout ? NI_TIMEOUT : NI_CANCELLED) && m_service->endpoint() == 0;
    m_service->shutdown();
    throw std::runtime_error("direct stop listener");
}

SenderDirectStopProbe::SenderDirectStopProbe()
: m_server(nullptr), m_service(nullptr), m_at(SenderStopOutside), m_ready(0), m_frames(0), m_closed(0), m_valid(true)
{

}

bool SenderDirectStopProbe::run(NetSenderLocalInbox& inbox, int32_t pid, SenderDirectStopAt at)
{
    m_at = at;
    const NetInterfaceFrame cancel = {7, 23, 37, NI_CANCEL, 0, nullptr};
    {
        NetExecution execution;
        NetExecutionScope scope(execution);
        NetSenderService service(inbox);
        m_service = &service;
        if (service.poll() || service.send(cancel) != NI_INVALID_STATE)
        {
            return false;
        }
        NetSenderServiceConfig config;
        const bool timeout = at == SenderRegistrationTimeout;
        if (timeout) { config.m_registrationMs = 200; }
        if (service.configure(config) != NI_OK) { return false; }
        const int32_t result = service.connect(at == SenderStopRejected ? 0 : pid, NetInterfaceTlsTestPair::options(false, "localhost"),
            7, kDirectStopSecret, this, timeout ? 31 : 32);
        if (result != (at == SenderStopRejected ? NI_INVALID_ARGUMENT : NI_OK))
        {
            return false;
        }
        const uint64_t start = NetInterface::monotonicMilliseconds();
        NetSenderServiceState& state = *(service.*netServiceTestMember(NetServiceTestServiceState()));
        bool bounded = false;
        uint32_t observedWait = 0;
        for (;;)
        {
            if (NetInterface::monotonicMilliseconds() - start >= 8000) { return false; }
            execution.begin();
            const bool active = service.poll();
            if (NetInterface::monotonicMilliseconds() - start >= 8000) { return false; }
            if (!active) { break; }
            if (timeout && state.m_deadline != 0 && !bounded)
            {
                observedWait = execution.remainingWaitMs(10000);
                // 忽略刚消费 IPC 触发的立即推进，在真正等待的一轮检查上界。
                if (observedWait != 0)
                {
                    bounded = observedWait <= config.m_registrationMs;
                    std::printf("SERVICE_DIRECT_REGISTER wait_ms=%u configured_ms=%u\n", observedWait, config.m_registrationMs);
                    m_valid = m_valid && bounded;
                    state.m_deadline = NetInterface::monotonicMilliseconds();
                }
            }
            if (at == SenderStopOutside && m_frames)
            {
                break;
            }
            CSystem::Sleep(1);
        }
        if (timeout) { m_valid = m_valid && bounded && !m_ready && !m_frames && m_closed == 1; }
        service.shutdown();
        m_valid = m_valid && m_closed == (at == SenderStopRejected ? 0U : 1U);
        service.shutdown();
        if (service.endpoint() != 0 || service.send(cancel) != NI_INVALID_STATE || service.poll())
        {
            return false;
        }
    }
    const unsigned expected = at == SenderStopRejected || at == SenderRegistrationTimeout ? 0 : 1;
    const bool passed = m_valid && m_ready == expected && m_closed == (at == SenderStopRejected ? 0U : 1U) &&
        m_frames == (at == SenderStopOutside || at == SenderStopFrame ? 1U : 0U);
    std::printf("SERVICE_DIRECT_STOP mode=%d ready=%u frames=%u closed=%u %s\n", static_cast<int>(at),
        m_ready, m_frames, m_closed, passed ? "PASS" : "FAIL");
    return passed;
}

NetSenderLinkOrderCase::NetSenderLinkOrderCase()
: m_peer(0), m_stage(0), m_seen(0), m_attempts(0), m_block(false), m_bad(false)
{
}

void NetSenderLinkOrderCase::onLinkReady(uint64_t peer, const NetInterfaceLinkPeer&)
{
    m_peer = peer;
}

void NetSenderLinkOrderCase::onLinkClosed(uint64_t, int32_t)
{
    m_peer = 0;
}

bool NetSenderLinkOrderCase::onLinkControl(uint64_t peer, const NetInterfaceFrame& frame)
{
    ProtoMessage message;
    uint64_t channel = 0;
    const bool credit = m_stage == 2 || m_stage == 5;
    const int32_t field = credit ? NI_GATEWAY_CREDIT_BYTES : NI_GATEWAY_REASON;
    uint64_t amount = 0;
    if (peer != m_peer || frame.m_kind != NI_EVENT || frame.m_requestId != 0 || !frame.m_payload ||
        frame.m_messageType != static_cast<uint32_t>(credit ? NI_GATEWAY_CREDIT : NI_GATEWAY_CHANNEL_CLOSE) ||
        !message.from(std::string(reinterpret_cast<const char*>(frame.m_payload), frame.m_payloadSize)) ||
        !NetInterfaceDirectory::number(message, NI_GATEWAY_CHANNEL, channel) || channel != m_stage ||
        !NetInterfaceDirectory::number(message, field, amount) || amount != (credit ? 256U : 0U))
    {
        m_bad = true;
    }
    m_seen = m_seen * 10 + 2;
    return true;
}

bool NetSenderLinkOrderCase::onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& record)
{
    ++m_attempts;
    if (peer != m_peer || record.m_kind != NI_TUNNEL_BYTES || record.m_channel != m_stage || record.m_product != 7 ||
        !record.m_data || record.m_size < 6 || record.m_data[0] != 22 || record.m_data[1] != 3 || record.m_data[5] != 1)
    {
        m_bad = true;
    }
    if (m_block) { return false; }
    m_seen = m_seen * 10 + 1;
    return true;
}

SenderSubmissionProbe::SenderSubmissionProbe() :
m_closeEarlier(nullptr), m_echo(nullptr), m_ready(0), m_received(0), m_closed(0), m_valid(true)
{

}

void SenderSubmissionProbe::onRawLocalReady(uint64_t, int32_t)
{
    ++m_ready;
}

bool SenderSubmissionProbe::onRawLocalRecord(uint64_t peer, const NetInterfaceTunnelRecord& record)
{
    ++m_received;
    m_valid = m_valid && record.m_kind == NI_TUNNEL_BYTES && record.m_channel == 9 && record.m_product == 7 &&
        record.m_size == 1 && record.m_data && record.m_data[0] == 0x5a;
    if (m_echo && m_valid)
    {
        m_valid = m_echo->sendRecord(peer, record) == NI_OK;
    }
    return true;
}

void SenderSubmissionProbe::onRawLocalClosed(uint64_t peer, int32_t)
{
    ++m_closed;
    if (m_closeEarlier && peer == 2)
    {
        m_closeEarlier->close(1, NI_CANCELLED);
    }
}

/** 检查收尾回调在本轮已略过的小编号上提交新的公开关闭
@param [in,out] execution 由当前测试独占的轮询执行器
@return 首轮立即要求续轮，且两轮分别仅通知一次终态时为 true
*/
static bool SubmissionDuringCollect(NetExecution& execution)
{
    NetSenderLocalInbox inbox;
    SenderSubmissionProbe observer;
    NetSenderLocal local(inbox);
    NetSenderLocalState& state = NetSenderManagedAccountCase::localState(local);
    state.m_rawListener = &observer;
    observer.m_closeEarlier = &local;
    if (state.preparePeers(2) != NI_OK) { return false; }
    for (uint64_t id = 1; id <= 2; ++id)
    {
        NetObjectReference<NetSenderLocalPeer> peer;
        if (state.m_peerPool->create(peer) != NI_OK) { return false; }
        state.m_peers.insert(std::make_pair(id, std::move(peer)));
    }
    local.close(2, NI_CANCELLED);
    execution.beginLocal();
    state.m_polling = true;
    state.collect();
    const uint32_t wait = execution.remainingWaitMs(100);
    const bool deferred = observer.m_closed == 1 && local.peerCount() == 1;
    state.collect();
    state.m_polling = false;
    std::printf("SENDER_LOCAL_REENTRANT wait=%u callbacks=%u\n", wait, observer.m_closed);
    return deferred && wait == 0 && observer.m_closed == 2 && !local.peerCount();
}

bool NetSenderLinkOrderCase::submitAfterPoll(SenderOrderInbox& inbox, int32_t pid)
{
    NetExecution execution;
    NetExecutionScope scope(execution);
    SenderSubmissionProbe observer;
    NetSenderLocal local(inbox);
    NetBufferPoolConfig output;
    output.m_classes[0].initialCapacity = output.m_classes[0].maximumCapacity = 1;
    check(local.configureOutputPool(output) == NI_OK, "submission one raw slot");
    uint64_t peer = 0;
    execution.beginLocal();
    check(local.connectRaw(0, CSystem::secureRandomBytesCallback, nullptr, &observer, peer) == NI_INVALID_ARGUMENT &&
        !peer && execution.remainingWaitMs(100) == 100, "rejected raw connect woke host");
    check(local.connectRaw(pid, CSystem::secureRandomBytesCallback, nullptr, &observer, peer) == NI_OK && peer, "submission connect raw");
    const uint32_t rawConnect = execution.remainingWaitMs(100);
    execution.beginLocal();
    check(local.poll() && observer.m_ready == 1 && !observer.m_received, "submission ready");
    const uint8_t payload = 0x5a;
    NetInterfaceTunnelRecord record = {};
    record.m_kind = NI_TUNNEL_BYTES;
    record.m_channel = 9;
    record.m_product = 7;
    record.m_data = &payload;
    record.m_size = 1;
    check(NetSenderAckDeadlineCase::rejectsExhaustedRecord(local, peer, record), "exhausted generation admits no new raw data");
    check(local.sendRecord(peer, record) == NI_OK, "submission after local poll");
    const uint32_t queued = execution.remainingWaitMs(100);
    execution.beginLocal();
    check(local.sendRecord(peer, record) == NI_LIMIT_EXCEEDED && execution.remainingWaitMs(100) == 100,
        "rejected raw submission woke host");
    until([&]() { local.poll(); return observer.m_received == 1; }, "submission echo");
    // 先前一轮已结束，再从宿主提交关闭。重复关闭不应安排另一项工作。
    execution.beginLocal();
    local.close(peer, NI_CANCELLED);
    const uint32_t rawClose = execution.remainingWaitMs(100);
    execution.beginLocal();
    local.close(peer, NI_TIMEOUT);
    check(execution.remainingWaitMs(100) == 100, "repeated close woke host");
    until([&]() { local.poll(); return observer.m_closed == 1; }, "submission close callback");
    check(local.peerCount() == 0 && observer.m_valid && observer.m_ready == 1 && observer.m_received == 1 &&
        local.sendRecord(peer, record) == NI_INVALID_STATE, "submission delivered once");
    local.shutdown();
    until([&]() { return inbox.m_command.load() == 'B'; }, "submission await paused peer");
    uint32_t endWait = 0;
    {
        SenderSubmissionProbe waiting;
        NetSenderLocal unconfirmed(inbox);
        NetSenderLocalPolicy policy;
        policy.m_drainTimeoutMs = 5000;
        check(unconfirmed.configurePolicy(policy) == NI_OK && unconfirmed.connectRaw(pid, CSystem::secureRandomBytesCallback,
            nullptr, &waiting, peer) == NI_OK, "unconfirmed OPEN connect");
        unconfirmed.poll();
        check(unconfirmed.sendRecord(peer, record) == NI_OK, "unconfirmed OPEN send");
        until([&]() { unconfirmed.poll(); return unconfirmed.outputState(peer) == NI_OK; }, "unconfirmed OPEN publish");
        execution.beginLocal();
        unconfirmed.close(peer, NI_CANCELLED);
        unconfirmed.close(peer, NI_TIMEOUT);
        endWait = execution.remainingWaitMs(6000);
        check(endWait > 0 && endWait <= policy.m_drainTimeoutMs / 2 && !waiting.m_closed, "pending END lost nonzero retry");
        unconfirmed.shutdown();
        check(waiting.m_closed == 1, "pending END terminal");
    }
    signal(pid, 'T');
    until([&]() { return inbox.m_command.load() == 'D'; }, "submission await TLS server");

    SenderDirectStopProbe direct;
    NetSenderLocal tls(inbox);
    execution.beginLocal();
    check(tls.connect(pid, NetInterfaceTlsTestPair::options(false, "localhost"), &direct, peer) == NI_OK && peer,
        "submission connect TLS");
    const uint32_t tlsConnect = execution.remainingWaitMs(100);
    execution.beginLocal();
    tls.close(peer, NI_CANCELLED); // 首包尚未发布，可以直接回收。
    const uint32_t tlsClose = execution.remainingWaitMs(100);
    tls.poll();
    check(!tls.peerCount(), "submission TLS generation released");
    std::printf("SENDER_LOCAL_SUBMIT raw_connect=%u queued=%u raw_close=%u tls_connect=%u tls_close=%u end_wait=%u echo=%u\n",
        rawConnect, queued, rawClose, tlsConnect, tlsClose, endWait, observer.m_received);
    const bool collected = SubmissionDuringCollect(execution);
    return !rawConnect && !queued && !rawClose && !tlsConnect && !tlsClose && collected;
}

int NetSenderLinkOrderCase::child(int32_t parent, const std::string& path)
{
    NetInterfaceLinkTestIdentity identity;
    check(parent > 0 && identity.loadUtf8(path.c_str()), "order child identity");
    NetSenderLinkIdentityCase listener;
    SenderOrderInbox inbox;
    SenderOrderReceiver receiver(inbox);
    NetSenderLink link(inbox);
    check(link.listen(identity.options(true), &listener) == NI_OK, "order child listen");
    listener.verifyStarts(link, inbox, identity, parent);
    signal(parent, 'L');
    until([&]() { link.poll(); return listener.m_peer != 0; }, "order child management ready");
    signal(parent, 'R');
    for (unsigned stage = 1; stage <= 5; ++stage)
    {
        until([&]() { link.poll(); return inbox.m_command.load() == static_cast<int>('0' + stage); }, "order child stage");
        const auto data = [&]() { sendBytes(link, listener.m_peer, stage, identity); };
        const auto control = [&]() { sendControl(link, listener.m_peer, stage); };
        if (stage == 2 || stage == 5)
        {
            control();
            if (stage == 2) { flush(link, listener.m_peer); }
            data();
        }
        else
        {
            data();
            if (stage != 4) { flush(link, listener.m_peer); }
            control();
        }
        flush(link, listener.m_peer);
    }
    until([&]() { link.poll(); return inbox.m_command.load() == 'P'; }, "order child pause");
    signal(parent, 'Z');
    until([&]() { return inbox.m_command.load() == 'X'; }, "order child completion");
    listener.verifyStop();
    // 用原宿主身份重启独立监听实例，重新验证证书与私钥配对。
    NetSenderLink restarted(inbox);
    check(restarted.listen(identity.options(true), &listener) == NI_OK, "host identity could not start a new listener");
    restarted.shutdown();
    {
        SenderSubmissionProbe observer;
        NetSenderLocal echo(inbox);
        observer.m_echo = &echo;
        check(echo.listenRaw(CSystem::secureRandomBytesCallback, nullptr, &observer) == NI_OK, "submission raw listener");
        signal(parent, 'U');
        until([&]() { echo.poll(); return observer.m_closed == 1; }, "submission raw terminal");
        check(observer.m_ready == 1 && observer.m_received == 1 && observer.m_valid, "submission one raw delivery");
        signal(parent, 'B');
        until([&]() { return inbox.m_command.load() == 'T'; }, "submission keep OPEN unconfirmed");
    }
    SenderDirectStopProbe direct;
    NetSenderLocal server(inbox);
    direct.m_server = &server;
    check(server.listen(NetInterfaceTlsTestPair::options(true, nullptr), &direct) == NI_OK, "direct stop server");
    signal(parent, 'D');
    until([&]() { server.poll(); return inbox.m_command.load() == 'Q'; }, "direct stop child completion", 32000);
    return 0;
}

void NetSenderLinkOrderCase::run(NetInterfaceLinkTestIdentity& identity, const std::string& path)
{
    NetSenderLinkOrderCase listener;
    SenderOrderInbox inbox;
    SenderOrderReceiver receiver(inbox);
    // 异常收尾时网关先析构，关闭通知仍可使用这一阶段的监听器。
    std::unique_ptr<NetSenderServiceGatewayTest> closeListener;
    NetSenderServiceGateway gateway(inbox);
    NetSenderServiceGatewayState& state = *(gateway.*netServiceTestMember(NetServiceTestGatewayState()));
    NetSenderLink& link = state.m_link;
    NetBufferPoolConfig output;
    output.m_classes[2].maximumCapacity = 8;
    NetSenderLocalPolicy raw;
    raw.m_processCheckMs = 30000;
    check(link.configureRawOutputPool(output) == NI_OK && link.configureRawPolicy(raw) == NI_OK, "order raw output policy");
    NetTestProcess process;
    const std::string identityFile = CSystem::canonicalPathUtf8(path, true, true);
    check(!identityFile.empty(), "order resolve identity path");
    const std::string directory = SenderTestTempDirectory();
    check(!directory.empty(), "order locate temporary directory");
    const std::string log = CSystem::joinPath(directory, "NetSenderLinkOrder-" +
        std::to_string(CSystem::currentProcessPid()) + "-" + std::to_string(NetInterface::monotonicMilliseconds()) + ".log");
    const std::vector<std::string> args = {"--sender-order-child", std::to_string(CSystem::currentProcessPid()),
        identityFile};
    if (!process.start(CSystem::currentExecutablePathUtf8(), args, log))
    {
        throw std::runtime_error("order launch own child, log " + log);
    }
    try
    {
        until([&]() { return inbox.m_command.load() == 'L'; }, "order parent await listener");
        check(NetSenderServiceWhiteBoxCases::rejectedLinkStart(static_cast<int32_t>(process.pid()), identity.options(false)),
            "unaccepted link start notified its listener");
        uint64_t peer = 0;
        check(link.connect(static_cast<int32_t>(process.pid()), identity.options(false), &listener, peer) == NI_OK, "order parent connect");
        until([&]() { link.poll(); return listener.m_peer == peer && inbox.m_command.load() == 'R'; }, "order parent management ready");
        unsigned failures = 0;
        for (unsigned stage = 1; stage <= 5; ++stage)
        {
            listener.m_stage = stage;
            listener.m_seen = listener.m_attempts = 0;
            listener.m_block = stage == 3;
            inbox.m_wire.store(0);
            inbox.m_capture.store(true);
            signal(process.pid(), static_cast<char>('0' + stage));
            until([&]() { return inbox.m_wire.load() >= 10; }, "order parent await both IPC records");
            inbox.m_capture.store(false);
            const int wire = inbox.m_wire.load();
            const int expected = stage == 2 || stage == 5 ? 21 : 12;
            if (wire != expected)
            {
                ++failures;
                std::fprintf(stderr, "order stage=%u wire=%d expected=%d\n", stage, wire, expected);
            }
            if (listener.m_block)
            {
                for (unsigned i = 0; i < 3; ++i) { link.poll(); }
                if (listener.m_seen != 0 || listener.m_attempts < 2)
                {
                    ++failures;
                    std::fprintf(stderr, "order stage=%u blocked_callbacks=%d attempts=%d\n", stage, listener.m_seen, listener.m_attempts);
                }
                listener.m_block = false;
            }
            until([&]() { link.poll(); return listener.m_seen >= 10; }, "order parent callbacks");
            const int delivered = listener.m_seen;
            if (delivered != expected)
            {
                ++failures;
                std::fprintf(stderr, "order stage=%u wire=%d callbacks=%d expected=%d\n", stage, wire, delivered, expected);
            }
            check(!listener.m_bad, "order invalid logical channel, management event or TLS record");
            link.poll();
            check(listener.m_seen == delivered, "order duplicated callback");
        }
        signal(process.pid(), 'P');
        until([&]() { return inbox.m_command.load() == 'Z'; }, "order await paused peer");
        closeListener.reset(new NetSenderServiceGatewayTest(state));
        closeWait(gateway, *closeListener, peer, identity);
        signal(process.pid(), 'X');
        until([&]() { return inbox.m_command.load() == 'U'; }, "submission await listener");
        link.shutdown();
        if (!submitAfterPoll(inbox, static_cast<int32_t>(process.pid()))) { ++failures; }
        const SenderDirectStopAt positions[] = {SenderStopOutside, SenderStopReady, SenderStopFrame, SenderStopRejected, SenderRegistrationTimeout};
        for (auto at : positions)
        {
            SenderDirectStopProbe direct;
            if (!direct.run(inbox, static_cast<int32_t>(process.pid()), at))
            {
                ++failures;
            }
        }
        signal(process.pid(), 'Q');
        int32_t code = -1;
        check(process.wait(10000, code) == 1 && code == 0, "order child failed");
        check(!failures, "sender link ordering or direct service shutdown failed");
    }
    catch (...)
    {
        std::fprintf(stderr, "order child log: %s\n", log.c_str());
        std::string output;
        if (process.output(output)) { std::fprintf(stderr, "%s", output.c_str()); }
        throw;
    }
    if (!CSystem::deleteFile(CStringManager::Utf8ToUnicode(log)))
    {
        throw std::runtime_error("order remove child log " + log);
    }
    std::puts("SENDER_LINK_ORDER wire_callbacks=12,21,12,12,21 blocked_retries>=2 identity_cleanup=1 host_identity_retry=1 PASS");
}

void NetSenderLinkOrderCase::closeWait(NetSenderServiceGateway& gateway, NetSenderServiceGatewayTest& listener,
    uint64_t peer, NetInterfaceLinkTestIdentity& identity)
{
    NetSenderServiceGatewayState& state = *(gateway.*netServiceTestMember(NetServiceTestGatewayState()));
    state.m_listener = &listener;
    state.m_peer = peer;
    state.m_phase = NET_SERVICE_READY;
    state.m_config.m_closeMs = 1000;
    NetSenderLinkOrderCase attached;
    NetSenderServiceOutgoingTransport transport(gateway);
    NetInterfaceLinkOptions managementOptions = {};
    managementOptions.m_version = 3;
    managementOptions.m_role = NI_LINK_CLIENT;
    NetExecution execution;
    NetExecutionScope scope(execution);
    uint64_t channel = 0;
    execution.begin();
    check(transport.connect(nullptr, 1, managementOptions, &attached, channel) == NI_INVALID_ARGUMENT &&
        execution.remainingWaitMs(60000) == 60000, "rejected outgoing connect must stay idle");
    check(transport.connect("local", 1, managementOptions, &attached, channel) == NI_OK && channel == 1 &&
        execution.remainingWaitMs(60000) == 0, "accepted outgoing connect must schedule ready");
    check(transport.poll() && attached.m_peer == channel, "outgoing listener ready");
    ProtoMessage message;
    message.setKeyValue(NI_GATEWAY_CHANNEL, Variant(std::string("\x01\x00\x00\x00\x00\x00\x00\x00", 8), Variant::UINT64, true));
    message.setKeyValue(NI_GATEWAY_TARGET_PRODUCT, Variant(std::string("\x07\x00\x00\x00\x00\x00\x00\x00", 8), Variant::UINT64, true));
    const std::string encoded = message.toString();
    NetInterfaceFrame open = {};
    open.m_kind = NI_REQUEST;
    open.m_messageType = NI_GATEWAY_OPEN;
    open.m_requestId = 1;
    open.m_payload = reinterpret_cast<const uint8_t*>(encoded.data());
    open.m_payloadSize = static_cast<uint32_t>(encoded.size());
    check(transport.sendControl(channel, open) == NI_OK, "submit outgoing OPEN");
    // 保留真实透明运输同一尺寸级的租约，使本轮 CLOSE 遇到可重复的发送背压。
    NetSenderLinkState& management = NetSenderServiceWhiteBoxCases::linkState(state.m_link);
    NetBufferPool& pool = *NetSenderManagedAccountCase::localState(management.m_raw).m_outputPool;
    NetBufferLease held[8], extra;
    for (unsigned i = 0; i < 8; ++i)
    {
        const int32_t result = pool.allocate(16032, held[i]);
        if (result == NI_LIMIT_EXCEEDED) { break; }
        check(result == NI_OK, "close wait reserve raw output");
    }
    check(pool.allocate(16032, extra) == NI_LIMIT_EXCEEDED, "close wait finite raw output");
    std::vector<uint8_t> body(16000, 0);
    NetInterfaceTunnelRecord record = {};
    record.m_kind = NI_TUNNEL_BYTES;
    record.m_product = 7;
    record.m_channel = 1;
    record.m_data = body.data();
    record.m_size = static_cast<uint32_t>(body.size());
    check(state.m_link.sendRecord(peer, record) == NI_OK, "close wait queue payload");
    execution.begin();
    transport.shutdown();
    check(state.m_outgoingClose == channel && execution.remainingWaitMs(60000) == 0, "first outgoing shutdown must schedule CLOSE");
    execution.begin();
    transport.shutdown();
    check(execution.remainingWaitMs(60000) == 60000, "repeat outgoing shutdown must stay idle");
    uint32_t outgoing = 0;
    until([&]() {
        execution.begin();
        state.advance();
        check(state.m_outgoingClose == 1 && !state.closing(), "close wait pending outgoing");
        outgoing = execution.remainingWaitMs(60000);
        return outgoing != 0;
    }, "close wait settle outgoing");
    NetObjectReference<NetSenderServiceGatewayClient> client;
    check(state.m_clientPool->create(client, identity.options(true).m_tls, NI_LINK_CLIENT) == NI_OK, "close wait inbound client");
    state.m_clients.insert(std::make_pair(2, std::move(client)));
    listener.m_expectedClients = 1;
    listener.m_expectedChannels[0] = 2;
    state.close(2, NI_CANCELLED);
    const uint64_t since = state.m_clients.at(2)->m_closeSince;
    execution.begin();
    state.collectClosed(since == 0 ? 0 : since - 1);
    const uint32_t inbound = execution.remainingWaitMs(60000);
    std::printf("SERVICE_CLOSE_WAIT outgoing=%u inbound=%u configured=%u\n", outgoing, inbound, state.m_config.m_closeMs);
    check(outgoing <= state.m_config.m_closeMs, "outgoing CLOSE wait exceeds configured deadline");
    check(inbound > 0 && inbound <= state.m_config.m_closeMs && state.m_clients.count(2) == 1 &&
        !state.closing() && !listener.m_clients, "inbound CLOSE wait exceeds configured deadline");
    // 在出站截止前释放容量，待发记录与出站 CLOSE 应先后被管理链路接纳。
    for (auto& slot : held) { slot.reset(); }
    until([&]() {
        state.advance();
        check(!state.closing(), "outgoing CLOSE recovery");
        return !state.m_outgoingClose;
    }, "outgoing CLOSE release before deadline");
    check(state.m_outgoingCloseSince == 0, "outgoing CLOSE timer cleared");
    // 此时链路可以发送；已到截止的入站 CLOSE 仍先收尾，保留它的关闭原因。
    state.m_polling = true;
    execution.begin();
    state.collectClosed(since + state.m_config.m_closeMs);
    state.m_polling = false;
    check(state.closing() && state.m_reason == NI_LIMIT_EXCEEDED && listener.m_clients == 1 &&
        !state.poll() && !state.poll() && listener.m_services == 1 && listener.allClientsClosed() && !listener.m_bad, "inbound CLOSE terminal");
    state.m_listener = nullptr;
    std::printf("SERVICE_CLOSE_WAIT terminal=%d PASS\n", state.m_reason);
}

void NetSenderLinkOrderCase::check(bool condition, const char* message)
{
    if (!condition) { throw std::runtime_error(message); }
}

void NetSenderLinkOrderCase::signal(int32_t pid, char command)
{
    const char message[] = {'N','S','O',command};
    check(NetSender::backend().processWork().send(pid, message, sizeof(message)), "order IPC coordination");
}

void NetSenderLinkOrderCase::flush(NetSenderLink& link, uint64_t peer)
{
    until([&]() { link.poll(); return link.outputState(peer) == NI_OK; }, "order flush");
}

void NetSenderLinkOrderCase::sendBytes(NetSenderLink& link, uint64_t peer, unsigned stage, NetInterfaceLinkTestIdentity& identity)
{
    NetInterfaceTlsOptions tls = identity.options(false).m_tls;
    tls.authority = NetInterface::trustAuthority(&tls.authoritySize);
    tls.hostname = "service.7";
    NetInterfaceTls business(tls);
    check(business.progress(NetInterface::monotonicMilliseconds()) >= 0, "order business ClientHello");
    NetInterfaceTunnelRecord record = {};
    record.m_kind = NI_TUNNEL_BYTES;
    record.m_product = 7;
    record.m_channel = stage;
    check(business.peekOutput(record.m_data, record.m_size) >= 0 && record.m_size > 0, "order business TLS output");
    until([&]() {
        const int32_t result = link.sendRecord(peer, record);
        if (result == NI_LIMIT_EXCEEDED) { link.poll(); return false; }
        check(result == NI_OK, "order queue business");
        return true;
    }, "order record backpressure");
}

void NetSenderLinkOrderCase::sendControl(NetSenderLink& link, uint64_t peer, unsigned stage)
{
    ProtoMessage message;
    std::string channel(8, '\0');
    channel[0] = static_cast<char>(stage);
    message.setKeyValue(NI_GATEWAY_CHANNEL, Variant(channel, Variant::UINT64, true));
    const bool credit = stage == 2 || stage == 5;
    const std::string value = credit ? std::string("\x00\x01\x00\x00", 4) : std::string("\x00\x00\x00\x00", 4);
    message.setKeyValue(credit ? NI_GATEWAY_CREDIT_BYTES : NI_GATEWAY_REASON, Variant(value, Variant::INT32, true));
    const std::string bytes = message.toString();
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_EVENT;
    frame.m_messageType = credit ? NI_GATEWAY_CREDIT : NI_GATEWAY_CHANNEL_CLOSE;
    frame.m_payload = reinterpret_cast<const uint8_t*>(bytes.data());
    frame.m_payloadSize = static_cast<uint32_t>(bytes.size());
    until([&]() {
        const int32_t result = link.sendControl(peer, frame);
        if (result == NI_LIMIT_EXCEEDED) { link.poll(); return false; }
        check(result == NI_OK, "order queue control");
        return true;
    }, "order control backpressure");
}