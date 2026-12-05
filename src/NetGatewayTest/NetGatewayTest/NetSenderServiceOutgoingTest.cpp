#include "NetServiceTestAccess.h"
#include <ProtoMessageManager/ProtoMessageManagerAPI.h>
#include "NetSenderServiceWhiteBoxCases.h"
#include <LibuvTcp/LibuvTcpAPI.h>
#include "NetGatewayCrtHookScope.h"
#include "NetGatewayTestAccess.h"
#include "NetSenderTestAccess.h"
#include "NetTestTlsCertificates.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "NetGatewaySuiteCases.h"
#include <stdexcept>
#include <cstdio>
#include <cstring>
#include <chrono>
#include <algorithm>
#include <cstdlib>
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#endif

#if defined(_WIN32) && defined(_DEBUG)
#include <crtdbg.h>
// 隔离用例的调用线程，其他线程不访问串行故障预算。
static std::atomic<uint32_t> s_outgoingOwner(0);
// 故障预算：-1不拒绝，0拒绝后续普通堆分配，正数为拒绝前允许的分配数。
static int32_t s_outgoingRejectAfter = -1;

/** 本main逐位置持续拒绝普通堆分配，验证失败没有提交半条OPEN
@param [in] operation CRT分配操作；其他参数使用CRT原型
@param [in] pointer CRT传入的堆块，只在钩子返回前借用；本用例未使用时忽略
@param [in] size CRT请求的字节数，是否参与注入判定由本用例决定
@param [in] block CRT堆块类别，只对普通业务堆块注入
@param [in] request CRT分配序号，本用例不使用
@param [in] filename CRT传入的来源文件名，本用例不读取
@param [in] line 来源代码行号，本用例不使用
@return 是否允许分配
*/
static int __cdecl OutgoingMemoryHook(int operation, void* pointer, size_t size, int block, long request, const unsigned char* filename, int line)
{
    if (s_outgoingOwner.load(std::memory_order_relaxed) != CSystem::SystemThreadId())
    {
        return 1;
    }

    (void)pointer;
    (void)size;
    (void)request;
    (void)filename;
    (void)line;
    if (block == _NORMAL_BLOCK && (operation == _HOOK_ALLOC || operation == _HOOK_REALLOC))
    {
        if (s_outgoingRejectAfter == 0)
        {
            return 0;
        }
        if (s_outgoingRejectAfter > 0)
        {
            --s_outgoingRejectAfter;
        }
    }
    return 1;
}
#endif


NetSenderServiceOutgoingTest::NetSenderServiceOutgoingTest(NetSenderServiceOutgoingTransport& value) :
m_transport(&value),
m_mode(0),
m_ready(0),
m_closed(0),
m_closeReason(NI_OK),
m_controls(0),
m_records(0),
m_bad(false)
{

}

void NetSenderServiceOutgoingTest::prepare(NetSenderServiceGateway& gateway)
{
    ((gateway).*netServiceTestMember(NetServiceTestGatewayState()))->m_phase = NET_SERVICE_READY;
    ((gateway).*netServiceTestMember(NetServiceTestGatewayState()))->m_peer = 7;
    ((gateway).*netServiceTestMember(NetServiceTestGatewayState()))->m_highestOutgoing = 5;
    ((gateway).*netServiceTestMember(NetServiceTestGatewayState()))->m_nodeName = "test-node";
}

void NetSenderServiceOutgoingTest::onLinkReady(uint64_t peer, const NetInterfaceLinkPeer& identity)
{
    ++m_ready;
    m_bad = m_bad || peer != 6 || identity.m_role != NI_LINK_NODE || identity.m_name == nullptr ||
        std::strcmp(identity.m_name, "test-node") != 0 || !m_transport->poll();
    if (m_mode == 1)
    {
        throw 31;
    }
    if (m_mode == 2)
    {
        m_transport->shutdown();
    }
}

bool NetSenderServiceOutgoingTest::onLinkControl(uint64_t peer, const NetInterfaceFrame& frame)
{
    ++m_controls;
    ProtoMessage message;
    Variant channel;
    m_bad = m_bad || peer != 6 || frame.m_payload == nullptr ||
        !message.from(std::string(reinterpret_cast<const char*>(frame.m_payload), frame.m_payloadSize));
    m_bad = m_bad || (frame.m_kind == NI_RESPONSE && !message.hasResponseStatus()) ||
        (m_mode == 9 && message.getCode() != NI_NOT_FOUND);
    if (message.getCode() == NI_OK)
    {
        m_bad = m_bad || !message.getKeyValue(NI_GATEWAY_CHANNEL, channel) || channel.type() != Variant::UINT64 ||
            channel.size() != 8 || std::memcmp(channel.data(), "\x01\x00\x00\x00\x00\x00\x00\x00", 8) != 0;
    }
    if (frame.m_kind == NI_RESPONSE)
    {
        m_bad = m_bad || frame.m_requestId != 1;
    }
    if (m_mode == 4)
    {
        m_transport->shutdown();
    }
    if (m_mode == 5)
    {
        throw 32;
    }
    return m_mode != 3;
}

bool NetSenderServiceOutgoingTest::onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& record)
{
    ++m_records;
    const uint8_t expected[] = {9, 0, 7, 3};
    m_bad = m_bad || peer != 6 || record.m_channel != 1 || record.m_product != 9 ||
        record.m_size != sizeof(expected) || std::memcmp(record.m_data, expected, sizeof(expected)) != 0;
    if (m_mode == 6)
    {
        throw 33;
    }
    return m_mode != 3;
}

void NetSenderServiceOutgoingTest::onLinkClosed(uint64_t peer, int32_t reason)
{
    ++m_closed;
    m_closeReason = reason;
    m_bad = m_bad || peer != 6 || reason > 0 || ((*m_transport).*netServiceTestMember(NetServiceTestOutgoingPhase())) != NET_SERVICE_OUTGOING_CLOSED ||
        ((*m_transport).*netServiceTestMember(NetServiceTestOutgoingOwner()))->m_outgoing == m_transport || m_transport->poll() || m_transport->outputState(peer) != NI_INVALID_STATE;
    if (m_mode == 7)
    {
        throw 34;
    }
}

bool NetSenderServiceOutgoingTest::run()
{
#if defined(_WIN32) && defined(_DEBUG)
    NetGatewayCrtHookScope hooks;
    s_outgoingOwner.store(CSystem::SystemThreadId(), std::memory_order_relaxed);
#endif
    uint32_t checks = 0;
#define OUTGOING_CHECK(value) do { ++checks; if (!(value)) { std::printf("Outgoing failed line=%u %s\n", static_cast<uint32_t>(__LINE__), #value); return false; } } while (0)
    NetInterfaceLinkOptions options = {};
    options.m_version = 3;
    options.m_role = NI_LINK_CLIENT;
    for (uint32_t mode = 0; mode < 3; ++mode)
    {
        NetSenderLocalInbox inbox;
        NetSenderServiceGateway gateway(inbox);
        prepare(gateway);
        NetSenderServiceOutgoingTransport transport(gateway);
        NetSenderServiceOutgoingTest listener(transport);
        listener.m_mode = mode;
        uint64_t peer = 99;
        OUTGOING_CHECK(transport.outputState(1) == NI_INVALID_STATE && !transport.poll());
        OUTGOING_CHECK(transport.connect(nullptr, 1, options, &listener, peer) == NI_INVALID_ARGUMENT && peer == 0);
        OUTGOING_CHECK(transport.connect("local", 65536, options, &listener, peer) == NI_INVALID_ARGUMENT && peer == 0);
        OUTGOING_CHECK(transport.connect("", 1, options, &listener, peer) == NI_INVALID_ARGUMENT && peer == 0);
        OUTGOING_CHECK(transport.connect("local", 1, options, &listener, peer) == NI_OK && peer == 6);
        OUTGOING_CHECK(transport.poll() == (mode == 0) && listener.m_ready == 1 && !listener.m_bad);
        OUTGOING_CHECK(transport.poll() == (mode == 0) && listener.m_ready == 1);
        OUTGOING_CHECK(listener.m_closed == (mode == 1 ? 1U : 0U));
        transport.shutdown();
        transport.shutdown();
        OUTGOING_CHECK(!transport.poll() && ((gateway).*netServiceTestMember(NetServiceTestGatewayState()))->m_outgoing == nullptr && ((gateway).*netServiceTestMember(NetServiceTestGatewayState()))->m_outgoingClose == 0);
        OUTGOING_CHECK(transport.connect("local", 1, options, &listener, peer) == NI_INVALID_ARGUMENT && peer == 0);
    }
    {
        NetSenderLocalInbox inbox;
        NetSenderServiceGateway gateway(inbox);
        prepare(gateway);
        NetSenderServiceOutgoingTransport transport(gateway);
        NetSenderServiceOutgoingTest listener(transport);
        uint64_t peer = 0;
        ((gateway).*netServiceTestMember(NetServiceTestGatewayState()))->m_outgoingClose = 4;
        OUTGOING_CHECK(transport.connect("local", 1, options, &listener, peer) == NI_INVALID_STATE && peer == 0);
        ((gateway).*netServiceTestMember(NetServiceTestGatewayState()))->m_outgoingClose = 0;
        ((gateway).*netServiceTestMember(NetServiceTestGatewayState()))->m_highestOutgoing = UINT64_C(0x7ffffffffffffffe);
        OUTGOING_CHECK(transport.connect("local", 1, options, &listener, peer) == NI_LIMIT_EXCEEDED && peer == 0);
        ((gateway).*netServiceTestMember(NetServiceTestGatewayState()))->m_highestOutgoing = 5;
        OUTGOING_CHECK(transport.connect("local", 1, options, &listener, peer) == NI_OK && transport.poll());
        ProtoMessage request;
        request.setKeyValue(NI_GATEWAY_CHANNEL, Variant(std::string("\x01\x00\x00\x00\x00\x00\x00\x00", 8), Variant::UINT64, true));
        request.setKeyValue(NI_GATEWAY_TARGET_PRODUCT, Variant(std::string("\x09\x00\x00\x00\x00\x00\x00\x00", 8), Variant::UINT64, true));
        const std::string bytes = request.toString();
        NetInterfaceFrame frame = {};
        frame.m_kind = NI_REQUEST;
        frame.m_requestId = 1;
        frame.m_messageType = NI_GATEWAY_OPEN;
        frame.m_payload = reinterpret_cast<const uint8_t*>(bytes.data());
        frame.m_payloadSize = static_cast<uint32_t>(bytes.size());
        for (uint32_t invalid = 0; invalid < 7; ++invalid)
        {
            NetInterfaceFrame bad = frame;
            if (invalid == 0) bad.m_payload = nullptr;
            if (invalid == 1) bad.m_payloadSize = 0;
            if (invalid == 2) bad.m_payloadSize = 16385;
            if (invalid == 3) bad.m_productId = 9;
            if (invalid == 4) bad.m_requestId = 2;
            if (invalid == 5) bad.m_kind = NI_EVENT;
            if (invalid == 6) bad.m_messageType = NI_GATEWAY_CREDIT;
            OUTGOING_CHECK(transport.sendControl(peer, bad) == NI_INVALID_ARGUMENT && ((transport).*netServiceTestMember(NetServiceTestOutgoingPhase())) == NET_SERVICE_OUTGOING_ANNOUNCED);
        }
        OUTGOING_CHECK(transport.sendControl(peer + 1, frame) == NI_INVALID_STATE);
        OUTGOING_CHECK(transport.sendControl(peer, frame) == NI_INVALID_STATE && ((transport).*netServiceTestMember(NetServiceTestOutgoingProduct())) == 0);
#if defined(_WIN32) && defined(_DEBUG)
        for (uint32_t step = 0; step < 40; ++step)
        {
            s_outgoingRejectAfter = static_cast<int32_t>(step);
            const _CRT_ALLOC_HOOK previous = _CrtSetAllocHook(OutgoingMemoryHook);
            int32_t result = NI_OK;
            bool escaped = false;
            try { result = transport.sendControl(peer, frame); }
            catch (...) { escaped = true; }
            _CrtSetAllocHook(previous);
            s_outgoingRejectAfter = -1;
            OUTGOING_CHECK(!escaped && result < 0 && ((transport).*netServiceTestMember(NetServiceTestOutgoingPhase())) == NET_SERVICE_OUTGOING_ANNOUNCED && ((transport).*netServiceTestMember(NetServiceTestOutgoingProduct())) == 0);
            OUTGOING_CHECK(step != 0 || result == NI_NO_MEMORY);
        }
#endif
        transport.shutdown();
        OUTGOING_CHECK(((gateway).*netServiceTestMember(NetServiceTestGatewayState()))->m_outgoingClose == 0);
    }
    for (uint32_t mode = 0; mode < 10; ++mode)
    {
        NetSenderLocalInbox inbox;
        NetSenderServiceGateway gateway(inbox);
        prepare(gateway);
        NetSenderServiceOutgoingTransport transport(gateway);
        NetSenderServiceOutgoingTest listener(transport);
        uint64_t peer = 0;
        OUTGOING_CHECK(transport.connect("local", 1, options, &listener, peer) == NI_OK && transport.poll());
        // 本白盒直接进入OPEN等待，以独立验证响应映射；真实请求提交在进程集成测试验证。
        ((transport).*netServiceTestMember(NetServiceTestOutgoingPhase())) = NET_SERVICE_OUTGOING_OPEN_WAIT;
        ((transport).*netServiceTestMember(NetServiceTestOutgoingProduct())) = 9;
        listener.m_mode = mode;
        ProtoMessage reply;
        if (mode != 8)
        {
            reply.setCode(mode == 9 ? NI_NOT_FOUND : NI_OK);
        }
        reply.setKeyValue(NI_GATEWAY_CHANNEL, Variant(std::string("\x06\x00\x00\x00\x00\x00\x00\x00", 8), Variant::UINT64, true));
        const std::string bytes = reply.toString();
        NetInterfaceFrame frame = {};
        frame.m_kind = NI_RESPONSE;
        frame.m_requestId = peer + 1;
        frame.m_messageType = NI_GATEWAY_OPEN;
        frame.m_payload = reinterpret_cast<const uint8_t*>(bytes.data());
        frame.m_payloadSize = static_cast<uint32_t>(bytes.size());
        const bool accepted = ((transport).*netServiceTestMember(NetServiceTestOutgoingControl()))(frame);
        if (mode == 8)
        {
            OUTGOING_CHECK(accepted && listener.m_controls == 0 && !listener.m_bad &&
                ((gateway).*netServiceTestMember(NetServiceTestGatewayState()))->m_phase == NET_SERVICE_CLOSING &&
                ((gateway).*netServiceTestMember(NetServiceTestGatewayState()))->m_reason == NI_PROTOCOL_ERROR);
            transport.shutdown();
            continue;
        }
        OUTGOING_CHECK(accepted == (mode != 3) && !listener.m_bad && listener.m_controls == 1);
        if (mode == 9)
        {
            OUTGOING_CHECK(((transport).*netServiceTestMember(NetServiceTestOutgoingPhase())) == NET_SERVICE_OUTGOING_OPEN_WAIT &&
                ((gateway).*netServiceTestMember(NetServiceTestGatewayState()))->m_phase == NET_SERVICE_READY);
            transport.shutdown();
            continue;
        }
        if (mode == 3)
        {
            OUTGOING_CHECK(((transport).*netServiceTestMember(NetServiceTestOutgoingPhase())) == NET_SERVICE_OUTGOING_OPEN_WAIT);
            listener.m_mode = 0;
            OUTGOING_CHECK(((transport).*netServiceTestMember(NetServiceTestOutgoingControl()))(frame) && ((transport).*netServiceTestMember(NetServiceTestOutgoingPhase())) == NET_SERVICE_OUTGOING_OPEN);
            listener.m_mode = 3;
        }
        if (mode == 4 || mode == 5)
        {
            OUTGOING_CHECK(((transport).*netServiceTestMember(NetServiceTestOutgoingPhase())) == NET_SERVICE_OUTGOING_CLOSED && ((gateway).*netServiceTestMember(NetServiceTestGatewayState()))->m_outgoingClose == peer);
            OUTGOING_CHECK(listener.m_closed == (mode == 5 ? 1U : 0U));
        }
        else
        {
            OUTGOING_CHECK(((transport).*netServiceTestMember(NetServiceTestOutgoingPhase())) == NET_SERVICE_OUTGOING_OPEN);
            OUTGOING_CHECK(transport.outputState(peer) == ((gateway).*netServiceTestMember(NetServiceTestGatewayState()))->m_link.outputState(7));
            const uint8_t payload[] = {9, 0, 7, 3};
            NetInterfaceTunnelRecord record = {};
            record.m_kind = NI_TUNNEL_BYTES;
            record.m_channel = peer;
            record.m_product = 9;
            record.m_data = payload;
            record.m_size = sizeof(payload);
            OUTGOING_CHECK(((transport).*netServiceTestMember(NetServiceTestOutgoingRecord()))(record) == (mode != 3) && listener.m_records == 1 && !listener.m_bad);
            if (mode == 6)
            {
                OUTGOING_CHECK(((transport).*netServiceTestMember(NetServiceTestOutgoingPhase())) == NET_SERVICE_OUTGOING_CLOSED && listener.m_closed == 1 && ((gateway).*netServiceTestMember(NetServiceTestGatewayState()))->m_outgoingClose == peer);
            }
            else
            {
                record.m_channel = 1;
                record.m_data = nullptr;
                OUTGOING_CHECK(transport.sendRecord(peer, record) == NI_INVALID_ARGUMENT);
                const uint8_t wire[3][4] = {{0xff, 0xff, 0xff, 0xf7}, {0, 0, 0, 0}, {0, 0, 0, 1}};
                const int32_t reasons[] = {NI_TIMEOUT, NI_OK, NI_PROTOCOL_ERROR};
                const uint32_t index = mode == 0 ? 0 : (mode == 3 ? 1 : 2);
                record.m_kind = NI_TUNNEL_CLOSE;
                record.m_channel = peer;
                record.m_data = wire[index];
                record.m_size = 4;
                OUTGOING_CHECK((transport.*netServiceTestMember(NetServiceTestOutgoingRecord()))(record));
                OUTGOING_CHECK(listener.m_closed == 1 && listener.m_closeReason == reasons[index]);
                ((transport).*netServiceTestMember(NetServiceTestOutgoingClosed()))(NI_TIMEOUT, false);
                ((transport).*netServiceTestMember(NetServiceTestOutgoingClosed()))(NI_TRUNCATED, false);
                OUTGOING_CHECK(listener.m_closed == 1 && ((gateway).*netServiceTestMember(NetServiceTestGatewayState()))->m_outgoingClose == 0 && !listener.m_bad);
            }
        }
        transport.shutdown();
        OUTGOING_CHECK(!transport.poll() && ((gateway).*netServiceTestMember(NetServiceTestGatewayState()))->m_outgoing == nullptr);
    }
    const uint8_t ok[] = {0, 0, 0, 0};
    const uint8_t timeout[] = {0xff, 0xff, 0xff, 0xf7};
    OUTGOING_CHECK(NetSenderServiceWhiteBoxCases::outgoingTlsClose(ok, true, NI_OK));
    OUTGOING_CHECK(NetSenderServiceWhiteBoxCases::outgoingTlsClose(ok, false, NI_TRUNCATED));
    OUTGOING_CHECK(NetSenderServiceWhiteBoxCases::outgoingTlsClose(timeout, true, NI_TIMEOUT));
    OUTGOING_CHECK(NetSenderServiceWhiteBoxCases::outgoingTlsClose(timeout, false, NI_TIMEOUT));
    std::puts("SERVICE_OUTGOING_CLOSE wire=fffffff7 callback_reason=-9 PASS");
    std::puts("SERVICE_OUTGOING_TLS close_notify=0 eof=truncated explicit_timeout=-9 positive=protocol_error prefix=1 PASS");
    std::printf("Service outgoing checks=%u PASS\n", checks);
#undef OUTGOING_CHECK
    return true;
}