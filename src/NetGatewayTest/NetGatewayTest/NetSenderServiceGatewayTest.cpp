#include <LibuvTcp/LibuvTcpAPI.h>
#include "NetGatewayCrtHookScope.h"
#include "NetGatewayTestAccess.h"
#include "NetServiceTestAccess.h"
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

/** 建立真实TLS拥有者但不联网，供停止/析构路径测试
@param [in,out] state 实际服务状态
@param [in] count 需要回收的客户端数
@return 是否创建成功
*/
static bool ServiceGatewayCreateClients(NetSenderServiceGatewayState& state, uint32_t count)
{
    for (uint32_t index = 0; index < count; ++index)
    {
        NetInterfaceTlsOptions tls = {};
        tls.entropy = CSystem::secureRandomBytesCallback;
        tls.handshakeTimeoutMs = 5000;
        tls.authority = reinterpret_cast<const uint8_t*>(mbedtls_test_ca_crt_rsa_sha256_pem);
        tls.authoritySize = static_cast<uint32_t>(mbedtls_test_ca_crt_rsa_sha256_pem_len);
        tls.hostname = "localhost";
        NetObjectReference<NetSenderServiceGatewayClient> client;
        if (state.m_clientPool->create(client, tls, NI_LINK_CLIENT) != NI_OK) { return false; }
        if (client->m_connection.status() < 0)
        {
            return false;
        }
        state.m_clients.insert(std::make_pair(index + 1, std::move(client)));
    }
    return true;
}


#if defined(_WIN32) && defined(_DEBUG)
#include <crtdbg.h>
// 隔离用例的调用线程，其他线程不访问串行故障预算。
static std::atomic<uint32_t> s_serviceGatewayOwner(0);
// 当前执行线程普通分配的剩余成功次数，-1不注入拒绝。
static int32_t s_serviceGatewayRejectAfter = -1;
// 当前故障窗口内实际发生的普通堆分配次数。
static uint32_t s_serviceGatewayAllocations = 0;
// 只在本测试线程的首次编码分配中推进到绝对截止，零表示未注入
static uint64_t s_serviceGatewayDelayUntil = 0;
// 记录已在编码分配中触发延期，不把轮首已超时误当成有效覆盖
static bool s_serviceGatewayDelayed = false;

/** 本隔离main内逐次拒绝普通分配，验证注册和关闭代码失败后不会卡在polling
@param [in] operation CRT操作
@param [in] block 堆块类别；其他参数遵从CRT原型
@param [in] pointer CRT传入的堆块，只在钩子返回前借用；本用例未使用时忽略
@param [in] size CRT请求的字节数，是否参与注入判定由本用例决定
@param [in] request CRT分配序号，本用例不使用
@param [in] filename CRT传入的来源文件名，本用例不读取
@param [in] line 来源代码行号，本用例不使用
@return 是否允许本次操作
*/
static int __cdecl ServiceGatewayMemoryHook(int operation, void* pointer, size_t size, int block, long request, const unsigned char* filename, int line)
{
    if (s_serviceGatewayOwner.load(std::memory_order_relaxed) != CSystem::SystemThreadId())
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
        ++s_serviceGatewayAllocations;
        if (s_serviceGatewayDelayUntil != 0)
        {
            const uint64_t deadline = s_serviceGatewayDelayUntil;
            s_serviceGatewayDelayUntil = 0;
            s_serviceGatewayDelayed = true;
            while (NetInterface::monotonicMilliseconds() < deadline) { CSystem::Sleep(1); }
        }
        if (s_serviceGatewayRejectAfter == 0)
        {
            return 0;
        }
        if (s_serviceGatewayRejectAfter > 0)
        {
            --s_serviceGatewayRejectAfter;
        }
    }
    return 1;
}
#endif


NetSenderServiceGatewayTest::NetSenderServiceGatewayTest(NetSenderServiceGatewayState& state) :
m_state(&state),
m_expectedClients(0),
m_expectedChannels(),
m_clientCloses(),
m_clients(0),
m_services(0),
m_throw(false),
m_bad(false)
{
    for (uint32_t index = 0; index < 8; ++index)
    {
        m_expectedChannels[index] = index + 1;
    }
}

void NetSenderServiceGatewayTest::onGatewayServiceReady()
{
    m_bad = true;
}

void NetSenderServiceGatewayTest::onGatewayClientReady(uint64_t channel, uint32_t role, const NetInterfaceOrigin& origin)
{
    (void)channel;
    (void)role;
    (void)origin;
    m_bad = true;
}

bool NetSenderServiceGatewayTest::onGatewayClientFrame(uint64_t channel, uint32_t role,
    const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin)
{
    (void)channel;
    (void)role;
    (void)frame;
    (void)origin;
    m_bad = true;
    return true;
}

void NetSenderServiceGatewayTest::onGatewayClientClosed(uint64_t channel, int32_t reason)
{
    (void)reason;
    ++m_clients;
    if (channel == 0 || m_expectedClients > 8)
    {
        m_bad = true;
    }
    else
    {
        uint32_t index = 0;
        while (index < m_expectedClients && m_expectedChannels[index] != channel)
        {
            ++index;
        }
        if (index == m_expectedClients || ++m_clientCloses[index] != 1)
        {
            m_bad = true;
        }
    }
    m_bad = m_bad || m_state->m_clients.count(channel) != 0 || m_services != 0;
    if (m_state->closing())
    {
        m_bad = m_bad || m_state->poll();
    }
    if (m_throw)
    {
        throw 7;
    }
}

void NetSenderServiceGatewayTest::onGatewayServiceClosed(int32_t reason)
{
    ++m_services;
    m_bad = m_bad || !allClientsClosed() || !m_state->m_clients.empty() || m_state->m_phase != NET_SERVICE_CLOSED ||
        m_state->m_reason != reason || !m_state->m_key.empty() || m_state->poll();
    m_state->fail(NI_PROTOCOL_ERROR);
    m_bad = m_bad || m_state->m_reason != reason;
    if (m_throw)
    {
        throw 8;
    }
}

bool NetSenderServiceGatewayTest::allClientsClosed() const
{
    if (m_bad || m_expectedClients > 8 || m_clients != m_expectedClients) { return false; }
    for (uint32_t index = 0; index < m_expectedClients; ++index)
    {
        if (m_clientCloses[index] != 1) { return false; }
    }
    return true;
}

bool NetSenderServiceGatewayTest::run()
{
    // 总数相等但漏掉2并重复1的反例必须由实际观察器拒绝。
    {
        NetSenderLocalInbox inbox;
        NetSenderServiceGatewayState state(inbox);
        NetSenderServiceGatewayTest listener(state);
        listener.m_expectedClients = 8;
        const uint64_t reported[] = { 1, 1, 3, 4, 5, 6, 7, 8 };
        for (uint64_t id : reported) { listener.onGatewayClientClosed(id, NI_CANCELLED); }
        if (listener.allClientsClosed()) { return false; }
    }
    // 稀疏身份2必须独立登记；同总数的身份1、重复、遗漏及额外通知都不能通过。
    for (uint32_t scenario = 0; scenario < 5; ++scenario)
    {
        NetSenderLocalInbox inbox;
        NetSenderServiceGatewayState state(inbox);
        NetSenderServiceGatewayTest listener(state);
        listener.m_expectedClients = 1;
        listener.m_expectedChannels[0] = 2;
        if (scenario != 3)
        {
            listener.onGatewayClientClosed(scenario == 1 ? 1 : 2, NI_CANCELLED);
        }
        if (scenario == 2 || scenario == 4)
        {
            listener.onGatewayClientClosed(scenario == 2 ? 2 : 3, NI_CANCELLED);
        }
        if (listener.allClientsClosed() != (scenario == 0))
        {
            return false;
        }
    }
#if defined(_WIN32) && defined(_DEBUG)
    NetGatewayCrtHookScope hooks;
    s_serviceGatewayOwner.store(CSystem::SystemThreadId(), std::memory_order_relaxed);
#endif
    {
        NetSenderLocalInbox inbox;
        NetSenderServiceGateway service(inbox);
        NetSenderServiceGatewayState* state = service.*netServiceTestMember(NetServiceTestGatewayState());
        if (state->m_window != 1048576 || service.configureReceiveWindow(65536) != NI_OK || state->m_window != 65536 ||
            service.configureReceiveWindow(0) != NI_INVALID_ARGUMENT || service.configureReceiveWindow(65537) != NI_INVALID_ARGUMENT ||
            service.configureReceiveWindow(1048577) != NI_INVALID_ARGUMENT || state->m_window != 65536 ||
            service.configureReceiveWindow(1048576) != NI_OK || state->m_window != 1048576)
        {
            return false;
        }
        state->m_phase = NET_SERVICE_CONNECTING;
        if (service.configureReceiveWindow(65536) != NI_INVALID_STATE || state->m_window != 1048576)
        {
            return false;
        }
        state->m_phase = NET_SERVICE_IDLE;
    }
#if defined(_WIN32) && defined(_DEBUG)
    {
        NetSenderLocalInbox inbox;
        NetSenderServiceGatewayState state(inbox);
        NetSenderServiceGatewayTest listener(state);
        state.m_listener = &listener;
        state.m_phase = NET_SERVICE_AUTHENTICATED;
        state.m_channels = 8;
        state.m_weight = 1;
        state.m_registrationDeadline = NetInterface::monotonicMilliseconds() + 1000;
        s_serviceGatewayDelayUntil = state.m_registrationDeadline;
        s_serviceGatewayDelayed = false;
        const _CRT_ALLOC_HOOK previous = _CrtSetAllocHook(ServiceGatewayMemoryHook);
        state.poll();
        _CrtSetAllocHook(previous);
        s_serviceGatewayDelayUntil = 0;
        // 未连接的 link 一旦误提交会返回 INVALID_STATE；必须先按原登记期限收敛。
        if (!s_serviceGatewayDelayed || state.m_reason != NI_TIMEOUT || state.m_phase != NET_SERVICE_CLOSED ||
            listener.m_services != 1 || listener.m_bad || state.poll())
        {
            return false;
        }
    }
#endif
    const uint64_t now = NetInterface::monotonicMilliseconds();
    uint32_t cycles = 1;
#if defined(_WIN32) && defined(_DEBUG)
    cycles = 32;
#endif
    for (uint32_t mode = 0; mode < 3; ++mode)
    {
        for (uint32_t step = 0; step < cycles; ++step)
        {
            NetSenderLocalInbox inbox;
            NetSenderServiceGatewayState state(inbox);
            NetSenderServiceGatewayTest listener(state);
            state.m_listener = &listener;
            state.m_phase = mode == 0 ? NET_SERVICE_AUTHENTICATED : NET_SERVICE_READY;
            state.m_registrationDeadline = NetInterface::monotonicMilliseconds() + 5000;
            state.m_channels = 8;
            state.m_weight = 1;
            state.m_key.assign(64, 'q');
            if (mode == 1)
            {
                state.m_outgoingClose = 1;
                state.m_outgoingCloseSince = NetInterface::monotonicMilliseconds();
            }
            if (mode == 2)
            {
                if (!ServiceGatewayCreateClients(state, 2))
                {
                    return false;
                }
                listener.m_expectedClients = 2;
                state.close(1, NI_CANCELLED);
                state.close(2, NI_CANCELLED, false);
            }
            bool escaped = false;
#if defined(_WIN32) && defined(_DEBUG)
            s_serviceGatewayRejectAfter = static_cast<int32_t>(step);
            const _CRT_ALLOC_HOOK previous = _CrtSetAllocHook(ServiceGatewayMemoryHook);
#endif
            try
            {
                state.poll();
            }
            catch (...)
            {
                escaped = true;
            }
#if defined(_WIN32) && defined(_DEBUG)
            _CrtSetAllocHook(previous);
            s_serviceGatewayRejectAfter = -1;
            if (step == 0 && state.m_reason != NI_NO_MEMORY)
            {
                return false;
            }
#endif
            if (escaped || state.m_polling || state.m_phase != NET_SERVICE_CLOSED || state.poll() ||
                listener.m_bad || listener.m_services != 1 || !listener.allClientsClosed())
            {
                std::printf("Service gateway failure mode=%u step=%u escaped=%u phase=%u polling=%u clients=%u services=%u\n",
                    mode, step, escaped ? 1U : 0U, state.m_phase, state.m_polling ? 1U : 0U, listener.m_clients, listener.m_services);
                return false;
            }
        }
    }
    {
        NetSenderLocalInbox inbox;
        NetSenderServiceGatewayState state(inbox);
        NetSenderServiceGatewayTest listener(state);
        state.m_listener = &listener;
        state.m_phase = NET_SERVICE_READY;
        state.m_outgoingClose = 1;
        state.m_config.m_closeMs = 1;
        uint64_t at = NetInterface::monotonicMilliseconds();
        while (at <= state.m_config.m_closeMs) { at = NetInterface::monotonicMilliseconds(); }
        state.m_outgoingCloseSince = at - state.m_config.m_closeMs;
        if (state.poll() || state.m_reason != NI_LIMIT_EXCEEDED || state.poll() ||
            listener.m_services != 1 || listener.m_clients != 0 || listener.m_bad)
        {
            return false;
        }
    }
    for (uint32_t throws = 0; throws < 2; ++throws)
    {
        NetSenderLocalInbox inbox;
        NetSenderServiceGatewayState state(inbox);
        NetSenderServiceGatewayTest listener(state);
        listener.m_throw = throws != 0;
        state.m_listener = &listener;
        state.m_phase = NET_SERVICE_READY;
        if (!ServiceGatewayCreateClients(state, 8))
        {
            return false;
        }
        listener.m_expectedClients = 8;
        state.fail(NI_CANCELLED);
        state.fail(NI_PROTOCOL_ERROR);
#if defined(_WIN32) && defined(_DEBUG)
        s_serviceGatewayRejectAfter = 0;
        s_serviceGatewayAllocations = 0;
        const _CRT_ALLOC_HOOK previous = _CrtSetAllocHook(ServiceGatewayMemoryHook);
#endif
        const bool active = state.poll();
#if defined(_WIN32) && defined(_DEBUG)
        _CrtSetAllocHook(previous);
        s_serviceGatewayRejectAfter = -1;
        if (s_serviceGatewayAllocations != 0)
        {
            return false;
        }
#endif
        if (active || state.m_polling || state.m_phase != NET_SERVICE_CLOSED || state.m_reason != NI_CANCELLED ||
            listener.m_bad || !listener.allClientsClosed() || listener.m_services != 1)
        {
            return false;
        }
    }
    {
        NetSenderLocalInbox inbox;
        NetSenderServiceGatewayState state(inbox);
        NetSenderServiceGatewayTest listener(state);
        state.m_listener = &listener;
        if (state.poll() || state.m_polling || state.closing())
        {
            return false;
        }
        state.m_phase = NET_SERVICE_READY;
        if (!ServiceGatewayCreateClients(state, 2))
        {
            return false;
        }
        listener.m_expectedClients = 2;
        state.close(1, NI_CANCELLED, false);
        state.collectClosed(now);
        if (listener.m_clients != 1 || listener.m_clientCloses[0] != 1 || listener.m_clientCloses[1] != 0 ||
            listener.m_services != 0 || state.m_clients.count(2) != 1 ||
            state.m_phase != NET_SERVICE_READY || listener.m_bad)
        {
            return false;
        }
        state.fail(0);
        if (state.poll() || !listener.allClientsClosed() || listener.m_services != 1 || listener.m_bad)
        {
            return false;
        }
    }
    {
        NetSenderLocalInbox inbox;
        NetSenderServiceGatewayState state(inbox);
        NetSenderServiceGatewayTest listener(state);
        state.m_listener = &listener;
        state.m_phase = NET_SERVICE_READY;
        listener.m_throw = true;
        if (!ServiceGatewayCreateClients(state, 2))
        {
            return false;
        }
        listener.m_expectedClients = 2;
        // 先略过活动的1，再在2的终态回调中失败；必须在本轮回收1，不能遗留到析构。
        state.close(2, NI_CANCELLED, false);
        state.m_polling = true;
        state.collectClosed(now);
        state.m_polling = false;
        if (!state.m_clients.empty() || !listener.allClientsClosed() || listener.m_bad ||
            state.m_reason != NI_INVALID_STATE || state.poll() || listener.m_services != 1)
        {
            return false;
        }
    }
    std::printf("Service gateway lifecycle fault_cycles=%u PASS\n", cycles * 3);
    return true;
}

bool NetSenderServiceGatewayTest::clockBoundary()
{
    NetSenderLocalInbox inbox;
    NetSenderServiceGatewayState state(inbox);
    state.m_phase = NET_SERVICE_READY;
    NetInterfaceTlsOptions tls = {};
    tls.server = 1;
    tls.entropy = CSystem::secureRandomBytesCallback;
    tls.handshakeTimeoutMs = 60000;
    tls.certificate = reinterpret_cast<const uint8_t*>(mbedtls_test_srv_crt_rsa_sha256_pem);
    tls.certificateSize = static_cast<uint32_t>(mbedtls_test_srv_crt_rsa_sha256_pem_len);
    tls.privateKey = reinterpret_cast<const uint8_t*>(mbedtls_test_srv_key_rsa_pem);
    tls.privateKeySize = static_cast<uint32_t>(mbedtls_test_srv_key_rsa_pem_len);
    NetObjectReference<NetSenderServiceGatewayClient> entry;
    if (state.m_clientPool->create(entry, tls, NI_LINK_CLIENT) != NI_OK) { return false; }
    if (entry->m_connection.status() < 0) { return false; }
    state.m_clients.insert(std::make_pair(UINT64_C(1), std::move(entry)));
    NetSenderServiceGatewayClient& client = *state.m_clients.begin()->second;
    // 模拟link.poll回调在本轮时间之后1ms更新活动，不伪装TLS已握手。
    const uint64_t base = NetInterface::monotonicMilliseconds() + 60000;
    client.m_lastReceive = base + 1;
    const uint64_t times[] = {base, base + 1, base + 45000, base + 45001};
    for (uint32_t index = 0; index < 4; ++index)
    {
        state.pump(1, client, times[index]);
        if (client.m_closing != (index == 3) || (index == 3 && client.m_reason != NI_TIMEOUT))
        {
            std::printf("Service clock now=%llu last=%llu closed=%u reason=%d FAIL\n",
                static_cast<unsigned long long>(times[index]), static_cast<unsigned long long>(client.m_lastReceive),
                client.m_closing ? 1U : 0U, client.m_reason);
            return false;
        }
    }
    return true;
}