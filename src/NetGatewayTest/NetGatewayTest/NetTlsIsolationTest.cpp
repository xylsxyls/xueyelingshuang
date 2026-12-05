#include "NetTlsIsolationTest.h"
#include "NetGatewayReceiveTest.h"
#include "NetInterfaceLinkAuditTest.h"
#include "NetInterfaceTlsTestCases.h"
#include "NetGatewaySuiteCases.h"
#include "../../NetServerManager/NetServerManager/NetGatewayAuthority.h"
#include <cstring>
#include <vector>

/** 在独立业务通道完成真实TLS握手，管理就绪事件沿既有测试运输提供
@param [in,out] fixture 拥有独立服务端TLS和回调计数
@param [in,out] channel 本用例拥有的业务客户端
*/
static void StartIsolationChannel(NetGatewayReceiveTest& fixture, NetGatewayClientChannel& channel)
{
    fixture.m_channel = &channel;
    NetInterfaceTlsOptions options = {};
    options.entropy = NetInterfaceTlsTestPair::strongRandom;
    options.handshakeTimeoutMs = 5000;
    uint64_t peer = 0;
    NetInterfaceTlsTestPair::require(channel.connect("127.0.0.1", 1, options, &fixture, peer) == NI_OK && peer == 1,
        "TLS isolation connect");
    for (uint32_t step = 0; fixture.m_ready == 0 && step < 1000; ++step)
    {
        netTestCheckpoint();
        NetInterfaceTlsTestPair::require(channel.poll(), "TLS isolation handshake closed");
    }
    NetInterfaceTlsTestPair::require(fixture.m_ready == 1 && fixture.m_closed == 0 &&
        fixture.m_server->status() == NET_INTERFACE_TLS_READY, "TLS isolation handshake did not finish");
}

/** 向真实服务端TLS排入一条可独立核验的业务帧
@param [in,out] fixture 当前业务连接
@param [in] sequence 从1开始的正文帧序号
*/
static void QueueIsolationFrame(NetGatewayReceiveTest& fixture, uint64_t sequence)
{
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_DATA;
    frame.m_productId = 101;
    frame.m_messageType = 77;
    frame.m_requestId = sequence;
    frame.m_payload = reinterpret_cast<const uint8_t*>("123456");
    frame.m_payloadSize = 6;
    NetInterfaceTlsTestPair::require(fixture.m_server->send(frame) == NI_OK, "TLS isolation service send");
}

/** 交付已排队的服务帧并从客户端回送不同正文，逐字段核验真实解密结果
@param [in,out] fixture 服务TLS与客户端回调观察者
@param [in,out] channel 已就绪的业务客户端
@param [in] sequence 本轮期望序号，前轮已完整消费
*/
static void CompleteIsolationRoundTrip(NetGatewayReceiveTest& fixture, NetGatewayClientChannel& channel,
    uint64_t sequence)
{
    for (uint32_t step = 0; fixture.m_received < sequence && step < 1000; ++step)
    {
        netTestCheckpoint();
        NetInterfaceTlsTestPair::require(channel.poll(), "TLS isolation valid receiving channel closed");
    }
    NetInterfaceTlsTestPair::require(fixture.m_received == sequence && fixture.m_callbacks == sequence &&
        fixture.m_ready == 1 && fixture.m_closed == 0, "TLS isolation valid delivery missing or duplicated");
    NetInterfaceFrame reply = {};
    reply.m_kind = NI_DATA;
    reply.m_productId = 101;
    reply.m_messageType = 78;
    reply.m_requestId = sequence;
    reply.m_payload = reinterpret_cast<const uint8_t*>("654321");
    reply.m_payloadSize = 6;
    NetInterfaceTlsTestPair::require(channel.send(1, reply) == NI_OK, "TLS isolation client reply rejected");
    bool received = false;
    for (uint32_t step = 0; !received && step < 1000; ++step)
    {
        netTestCheckpoint();
        NetInterfaceTlsTestPair::require(channel.poll(), "TLS isolation reply transport closed");
        NetInterfaceFrame actual = {};
        const int32_t result = fixture.m_server->peek(actual);
        NetInterfaceTlsTestPair::require(result >= 0, "TLS isolation reply decryption failed");
        if (result == NI_READY)
        {
            NetInterfaceTlsTestPair::require(actual.m_kind == NI_DATA && actual.m_productId == 101 &&
                actual.m_messageType == 78 && actual.m_requestId == sequence && actual.m_payloadSize == 6 &&
                std::memcmp(actual.m_payload, "654321", 6) == 0, "TLS isolation reply identity or body changed");
            NetInterfaceTlsTestPair::require(fixture.m_server->consume() == NI_OK, "TLS isolation reply consume");
            received = true;
        }
    }
    NetInterfaceTlsTestPair::require(received && fixture.m_closed == 0, "TLS isolation reply missing");
    NetInterfaceFrame extra = {};
    NetInterfaceTlsTestPair::require(fixture.m_server->peek(extra) == NI_NEED_MORE,
        "TLS isolation unexpected duplicate reply");
}

/** 复制A的一条完整应用数据TLS记录，原输出仍由A拥有供稍后正常交付
@param [in,out] fixture 已完成基线往返且无待发旧记录的A服务TLS
@return 完整且未经修改的TLS密文副本
*/
static std::vector<uint8_t> CaptureIsolationRecord(NetGatewayReceiveTest& fixture)
{
    const uint8_t* bytes = nullptr;
    uint32_t size = 0;
    NetInterfaceTlsTestPair::require(fixture.m_server->peekOutput(bytes, size) >= 0 && size == 0,
        "TLS isolation stale output before capture");
    QueueIsolationFrame(fixture, 2);
    for (uint32_t step = 0; size == 0 && step < 64; ++step)
    {
        netTestCheckpoint();
        NetInterfaceTlsTestPair::require(fixture.m_server->progress(NetSenderSubmission::now()) >= 0 &&
            fixture.m_server->peekOutput(bytes, size) >= 0, "TLS isolation ciphertext generation failed");
    }
    NetInterfaceTlsTestPair::require(bytes != nullptr && size >= 5 && size <= NET_INTERFACE_TUNNEL_PAYLOAD_LIMIT &&
        bytes[0] == 23 && size == 5U + (static_cast<uint32_t>(bytes[3]) << 8) + bytes[4],
        "TLS isolation needs exactly one complete application-data record");
    return std::vector<uint8_t>(bytes, bytes + size);
}

/** 将业务密文放入合法管理外层，经过实际管理TLS验证其不能成为上层管理操作
@param [in] ciphertext 来自A第二条业务帧的完整密文，调用期间只读
*/
static void RejectIsolationControl(const std::vector<uint8_t>& ciphertext)
{
    NetInterfaceLinkTestIdentity identity;
    identity.m_name = "node.0123456789abcdef0123456789abcdef";
    std::string request;
    NetInterfaceTlsTestPair::require(NetInterfaceCertificate::createRequest(identity.m_name,
        NetInterfaceTlsTestPair::strongRandom, nullptr, identity.m_key, request) == NI_OK &&
        NetGatewayAuthority::issueLocalIdentity(identity.m_name, request, NetInterfaceTlsTestPair::strongRandom,
            nullptr, identity.m_certificate) == NI_OK, "TLS isolation management identity");
    NetInterfaceLinkTestPair management(identity);
    NetInterfaceTlsTestPair::require(management.handshake(), "TLS isolation management handshake");
    // 正向管理帧先走同一接收入口，防止负例因管理观察链根本未建立而假通过。
    NetInterfaceFrame baseline = {};
    baseline.m_kind = NI_REQUEST;
    baseline.m_messageType = NI_GATEWAY_OPEN;
    baseline.m_requestId = 77;
    NetInterfaceTlsTestPair::require(management.m_server.sendControl(baseline) == NI_OK,
        "TLS isolation management baseline send");
    bool observed = false;
    for (uint32_t step = 0; !observed && step < 1000; ++step)
    {
        netTestCheckpoint();
        NetInterfaceTlsTestPair::require(management.m_server.progress(1000) >= 0 &&
            NetInterfaceLinkTestPair::move(management.m_server, management.m_client) >= 0 &&
            management.m_client.progress(1000) >= 0, "TLS isolation management baseline progress");
        NetInterfaceFrame actual = {};
        const int32_t result = management.m_client.peekControl(actual);
        NetInterfaceTlsTestPair::require(result >= 0, "TLS isolation management baseline rejected");
        if (result == NI_READY)
        {
            NetInterfaceTlsTestPair::require(actual.m_kind == NI_REQUEST && actual.m_productId == 0 &&
                actual.m_messageType == NI_GATEWAY_OPEN && actual.m_requestId == 77 &&
                management.m_client.consumeControl() == NI_OK, "TLS isolation management baseline identity");
            observed = true;
        }
    }
    NetInterfaceTlsTestPair::require(observed, "TLS isolation management observer not active");
    NetInterfaceFrame control = {};
    NetInterfaceTlsTestPair::require(management.m_client.peekControl(control) == NI_NEED_MORE,
        "TLS isolation stale management operation");
    NetInterfaceTunnelRecord wrong = {};
    wrong.m_kind = NI_TUNNEL_CONTROL;
    wrong.m_data = ciphertext.data();
    wrong.m_size = static_cast<uint32_t>(ciphertext.size());
    uint32_t encodedSize = 0;
    NetInterfaceTlsTestPair::require(NetInterfaceTunnel::encode(wrong, nullptr, 0, encodedSize) == NI_BUFFER_TOO_SMALL &&
        management.m_client.accept(wrong) == NI_OK, "TLS isolation control wrapper rejected before authentication");
    // 无管理操作交付的观察窗口：错投输入接纳起，到明确TLS终态及后续8次推进结束。
    int32_t result = NI_READY;
    for (uint32_t step = 0; result >= 0 && step < 64; ++step)
    {
        netTestCheckpoint();
        result = management.m_client.progress(1000);
        NetInterfaceTlsTestPair::require(management.m_client.peekControl(control) != NI_READY,
            "business ciphertext became a management operation");
    }
    NetInterfaceTlsTestPair::require(result == NET_INTERFACE_TLS_PROTOCOL,
        "TLS isolation control rejected for an unrelated reason");
    for (uint32_t step = 0; step < 8; ++step)
    {
        NetInterfaceTlsTestPair::require(management.m_client.progress(1000) == NET_INTERFACE_TLS_PROTOCOL &&
            management.m_client.peekControl(control) == NET_INTERFACE_TLS_PROTOCOL,
            "TLS isolation control failure revived or delivered a late operation");
    }
}

void NetTlsIsolationTest::run()
{
    NetGatewayReceiveTest first;
    NetGatewayReceiveTest second;
    NetGatewayClientChannel firstChannel(101, &first);
    NetGatewayClientChannel secondChannel(101, &second);
    StartIsolationChannel(first, firstChannel);
    StartIsolationChannel(second, secondChannel);
    // 同产品、同逻辑channel、同业务序号，正向基线使两端记录序列位置一致。
    QueueIsolationFrame(first, 1);
    CompleteIsolationRoundTrip(first, firstChannel, 1);
    QueueIsolationFrame(second, 1);
    CompleteIsolationRoundTrip(second, secondChannel, 1);
    const std::vector<uint8_t> ciphertext = CaptureIsolationRecord(first);
    NetInterfaceTunnelRecord wrong = {};
    wrong.m_kind = NI_TUNNEL_BYTES;
    wrong.m_product = 101;
    wrong.m_channel = 1;
    wrong.m_data = ciphertext.data();
    wrong.m_size = static_cast<uint32_t>(ciphertext.size());
    uint32_t encodedSize = 0;
    NetInterfaceTlsTestPair::require(NetInterfaceTunnel::encode(wrong, nullptr, 0, encodedSize) == NI_BUFFER_TOO_SMALL &&
        second.m_listener != nullptr && second.m_listener->onLinkRecord(7, wrong),
        "TLS isolation B legal route did not accept complete ciphertext");
    for (uint32_t step = 0; second.m_closed == 0 && step < 64; ++step)
    {
        netTestCheckpoint();
        secondChannel.poll();
        NetInterfaceTlsTestPair::require(second.m_received == 1 && second.m_callbacks == 1,
            "A ciphertext was delivered to B business listener");
    }
    NetInterfaceTlsTestPair::require(second.m_closed == 1 && second.m_reason == NET_INTERFACE_TLS_PROTOCOL &&
        second.m_ready == 1 && second.m_stops == 1, "TLS isolation B missing unique authentication terminal");
    RejectIsolationControl(ciphertext);
    // 同一记录未篡改且仍在A的真实输出队列，必须在A正常解密并完成反向回复。
    CompleteIsolationRoundTrip(first, firstChannel, 2);
    QueueIsolationFrame(first, 3);
    CompleteIsolationRoundTrip(first, firstChannel, 3);
    for (uint32_t step = 0; step < 8; ++step)
    {
        NetInterfaceTlsTestPair::require(!secondChannel.poll() && second.m_closed == 1 &&
            second.m_reason == NET_INTERFACE_TLS_PROTOCOL && second.m_callbacks == 1 && second.m_received == 1,
            "TLS isolation B revived, duplicated terminal or delivered late business data");
    }
    secondChannel.shutdown();
    firstChannel.shutdown();
    NetInterfaceTlsTestPair::require(second.m_closed == 1 && second.m_stops == 1 && first.m_closed == 1 &&
        first.m_reason == NI_OK && first.m_stops == 1, "TLS isolation shutdown changed terminal ownership");
}