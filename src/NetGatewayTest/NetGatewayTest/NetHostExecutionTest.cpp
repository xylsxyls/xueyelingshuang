// 本单元检查静态链接的 NetWork 私有执行者，公开及私有声明来自同一源码目录。
#ifndef STATIC_LIB
#define STATIC_LIB
#endif
#ifndef NET_HOST_EXECUTION_STANDALONE
#include "../../NetWork/NetWork/src/NetWorkAPI.h"
#endif
#include "NetHostExecutionTest.h"
#include "LibuvTcp/LibuvTcpAPI.h"
#ifndef NET_HOST_EXECUTION_STANDALONE
#include "NetInterface/NetInterfaceAPI.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "CSystem/CSystemAPI.h"
#include "NetTestTlsCertificates.h"
#include "NetIsolatedTest.h"
#include "../../NetWork/NetWork/src/NetWorkWorker.h"
#include "../../NetWork/NetWork/src/NetWorkClientState.h"
#include <atomic>
#include <cstring>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif
#endif
#include <chrono>
#include <cstdio>
#include <thread>
#include <stdexcept>
#include <memory>

NetHostExecutionTest::NetHostExecutionTest() :
m_peer(0), m_received(0), m_closed(0), m_failed(false), m_loop(nullptr)
{

}

void NetHostExecutionTest::connected(void* context, uint64_t peer)
{
    NetHostExecutionTest& test = *static_cast<NetHostExecutionTest*>(context);
    test.m_peer = peer;
    if (LibuvTcp::hostLoopWait(test.m_loop, LibuvTcp::hostLoopBegin(test.m_loop), 1) >= 0 ||
        LibuvTcp::hostLoopDestroy(test.m_loop) >= 0)
    {
        test.m_failed = true;
    }
}

void NetHostExecutionTest::data(void* context, uint64_t peer, const uint8_t* bytes, uint32_t size)
{
    (void)peer;
    NetHostExecutionTest& test = *static_cast<NetHostExecutionTest*>(context);
    for (uint32_t index = 0; index < size; ++index)
    {
        if (bytes[index] != static_cast<uint8_t>('1' + test.m_received % 6))
        {
            test.m_failed = true;
        }
        ++test.m_received;
    }
}

void NetHostExecutionTest::writable(void* context, uint64_t peer)
{
    (void)context;
    (void)peer;
}

void NetHostExecutionTest::closed(void* context, uint64_t peer, int32_t reason)
{
    (void)peer;
    (void)reason;
    ++static_cast<NetHostExecutionTest*>(context)->m_closed;
}

int NetHostExecutionTest::run()
{
    for (uint32_t failure = 1; failure <= 7; ++failure)
    {
        bool cleaned = false;
        const int result = runWithFailure(failure, cleaned);
        if (result != 100 + static_cast<int>(failure) || !cleaned)
        {
            return 20 + static_cast<int>(failure);
        }
    }
    bool cleaned = false;
    const int result = runWithFailure(0, cleaned);
    return result != 0 ? result : (cleaned ? 0 : 12);
}

int NetHostExecutionTest::runWithFailure(uint32_t failure, bool& cleaned)
{
    // 观察者先构造、最后析构，所有资源回收回调仍借用有效的观察者。
    NetHostExecutionTest listener;
    NetHostExecutionTest client;
    void* server = nullptr;
    void* sender = nullptr;
    void* previous = nullptr;
    bool exchanged = false;
    void* loop = nullptr;
    cleaned = true;
    if (LibuvTcp::hostLoopCreate(&loop) != 0)
    {
        return 1;
    }
    /** 所有提前返回和异常都先释放宿主，再恢复绑定并回收循环
    @param [in] ownedLoop 本用例独占的循环，非空且尚未销毁
    @return 无返回值；捕获的cleaned在任一回收操作失败时置false
    */
    const auto cleanup = [&](void* ownedLoop)
    {
        if (sender != nullptr && LibuvTcp::hostDestroy(sender) != 0)
        {
            cleaned = false;
        }
        if (server != nullptr && LibuvTcp::hostDestroy(server) != 0)
        {
            cleaned = false;
        }
        if (exchanged && LibuvTcp::hostLoopExchange(previous) != ownedLoop)
        {
            cleaned = false;
        }
        if (LibuvTcp::hostLoopDestroy(ownedLoop) != 0)
        {
            cleaned = false;
        }
    };
    std::unique_ptr<void, decltype(cleanup)> resources(loop, cleanup);
    if (failure == 1)
    {
        return 101;
    }
    const auto started = std::chrono::steady_clock::now();
    if (LibuvTcp::hostLoopWait(loop, LibuvTcp::hostLoopBegin(loop), 40) != 0)
    {
        return 2;
    }
    const auto idle = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
    if (idle < 25 || idle > 1000)
    {
        return 3;
    }
    // 先记录后发布，即使调用wait前通知已经合并也不能睡满期限。
    for (uint32_t turn = 0; turn < 200; ++turn)
    {
        const uint64_t observed = LibuvTcp::hostLoopBegin(loop);
        LibuvTcp::hostLoopWake(loop);
        if (LibuvTcp::hostLoopWait(loop, observed, 500) != 0)
        {
            return 4;
        }
        LibuvTcp::hostLoopWait(loop, LibuvTcp::hostLoopBegin(loop), 0);
    }
    const uint64_t observed = LibuvTcp::hostLoopBegin(loop);
    const auto waking = std::chrono::steady_clock::now();
    // 无参数、无返回值；延迟30毫秒后唤醒借用的真实循环，以覆盖等待期间跨线程发布。
    std::thread producer([loop]()
    {
        // 输入无返回值；延迟模拟等待开始后另一线程发布工作。
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        LibuvTcp::hostLoopWake(loop);
    });
    const int32_t waited = LibuvTcp::hostLoopWait(loop, observed, 1000);
    producer.join();
    const auto wakeMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - waking).count();
    if (waited != 0 || wakeMs > 500)
    {
        return 5;
    }
    previous = LibuvTcp::hostLoopExchange(loop);
    exchanged = true;
    listener.m_loop = client.m_loop = loop;
    if (failure == 2)
    {
        return 102;
    }
    uint64_t peer = 0;
    if (LibuvTcp::hostCreate(nullptr, &listener, connected, data, writable, closed, &server) != 0)
    {
        return 6;
    }
    if (failure == 3)
    {
        return 103;
    }
    if (LibuvTcp::hostCreate(nullptr, &client, connected, data, writable, closed, &sender) != 0)
    {
        return 6;
    }
    if (failure == 4)
    {
        return 104;
    }
    if (LibuvTcp::hostListen(server, "127.0.0.1", 0, 8) != 0)
    {
        return 6;
    }
    if (failure == 5)
    {
        return 105;
    }
    if (LibuvTcp::hostConnect(sender, "127.0.0.1", LibuvTcp::hostLocalPort(server), &peer) != 0)
    {
        return 6;
    }
    if (failure == 6)
    {
        return 106;
    }
    for (uint32_t turn = 0; turn < 100 && (listener.m_peer == 0 || client.m_peer == 0); ++turn)
    {
        LibuvTcp::hostLoopWait(loop, LibuvTcp::hostLoopBegin(loop), 50);
    }
    if (listener.m_peer == 0 || client.m_peer == 0 || listener.m_failed || client.m_failed)
    {
        return 7;
    }
    if (LibuvTcp::post(sender, peer, reinterpret_cast<const uint8_t*>("123456"), 6) != 0)
    {
        return 8;
    }
    for (uint32_t turn = 0; turn < 100 && listener.m_received != 6; ++turn)
    {
        LibuvTcp::hostLoopWait(loop, LibuvTcp::hostLoopBegin(loop), 50);
    }
    if (listener.m_received != 6 || listener.m_failed)
    {
        return 9;
    }
    if (failure == 7)
    {
        return 107;
    }
    // 另一个监听仍活动时，销毁客户端必须立即收敛，而不是等待整个共同循环退出。
    if (LibuvTcp::hostDestroy(sender) != 0)
    {
        return 10;
    }
    sender = nullptr;
    if (client.m_closed != 1 || LibuvTcp::hostLoopDestroy(loop) >= 0)
    {
        return 10;
    }
    if (LibuvTcp::hostDestroy(server) != 0)
    {
        return 11;
    }
    server = nullptr;
    if (listener.m_closed != 1)
    {
        return 11;
    }
    resources.reset();
    if (!cleaned)
    {
        return 12;
    }
    std::printf("EVENT_LOOP_PASS idleMs=%lld wakeMs=%lld wakeBeforeWait=200 sharedChannels=2\n",
        static_cast<long long>(idle), static_cast<long long>(wakeMs));
    return 0;
}

#ifdef NET_HOST_EXECUTION_STANDALONE
int main()
{
    const int result = NetHostExecutionTest::run();
    std::printf("EVENT_LOOP_RESULT %d\n", result);
    return result;
}
#endif

void NetHostExecutionTest::check()
{
    if (run() != 0) { throw std::runtime_error("shared host loop"); }
#ifndef NET_HOST_EXECUTION_STANDALONE
    NetExecution execution;
    NetExecutionScope scope(execution);
    execution.begin();
    // 不同起点时钟只传递剩余量；多个期限取最早值，不被后来的长期限覆盖。
    NetExecution::deadline(10005, 10000);
    NetExecution::deadline(10900, 10000);
    const auto started = std::chrono::steady_clock::now();
    if (execution.wait(1000) != NI_OK || std::chrono::steady_clock::now() - started > std::chrono::milliseconds(250))
    {
        throw std::runtime_error("short protocol deadline exceeded by idle wait");
    }
    execution.begin();
    NetExecution::deadline(9, 10);
    const auto expired = std::chrono::steady_clock::now();
    if (execution.wait(1000) != NI_OK || std::chrono::steady_clock::now() - expired > std::chrono::milliseconds(250))
    {
        throw std::runtime_error("expired protocol deadline blocked");
    }
    execution.begin();
    NetExecution::progress();
    const auto progressed = std::chrono::steady_clock::now();
    if (execution.wait(1000) != NI_OK || std::chrono::steady_clock::now() - progressed > std::chrono::milliseconds(250))
    {
        throw std::runtime_error("owner progress unexpectedly blocked");
    }
    execution.begin();
    const auto reset = std::chrono::steady_clock::now();
    if (execution.wait(40) != NI_OK || std::chrono::steady_clock::now() - reset < std::chrono::milliseconds(25))
    {
        throw std::runtime_error("completed deadline leaked into next idle turn");
    }
    std::printf("EVENT_DEADLINE_PASS earliest=5 expired=0 reset=40\n");
#endif
}

#ifndef NET_HOST_EXECUTION_STANDALONE
ExecutionFaultHost* ExecutionFaultHost::m_current = nullptr;

ExecutionFaultHost::ExecutionFaultHost(uint32_t value) :
m_mode(value), m_armed(false), m_gated(false), m_release(false), m_bad(false), m_fired(0), m_loops(0),
m_loopDestroyed(0), m_hosts(0), m_hostDestroyed(0), m_waking(0), m_waiting(0), m_target(nullptr)
{

}

int32_t ExecutionFaultHost::createLoop(void** instance)
{
    const int32_t result = LibuvTcp::hostLoopCreate(instance);
    if (result == 0)
    {
        ++m_current->m_loops;
        if (m_current->m_target.exchange(*instance) != nullptr)
        {
            m_current->m_bad = true;
        }
    }
    return result;
}

int32_t ExecutionFaultHost::destroyLoop(void* instance)
{
    if (m_current->m_waking.load() || m_current->m_waiting.load() || m_current->m_target.load() != instance || m_current->m_loopDestroyed.load())
    {
        m_current->m_bad = true;
    }
    const int32_t result = LibuvTcp::hostLoopDestroy(instance);
    if (result == 0)
    {
        ++m_current->m_loopDestroyed;
    }
    else
    {
        m_current->m_bad = true;
    }
    return result;
}

int32_t ExecutionFaultHost::wait(void* instance, uint64_t observed, uint32_t timeoutMs)
{
    ExecutionFaultHost& host = *m_current;
    if (host.m_loopDestroyed.load() || host.m_target.load() != instance)
    {
        host.m_bad = true;
    }
    if (host.m_armed.load() && host.m_mode != 3 && host.m_fired.fetch_add(1) == 0)
    {
        host.m_armed = false;
        if (host.m_mode == 2)
        {
            throw std::runtime_error("execution wait deliberate failure");
        }
        return -1;
    }
    if (host.m_armed.load() && host.m_mode == 3)
    {
        // 真实 wait 调用进入后才允许生产者提交触发 wake，确保队列尚未由消费者读取
        ++host.m_waiting;
        host.m_gated = true;
        const uint64_t until = NetInterface::monotonicMilliseconds() + 2000;
        while (!host.m_release.load() && NetInterface::monotonicMilliseconds() < until)
        {
            CSystem::Sleep(1);
        }
        --host.m_waiting;
        if (!host.m_release.load())
        {
            host.m_bad = true;
            return -1;
        }
        return 0;
    }
    ++host.m_waiting;
    const int32_t result = LibuvTcp::hostLoopWait(instance, observed, timeoutMs);
    --host.m_waiting;
    return result;
}

void ExecutionFaultHost::wake(void* instance)
{
    ExecutionFaultHost& host = *m_current;
    ++host.m_waking;
    if (host.m_loopDestroyed.load() || host.m_target.load() != instance)
    {
        host.m_bad = true;
    }
    const bool fault = host.m_mode == 3 && host.m_armed.exchange(false);
    if (fault)
    {
        ++host.m_fired;
        --host.m_waking;
        throw std::runtime_error("execution wake deliberate failure");
    }
    LibuvTcp::hostLoopWake(instance);
    --host.m_waking;
}

ExecutionFaultClient::ExecutionFaultClient() :
m_handle(nullptr), m_mainThread(CSystem::SystemThreadId()), m_owner(0), m_generation(0), m_id(0),
m_ready(0), m_results(0), m_closed(0), m_bad(false)
{

}

void ExecutionFaultClient::onReady(void* context, uint64_t generation, uint32_t requests, uint32_t chunk)
{
    ExecutionFaultClient& client = *static_cast<ExecutionFaultClient*>(context);
    if (!generation || requests != 32 || chunk != 4096 || CSystem::SystemThreadId() == client.m_mainThread || client.m_ready.load())
    {
        client.m_bad = true;
    }
    client.m_owner = CSystem::SystemThreadId();
    client.m_generation = generation;
    ++client.m_ready;
}

void ExecutionFaultClient::onResult(void* context, uint64_t generation, uint64_t id, uint32_t product, uint32_t type,
    uint32_t status, const uint8_t* bytes, uint32_t size)
{
    (void)bytes;
    ExecutionFaultClient& client = *static_cast<ExecutionFaultClient*>(context);
    if (generation != client.m_generation.load() || id != client.m_id.load() || product != 101 || type != 700 ||
        status != NI_RPC_UNAVAILABLE || size != 0 || client.m_closed.load() || client.m_results.load() ||
        CSystem::SystemThreadId() != client.m_owner.load())
    {
        client.m_bad = true;
    }
    ++client.m_results;
}

int32_t ExecutionFaultClient::onFrame(void* context, uint64_t generation, const NetInterfaceFrame* frame)
{
    (void)generation;
    (void)frame;
    static_cast<ExecutionFaultClient*>(context)->m_bad = true;
    return 1;
}

void ExecutionFaultClient::onClosed(void* context, uint64_t generation, int32_t reason, int32_t detail)
{
    (void)detail;
    ExecutionFaultClient& client = *static_cast<ExecutionFaultClient*>(context);
    if (generation != client.m_generation.load() || reason != NI_INVALID_STATE || client.m_results.load() != 1 ||
        client.m_closed.load() || CSystem::SystemThreadId() != client.m_owner.load())
    {
        client.m_bad = true;
    }
    ++client.m_closed;
}

ExecutionFaultSink::ExecutionFaultSink() :
m_requests(0), m_seen(0), m_bad(false)
{

}

int32_t ExecutionFaultSink::send(uint64_t endpoint, const NetInterfaceFrame& frame, const NetEndpointOrigin& origin)
{
    (void)endpoint;
    (void)origin;
    if (frame.m_kind == NI_CANCEL)
    {
        return NI_OK;
    }
    NetInterfaceRpcView view = {};
    if (frame.m_kind != NI_REQUEST || frame.m_productId != 101 || frame.m_messageType != 700 ||
        NetInterfaceRpc::parse(frame, view) != NI_OK || view.m_size != 3 || view.m_data[0] < 11 || view.m_data[0] > 12 ||
        view.m_data[1] != 0 || view.m_data[2] != 0xab)
    {
        m_bad = true;
        return NI_OK;
    }
    const uint32_t bit = 1U << (view.m_data[0] - 11);
    if (m_seen & bit)
    {
        m_bad = true;
    }
    m_seen |= bit;
    ++m_requests;
    return NI_OK;
}

void ExecutionFaultSink::close(uint64_t endpoint)
{
    (void)endpoint;
}

/** 保留具体断言作为子进程失败证据
@param [in] passed 当前独立预期的检查结果
@param [in] detail 非空诊断文本，仅本次调用借用，失败时由异常复制并交给子进程入口记录
*/
static void ExecutionFaultRequire(bool passed, const char* detail)
{
    if (!passed)
    {
        throw std::runtime_error(detail);
    }
}

int NetHostExecutionTest::workerFault(uint32_t mode)
{
    if (mode < 1 || mode > 3) { return 2; }
    ExecutionFaultHost host(mode);
    ExecutionFaultHost::m_current = &host;
    ExecutionFaultClient clients[2];
    ExecutionFaultSink sink;
    std::unique_ptr<NetPeerEndpointRouter> gateway;
    const int32_t baseline = CTaskThreadManager::instance().count();
    bool passed = false;
    try
    {
        NetHostFunctions functions = {};
        functions.structSize = sizeof(functions); functions.version = 1;
        /** 创建真实 TCP 宿主，并累计成功创建次数以核对最终回收
        @param [in] config 生产宿主配置，原样交给 LibuvTcp
        @param [in] observer 生产通道观察者，原样交给 LibuvTcp
        @param [in] connected 生产连接回调，原样交给 LibuvTcp
        @param [in] data 生产数据回调，原样交给 LibuvTcp
        @param [in] writable 生产可写回调，原样交给 LibuvTcp
        @param [in] closed 生产关闭回调，原样交给 LibuvTcp
        @param [out] instance 接收真实宿主实例，由生产通道持有
        @return 真实宿主创建结果，0 表示成功
        */
        functions.create = [](void* config, void* observer, NetHostConnected connected, NetHostData data,
            NetHostWritable writable, NetHostClosed closed, void** instance) -> int32_t
        {
            const int32_t result = LibuvTcp::hostCreate(config, observer, connected, data, writable, closed, instance);
            if (result == 0)
            {
                ++ExecutionFaultHost::m_current->m_hosts;
            }
            return result;
        };
        functions.listen = LibuvTcp::hostListen; functions.connect = LibuvTcp::hostConnect;
        functions.poll = LibuvTcp::hostPoll; functions.write = LibuvTcp::post;
        functions.pauseRead = LibuvTcp::hostPauseRead; functions.close = LibuvTcp::hostClose;
        functions.shutdown = LibuvTcp::hostShutdown;
        /** 销毁真实 TCP 宿主，并记录成功次数或回收失败
        @param [in] instance 生产通道请求销毁的真实宿主实例
        @return 真实宿主销毁结果，0 表示成功
        */
        functions.destroy = [](void* instance) -> int32_t
        {
            const int32_t result = LibuvTcp::hostDestroy(instance);
            if (result == 0)
            {
                ++ExecutionFaultHost::m_current->m_hostDestroyed;
            }
            else
            {
                ExecutionFaultHost::m_current->m_bad = true;
            }
            return result;
        };
        functions.localPort = LibuvTcp::hostLocalPort; functions.peerCount = LibuvTcp::hostPeerCount;
        functions.entropy = CSystem::secureRandomBytesCallback;
        functions.execution.create = ExecutionFaultHost::createLoop;
        functions.execution.exchange = LibuvTcp::hostLoopExchange;
        functions.execution.begin = LibuvTcp::hostLoopBegin;
        functions.execution.wait = ExecutionFaultHost::wait;
        functions.execution.wake = ExecutionFaultHost::wake;
        functions.execution.destroy = ExecutionFaultHost::destroyLoop;
        NetWorkWorkerConfig worker;
        worker.m_idleWaitMs = 20;
        ExecutionFaultRequire(NetWork::configureHost(functions) == NI_OK && NetWork::configureWorkers(1, worker, worker) == NI_OK,
            "execution fault host/worker configuration");
        gateway.reset(new NetPeerEndpointRouter(&sink));
        NetInterfaceTlsOptions tls = {};
        tls.server = 1;
        tls.certificate = reinterpret_cast<const uint8_t*>(mbedtls_test_srv_crt_rsa_sha256_pem);
        tls.certificateSize = static_cast<uint32_t>(mbedtls_test_srv_crt_rsa_sha256_pem_len);
        tls.privateKey = reinterpret_cast<const uint8_t*>(mbedtls_test_srv_key_rsa_pem);
        tls.privateKeySize = static_cast<uint32_t>(mbedtls_test_srv_key_rsa_pem_len);
        tls.handshakeTimeoutMs = 5000;
        ExecutionFaultRequire(gateway->listen("127.0.0.1", 0, tls) == NI_OK, "execution fault real listener");
        uint64_t service = 0;
        ExecutionFaultRequire(gateway->addService(101, false, 32, service) == NI_OK, "execution fault service registration");
        NetInterfaceClientOptions options = {};
        options.structSize = sizeof(options); options.version = 1;
        options.address = "127.0.0.1"; options.port = gateway->localPort();
        options.platform = 1; options.capabilities = 7; options.maxRequests = 32; options.maxChunk = 4096;
        options.handshakeTimeoutMs = options.tls.handshakeTimeoutMs = 5000;
        options.tls.hostname = "localhost";
        options.tls.authority = reinterpret_cast<const uint8_t*>(mbedtls_test_ca_crt_rsa_sha256_pem);
        options.tls.authoritySize = static_cast<uint32_t>(mbedtls_test_ca_crt_rsa_sha256_pem_len);
        const uint64_t deadline = NetInterface::monotonicMilliseconds() + 5000;
        for (uint32_t index = 0; index < 2; ++index)
        {
            NetInterfaceClientCallbacks callbacks = {};
            callbacks.structSize = sizeof(callbacks); callbacks.version = 1; callbacks.context = &clients[index];
            callbacks.ready = ExecutionFaultClient::onReady; callbacks.result = ExecutionFaultClient::onResult;
            callbacks.frame = ExecutionFaultClient::onFrame; callbacks.closed = ExecutionFaultClient::onClosed;
            std::memset(options.device, index + 1, sizeof(options.device));
            ExecutionFaultRequire(NetWork::instance().clientCreate(&callbacks, &clients[index].m_handle) == NI_OK &&
                NetWork::instance().clientConfigureDispatch(clients[index].m_handle, true) == NI_OK &&
                NetWork::instance().clientConnect(clients[index].m_handle, &options) == NI_OK, "execution fault real client start");
        }
        while (clients[0].m_ready.load() != 1 || clients[1].m_ready.load() != 1)
        {
            ExecutionFaultRequire(NetInterface::monotonicMilliseconds() < deadline && !clients[0].m_bad.load() && !clients[1].m_bad.load(),
                "execution fault TLS readiness deadline");
            gateway->poll(); CSystem::Sleep(1);
        }
        ExecutionFaultRequire(clients[0].m_owner.load() == clients[1].m_owner.load() && host.m_loops.load() == 1 &&
            CTaskThreadManager::instance().count() == baseline + 1, "clients must share one actual worker");
        for (uint32_t index = 0; index < 2; ++index)
        {
            uint64_t request = 0;
            const uint8_t body[] = {static_cast<uint8_t>(11 + index), 0, 0xab};
            ExecutionFaultRequire(NetWork::instance().clientBegin(clients[index].m_handle, 101, 700, 10000, &request) == NI_OK,
                "execution fault request reservation");
            clients[index].m_id = request;
            ExecutionFaultRequire(NetWork::instance().clientSend(clients[index].m_handle, request, body, sizeof(body)) == NI_OK,
                "execution fault real request submission");
        }
        while (sink.m_requests != 2)
        {
            ExecutionFaultRequire(NetInterface::monotonicMilliseconds() < deadline && !sink.m_bad, "requests must reach actual service before fault");
            gateway->poll(); CSystem::Sleep(1);
        }
        ExecutionFaultRequire(sink.m_seen == 3 && !sink.m_bad && clients[0].m_results.load() == 0 && clients[1].m_results.load() == 0,
            "both distinct requests must remain in flight");
        host.m_armed = true;
        if (mode == 3)
        {
            while (!host.m_gated.load())
            {
                ExecutionFaultRequire(NetInterface::monotonicMilliseconds() < deadline && !host.m_bad.load(), "wake fault wait gate");
                gateway->poll(); CSystem::Sleep(1);
            }
            const uint8_t body = 0x5a;
            NetInterfaceFrame queued = {};
            queued.m_kind = NI_DATA; queued.m_productId = 101; queued.m_requestId = 77;
            queued.m_payload = &body; queued.m_payloadSize = 1;
            const int32_t submitted = NetWork::instance().clientSendData(clients[0].m_handle, &queued);
            host.m_release = true;
            ExecutionFaultRequire(submitted == NI_OK && host.m_fired.load() == 1, "committed submission must trigger actual throwing wake");
        }
        while (clients[0].m_closed.load() != 1 || clients[1].m_closed.load() != 1 ||
            NetWork::instance().clientPoll(clients[0].m_handle) != NI_OK || NetWork::instance().clientPoll(clients[1].m_handle) != NI_OK)
        {
            ExecutionFaultRequire(NetInterface::monotonicMilliseconds() < deadline && !clients[0].m_bad.load() && !clients[1].m_bad.load() &&
                !host.m_bad.load() && !sink.m_bad, "shared worker fault must close both clients with original cause");
            gateway->poll(); CSystem::Sleep(1);
        }
        ExecutionFaultRequire(host.m_fired.load() == 1 && !host.m_bad.load() && !clients[0].m_bad.load() && !clients[1].m_bad.load() &&
            clients[0].m_results.load() == 1 && clients[1].m_results.load() == 1 && sink.m_requests == 2 && !sink.m_bad,
            "fault terminal identities and no business replay");
        passed = true;
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "WORKER_EXECUTION_FAULT mode=%u FAIL %s\n", mode, error.what());
    }
    catch (...) { std::fprintf(stderr, "WORKER_EXECUTION_FAULT mode=%u FAIL unexpected exception\n", mode); }
    // 原失败先落盘；无论哪条断言失败都先放行测试闸门，再仅回收本子进程拥有的客户端。
    host.m_armed = false;
    host.m_release = true;
    for (uint32_t index = 0; index < 2; ++index)
    {
        if (clients[index].m_handle) { NetWork::instance().clientClose(clients[index].m_handle, NI_CANCELLED); }
    }
    const uint64_t cleanupDeadline = NetInterface::monotonicMilliseconds() + 2000;
    for (uint32_t index = 0; index < 2; ++index)
    {
        while (clients[index].m_handle && NetInterface::monotonicMilliseconds() < cleanupDeadline)
        {
            if (NetWork::instance().clientPoll(clients[index].m_handle) == NI_OK &&
                NetWork::instance().clientDestroy(clients[index].m_handle) == NI_OK) { clients[index].m_handle = nullptr; break; }
            if (gateway) { gateway->poll(); }
            CSystem::Sleep(1);
        }
        if (clients[index].m_handle)
        {
            std::fprintf(stderr, "WORKER_EXECUTION_FAULT mode=%u FAIL owned cleanup deadline\n", mode);
            std::fflush(nullptr);
            ::_exit(1);
        }
    }
    gateway.reset();
    const bool reclaimed = host.m_loopDestroyed.load() == host.m_loops.load() && host.m_hostDestroyed.load() == host.m_hosts.load() &&
        host.m_waking.load() == 0 && host.m_waiting.load() == 0 && CTaskThreadManager::instance().count() == baseline;
    passed = passed && !host.m_bad.load() && host.m_loops.load() == 1 && host.m_loopDestroyed.load() == 1 &&
        host.m_hosts.load() >= 3 && host.m_hostDestroyed.load() == host.m_hosts.load() &&
        host.m_waking.load() == 0 && host.m_waiting.load() == 0 && CTaskThreadManager::instance().count() == baseline &&
        !sink.m_bad && sink.m_requests == 2 && sink.m_seen == 3 &&
        !clients[0].m_bad.load() && !clients[1].m_bad.load() && clients[0].m_closed.load() == 1 && clients[1].m_closed.load() == 1 &&
        clients[0].m_results.load() == 1 && clients[1].m_results.load() == 1;
    std::printf("WORKER_EXECUTION_FAULT mode=%u clients=2 received=%u faults=%u loops=%u destroyed=%u hosts=%u reclaimed=%u %s\n",
        mode, sink.m_requests, host.m_fired.load(), host.m_loops.load(), host.m_loopDestroyed.load(), host.m_hosts.load(),
        host.m_hostDestroyed.load(), passed ? "PASS" : "FAIL");
    if (!reclaimed)
    {
        // 尚未确认释放的宿主可能仍借用观察者；只终止本故障子进程，不让栈先销毁。
        std::fflush(nullptr);
        ::_exit(1);
    }
    ExecutionFaultHost::m_current = nullptr;
    return passed ? 0 : 1;
}

void NetHostExecutionTest::workerFaults()
{
    const uint64_t deadline = NetInterface::monotonicMilliseconds() + 30000;
    bool passed = true;
    for (uint32_t mode = 1; mode <= 3; ++mode)
    {
        const uint64_t now = NetInterface::monotonicMilliseconds();
        ExecutionFaultRequire(now < deadline, "worker execution fault shared total deadline");
        const char* arguments[] = {"--worker-execution-fault=1", "--worker-execution-fault=2", "--worker-execution-fault=3"};
        const uint32_t remaining = static_cast<uint32_t>(deadline - now);
        const int32_t result = NetIsolatedTest::run(arguments[mode - 1], remaining < 8000 ? remaining : 8000);
        passed = result == 0 && NetInterface::monotonicMilliseconds() < deadline && passed;
    }
    ExecutionFaultRequire(passed, "worker execution fault isolated child failed");
}
ExecutionWakeHost* ExecutionWakeHost::m_current = nullptr;

ExecutionWakeHost::ExecutionWakeHost() :
m_first(true), m_waiting(false), m_done(false), m_committed(false), m_bad(false),
m_drop(false), m_wakes(0), m_destroyed(0)
{
}

int32_t ExecutionWakeHost::create(void** instance)
{
    *instance = m_current;
    return m_current != nullptr ? 0 : -1;
}

void* ExecutionWakeHost::exchange(void* instance)
{
    if (instance != nullptr && instance != m_current) { m_current->m_bad = true; }
    return nullptr;
}

uint64_t ExecutionWakeHost::begin(void* instance)
{
    return static_cast<ExecutionWakeHost*>(instance)->m_wakes.load();
}

int32_t ExecutionWakeHost::wait(void* instance, uint64_t observed, uint32_t timeoutMs)
{
    (void)observed;
    ExecutionWakeHost& host = *static_cast<ExecutionWakeHost*>(instance);
    const bool first = host.m_first.exchange(false);
    if (first)
    {
        if (!host.m_entered.trySignal(true, false).committed ||
            !host.m_release.waitResult(2000).committed)
        {
            host.m_bad = true;
            return -1;
        }
        host.m_waiting = true;
    }
    const SemaphoreResult waited = host.m_signal.waitResult(timeoutMs);
    if (first)
    {
        host.m_committed = waited.committed;
        host.m_waiting = false;
        host.m_done = true;
    }
    if (waited.status != SEMAPHORE_OK && waited.status != SEMAPHORE_TIMEOUT)
    {
        host.m_bad = true;
        return -1;
    }
    return 0;
}

void ExecutionWakeHost::wake(void* instance)
{
    ExecutionWakeHost& host = *static_cast<ExecutionWakeHost*>(instance);
    ++host.m_wakes;
    if (!host.m_drop.load() && !host.m_signal.trySignal(true, false).committed)
    {
        host.m_bad = true;
    }
}

int32_t ExecutionWakeHost::destroy(void* instance)
{
    ExecutionWakeHost& host = *static_cast<ExecutionWakeHost*>(instance);
    if (host.m_waiting.load()) { host.m_bad = true; }
    ++host.m_destroyed;
    return 0;
}

int NetHostExecutionTest::workerWake(uint32_t mode)
{
    if (mode < 1 || mode > 4) { return 2; }
    ExecutionWakeHost host;
    ExecutionWakeHost::m_current = &host;
    NetWorkClientCallbacks callbacks = {};
    NetWorkClientOpaque client(callbacks);
    const int32_t baseline = CTaskThreadManager::instance().count();
    bool passed = false;
    try
    {
        NetHostExecutionFunctions functions = {};
        functions.create = ExecutionWakeHost::create;
        functions.exchange = ExecutionWakeHost::exchange;
        functions.begin = ExecutionWakeHost::begin;
        functions.wait = ExecutionWakeHost::wait;
        functions.wake = ExecutionWakeHost::wake;
        functions.destroy = ExecutionWakeHost::destroy;
        NetWorkWorkerConfig config;
        config.m_idleWaitMs = 200;
        ExecutionFaultRequire(NetExecution::configure(functions) == NI_OK &&
            NetWorkWorker::configure(1, config, config) == NI_OK, "wake worker configuration");
        int32_t status = NI_INVALID_STATE;
        client.m_worker = NetWorkWorker::acquire(true, status);
        ExecutionFaultRequire(status == NI_OK && client.m_worker &&
            host.m_entered.waitResult(2000).committed && !client.m_notified.load(),
            "wake must reach actual worker wait entry");
        host.m_drop = mode == 4;
        if (mode == 2)
        {
            ExecutionFaultRequire(host.m_release.trySignal(true, false).committed, "wake wait gate release");
            const uint64_t until = NetInterface::monotonicMilliseconds() + 2000;
            while (!host.m_waiting.load() && !host.m_done.load() && NetInterface::monotonicMilliseconds() < until)
            {
                CSystem::Sleep(1);
            }
            ExecutionFaultRequire(host.m_waiting.load() && !host.m_done.load(), "wake actual wait began");
        }
        if (mode == 3)
        {
            // 反例故意只置持久谓词，旧用例会误判通过；本用例必须观察不到许可。
            client.m_notified = true;
        }
        else
        {
            NetWorkClientOpaque::wake(&client);
        }
        if (mode != 2)
        {
            ExecutionFaultRequire(host.m_release.trySignal(true, false).committed, "wake pre-wait gate release");
        }
        const uint64_t until = NetInterface::monotonicMilliseconds() + 2000;
        while (!host.m_done.load() && NetInterface::monotonicMilliseconds() < until)
        {
            CSystem::Sleep(1);
        }
        passed = host.m_done.load() && host.m_committed.load() == (mode < 3) && client.m_notified.load() &&
            host.m_wakes.load() == (mode == 3 ? 0U : 1U) && !host.m_bad.load();
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "WORKER_WAKE mode=%u FAIL %s\n", mode, error.what());
    }
    catch (...) { std::fprintf(stderr, "WORKER_WAKE mode=%u FAIL unexpected exception\n", mode); }
    // 先放开等待，再归还唯一worker租约；不让清理通知改写已固定的测试结论。
    host.m_drop = false;
    host.m_release.trySignal(true, false);
    const int32_t released = NetWorkWorker::release(client.m_worker);
    passed = passed && released == NI_OK && !client.m_worker && !host.m_bad.load() &&
        host.m_destroyed.load() == 1 && CTaskThreadManager::instance().count() == baseline;
    std::printf("WORKER_WAKE mode=%u committed=%u %s\n", mode, host.m_committed.load() ? 1U : 0U,
        passed ? "PASS" : "FAIL");
    if (client.m_worker)
    {
        // 仅隔离子进程；保留尚未收回的宿主借用，不能让观察者栈先析构。
        std::fflush(nullptr);
        ::_exit(1);
    }
    ExecutionWakeHost::m_current = nullptr;
    return passed ? 0 : 1;
}

void NetHostExecutionTest::workerWakes()
{
    const char* options[] = {"--worker-wake=1", "--worker-wake=2", "--worker-wake=3", "--worker-wake=4"};
    for (uint32_t mode = 0; mode < 4; ++mode)
    {
        if (NetIsolatedTest::run(options[mode], 5000) != 0)
        {
            throw std::runtime_error("worker real wait notification contract");
        }
    }
}

#endif