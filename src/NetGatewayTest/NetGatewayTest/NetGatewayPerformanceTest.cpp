#include "NetGatewayPerformanceTest.h"
#include "LibuvTcp/LibuvTcpAPI.h"
#include "NetGatewayOneWayTest.h"
#include "NetInterface/NetConnectionPoolConfig.h"
#include "CStringManager/CStringManagerAPI.h"
#include "CSystem/CSystemAPI.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <thread>
#include <set>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>

/** 取得高分辨率计时频率，初始化在启动生产者前由主线程完成
@return 每秒计数，0表示系统计时不可用
*/
static uint64_t PerformanceFrequency()
{
    LARGE_INTEGER frequency = {};
    return QueryPerformanceFrequency(&frequency) && frequency.QuadPart > 0 ?
        static_cast<uint64_t>(frequency.QuadPart) : 0;
}
#endif

/** 返回单调微秒数，仅用于同一进程内计时
@return Windows高分辨率性能计数微秒数；其他平台或计时不可用时使用steady_clock
*/
static uint64_t PerformanceNow()
{
#ifdef _WIN32
    static const uint64_t frequency = PerformanceFrequency();
    LARGE_INTEGER counter = {};
    if (frequency != 0 && QueryPerformanceCounter(&counter) && counter.QuadPart >= 0)
    {
        const uint64_t ticks = static_cast<uint64_t>(counter.QuadPart);
        return ticks / frequency * 1000000ULL + ticks % frequency * 1000000ULL / frequency;
    }
#endif
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

/** 严格解析有界无符号十进制参数
@param [in] text NUL结尾参数
@param [out] value 有效时赋值
@return 是否为不溢出的纯十进制数
*/
static bool PerformanceNumber(const char* text, uint32_t& value)
{
    value = 0;
    if (text == nullptr || *text == 0)
    {
        return false;
    }
    for (; *text; ++text)
    {
        if (*text < '0' || *text > '9' || value > (UINT32_MAX - (*text - '0')) / 10)
        {
            return false;
        }
        value = value * 10 + (*text - '0');
    }
    return true;
}

/** 可选的测试线程亲和性；不设置时保留系统调度，库本身不固定CPU
@param [in] variable 指定逻辑处理器编号的测试环境变量，未设置为成功空操作
@return 配置生效或未设置时true，平台不支持/参数错误/系统拒绝时false
*/
static bool PerformancePinThread(const char* variable)
{
    const char* requested = std::getenv(variable);
    if (requested == nullptr)
    {
        return true;
    }
#ifdef _WIN32
    uint32_t processor = 0;
    if (!PerformanceNumber(requested, processor) || processor >= sizeof(DWORD_PTR) * 8)
    {
        return false;
    }
    const DWORD_PTR mask = static_cast<DWORD_PTR>(1) << processor;
    DWORD_PTR allowed = 0;
    DWORD_PTR available = 0;
    if (!GetProcessAffinityMask(GetCurrentProcess(), &allowed, &available) || (mask & allowed) == 0 ||
        SetThreadAffinityMask(GetCurrentThread(), mask) == 0 || GetCurrentProcessorNumber() != processor)
    {
        return false;
    }
    std::printf("ONEWAY_CPU %s=%u thread=%lu\n", variable, processor, static_cast<unsigned long>(GetCurrentThreadId()));
    return true;
#else
    return false;
#endif
}

NetGatewayPerformanceSlot::NetGatewayPerformanceSlot() :
m_request(0),
m_started(0),
m_received(0)
{

}

NetGatewayPerformanceTest* NetGatewayPerformanceTest::s_active = nullptr;

NetGatewayPerformanceTest::NetGatewayPerformanceTest() :
m_wireSent(0),
m_observers(nullptr),
m_wireReceived(0),
m_client(nullptr),
m_window(128),
m_callbackThread(0),
m_generation(0),
m_closes(0),
m_completed(0),
m_failure(0),
m_stopping(false),
m_submitted(0),
m_backpressure(),
m_producersPrepared(0),
m_firstSubmission(),
m_lastResponse(0),
m_lastSubmission()
{

}

NetGatewayPerformanceTest::~NetGatewayPerformanceTest()
{
    NetGatewayPerformanceObserver* observer = m_observers.load(std::memory_order_acquire);
    while (observer != nullptr)
    {
        NetGatewayPerformanceObserver* next = observer->m_next;
        delete observer;
        observer = next;
    }
}

void NetGatewayPerformanceTest::onSessionReady(uint64_t generation, uint32_t maxRequests, uint32_t maxChunk)
{
    if (generation == 0 || maxRequests < m_window || maxChunk == 0 || m_generation.load() != 0)
    {
        std::fprintf(stderr, "PERFORMANCE_READY_FAILED generation=%llu requests=%u window=%u chunk=%u\n",
            static_cast<unsigned long long>(generation), maxRequests, m_window, maxChunk);
        m_failure.store(NI_PROTOCOL_ERROR);
    }
    else
    {
        std::printf("PERFORMANCE_READY {\"window\":%u,\"negotiatedWindow\":%u,\"maxChunk\":%u}\n",
            m_window, maxRequests, maxChunk);
    }
    m_callbackThread.store(CSystem::SystemThreadId());
    m_generation.store(generation);
}

void NetGatewayPerformanceTest::onSessionResult(uint64_t generation, uint64_t requestId, uint32_t product,
    uint32_t type, uint32_t status, const uint8_t* bytes, uint32_t size)
{
    if (!m_slots || generation != m_generation.load() || product != 1 || type != 0x7345 || status != NI_RPC_SUCCESS ||
        size != m_body.size() || (size != 0 && (bytes == nullptr || std::memcmp(bytes, m_body.data(), size) != 0)))
    {
        m_failure.store(NI_PROTOCOL_ERROR);
        return;
    }
    for (uint32_t index = 0; index < m_window; ++index)
    {
        NetGatewayPerformanceSlot& slot = m_slots[index];
        if (slot.m_request.load(std::memory_order_acquire) == requestId && requestId != 0)
        {
            const uint32_t result = m_completed.load(std::memory_order_relaxed);
            if (result >= m_latency.size())
            {
                m_failure.store(NI_PROTOCOL_ERROR);
                return;
            }
            const uint64_t received = PerformanceNow();
            m_latency[result] = received - slot.m_started;
            if (result + 1 == m_latency.size()) { m_lastResponse = received; }
            ++slot.m_received;
            slot.m_request.store(0, std::memory_order_release);
            m_completed.store(result + 1, std::memory_order_release);
            for (uint32_t waiter = 0; waiter < 5; ++waiter)
            {
                m_progress[waiter].signal();
            }
            return;
        }
    }
    m_failure.store(NI_PROTOCOL_ERROR);
}

bool NetGatewayPerformanceTest::onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame)
{
    (void)generation;
    (void)frame;
    m_failure.store(NI_PROTOCOL_ERROR);
    return true;
}

void NetGatewayPerformanceTest::onSessionClosed(uint64_t generation, int32_t reason, int32_t detail)
{
    const uint32_t prior = m_closes.fetch_add(1);
    if (!m_stopping.load() || generation == 0 || generation != m_generation.load() || reason != NI_OK || prior != 0)
    {
        std::fprintf(stderr, "PERFORMANCE_CLOSED generation=%llu reason=%d detail=%d prior=%u\n",
            static_cast<unsigned long long>(generation), reason, detail, prior);
        m_failure.store(reason == NI_OK ? NI_INVALID_STATE : reason);
    }
}

bool NetGatewayPerformanceTest::closedOnce() const
{
    return m_generation.load() != 0 && m_closes.load() == 1 && m_failure.load() == 0;
}

bool NetGatewayPerformanceTest::finishClient()
{
    if (m_client == nullptr)
    {
        return false;
    }
    NetWork& sender = NetWork::instance();
    m_stopping.store(true);
    sender.uninitGateway(m_client);
    int32_t state = NI_READY;
    while ((state = sender.pollGateway(m_client)) == NI_READY)
    {
        CSystem::sleepPrecise(1);
    }
    bool clean = state == NI_OK;
    while (sender.destroyClient(m_client) != NI_OK)
    {
        // 失败句柄仍归本例持有。实际回收后才允许监听器离开作用域。
        clean = false;
        sender.pollGateway(m_client);
        CSystem::sleepPrecise(1);
    }
    return closedOnce() && clean;
}

bool NetGatewayPerformanceTest::awaitProducers(uint64_t deadline)
{
    m_producersPrepared.fetch_sub(1);
    while (m_producersPrepared.load() != 0 && m_failure.load() == 0)
    {
        if (PerformanceNow() >= deadline) { m_failure.store(NI_TIMEOUT); break; }
        std::this_thread::yield();
    }
    return m_failure.load() == 0;
}

void NetGatewayPerformanceTest::produce(uint32_t producer, uint32_t producers, uint32_t count,
    bool synchronous, uint64_t deadline)
{
    NetWork& sender = NetWork::instance();
    uint32_t sent = 0;
    if (!awaitProducers(deadline)) { return; }
    m_firstSubmission[producer] = PerformanceNow();
    while (sent < count && m_failure.load() == 0 && PerformanceNow() < deadline)
    {
        bool advanced = false;
        for (uint32_t index = producer; index < m_window && sent < count; index += producers)
        {
            NetGatewayPerformanceSlot& slot = m_slots[index];
            if (slot.m_request.load(std::memory_order_acquire) != 0)
            {
                continue;
            }
            uint64_t request = 0;
            int32_t result = sender.beginRequest(m_client, 1, 0x7345, 10000, request);
            if (result == NI_LIMIT_EXCEEDED)
            {
                continue;
            }
            if (result != NI_OK || request == 0)
            {
                m_failure.store(result == NI_OK ? NI_PROTOCOL_ERROR : result);
                return;
            }
            slot.m_started = PerformanceNow();
            slot.m_request.store(request, std::memory_order_release);
            do
            {
                result = synchronous ? sender.sendRequest(m_client, request, m_body.data(), static_cast<uint32_t>(m_body.size())) :
                    sender.postRequest(m_client, request, m_body.data(), static_cast<uint32_t>(m_body.size()));
                if (result == NI_LIMIT_EXCEEDED)
                {
                    m_progress[producer].wait(1000);
                }
            } while (result == NI_LIMIT_EXCEEDED && m_failure.load() == 0 && PerformanceNow() < deadline);
            if (result != NI_OK)
            {
                m_failure.store(result);
                return;
            }
            ++sent;
            advanced = true;
        }
        if (!advanced)
        {
            m_progress[producer].wait(1000);
        }
    }
    if (sent != count && m_failure.load() == 0)
    {
        m_failure.store(NI_TIMEOUT);
    }
}

int32_t NetGatewayPerformanceTest::createHost(void* providerContext, void* observerContext, NetHostConnected connected,
    NetHostData data, NetHostWritable writable, NetHostClosed closed, void** instance)
{
    NetGatewayPerformanceTest* owner = static_cast<NetGatewayPerformanceTest*>(providerContext);
    if (!PerformancePinThread("NET_GATEWAY_PERF_OWNER_CPU"))
    {
        *instance = nullptr;
        return NI_INVALID_ARGUMENT;
    }
    try
    {
        std::unique_ptr<NetGatewayPerformanceObserver> observer(new NetGatewayPerformanceObserver());
        observer->m_context = observerContext;
        observer->m_connected = connected;
        observer->m_data = data;
        observer->m_writable = writable;
        observer->m_closed = closed;
        observer->m_owner = owner;
        NetGatewayPerformanceObserver* borrowed = observer.get();
        borrowed->m_next = owner->m_observers.load(std::memory_order_relaxed);
        // 节点在执行者退出前不会被删除；只有发布指针竞争，采样和收发回调均不访问表头。
        while (!owner->m_observers.compare_exchange_weak(borrowed->m_next, borrowed,
            std::memory_order_release, std::memory_order_relaxed))
        {
        }
        observer.release();
        return LibuvTcp::hostCreate(nullptr, borrowed, hostConnected, hostData, hostWritable, hostClosed, instance);
    }
    catch (...)
    {
        *instance = nullptr;
        return -1;
    }
}

int32_t NetGatewayPerformanceTest::writeHost(void* instance, uint64_t peer, const uint8_t* bytes, uint32_t size)
{
    const int32_t result = LibuvTcp::post(instance, peer, bytes, size);
    if (result == 0) { s_active->m_wireSent.fetch_add(size, std::memory_order_relaxed); }
    return result;
}

void NetGatewayPerformanceTest::hostConnected(void* context, uint64_t peer)
{
    NetGatewayPerformanceObserver* observer = static_cast<NetGatewayPerformanceObserver*>(context);
    observer->m_connected(observer->m_context, peer);
}

void NetGatewayPerformanceTest::hostData(void* context, uint64_t peer, const uint8_t* bytes, uint32_t size)
{
    NetGatewayPerformanceObserver* observer = static_cast<NetGatewayPerformanceObserver*>(context);
    observer->m_owner->m_wireReceived.fetch_add(size, std::memory_order_relaxed);
    observer->m_data(observer->m_context, peer, bytes, size);
}

void NetGatewayPerformanceTest::hostWritable(void* context, uint64_t peer)
{
    NetGatewayPerformanceObserver* observer = static_cast<NetGatewayPerformanceObserver*>(context);
    observer->m_writable(observer->m_context, peer);
}

void NetGatewayPerformanceTest::hostClosed(void* context, uint64_t peer, int32_t reason)
{
    NetGatewayPerformanceObserver* observer = static_cast<NetGatewayPerformanceObserver*>(context);
    observer->m_closed(observer->m_context, peer, reason);
}

bool NetGatewayPerformanceTest::batch(uint32_t count, uint32_t producers, bool synchronous, bool report)
{
    m_latency.assign(count, 0);
    m_completed.store(0);
    for (uint32_t waiter = 0; waiter < 5; ++waiter) { m_progress[waiter].reset(); }
    for (uint32_t index = 0; index < m_window; ++index)
    {
        m_slots[index].m_received = 0;
    }
    const uint64_t wireSent = m_wireSent.load();
    const uint64_t wireReceived = m_wireReceived.load();
    m_lastResponse = 0;
    const uint64_t deadline = PerformanceNow() + 120000000;
    std::vector<std::thread> threads;
    threads.reserve(producers);
    m_producersPrepared.store(producers);
    try
    {
        for (uint32_t index = 0; index < producers; ++index)
        {
            threads.push_back(std::thread(&NetGatewayPerformanceTest::produce, this, index, producers,
                count / producers + (index < count % producers ? 1 : 0), synchronous, deadline));
        }
    }
    catch (...)
    {
        m_failure.store(NI_NO_MEMORY);
    }
    for (size_t index = 0; index < threads.size(); ++index)
    {
        threads[index].join();
    }
    while (m_completed.load(std::memory_order_acquire) != count && m_failure.load() == 0 && PerformanceNow() < deadline)
    {
        m_progress[4].wait(1000);
    }
    const uint64_t started = *std::min_element(m_firstSubmission, m_firstSubmission + producers);
    if (m_failure.load() != 0 || m_completed.load(std::memory_order_acquire) != count ||
        started == 0 || m_lastResponse <= started || m_lastResponse >= deadline)
    {
        std::fprintf(stderr, "PERFORMANCE_FAILED result=%d received=%u expected=%u\n", m_failure.load(), m_completed.load(), count);
        return false;
    }
    if (report)
    {
        const uint64_t elapsed = m_lastResponse - started;
        std::sort(m_latency.begin(), m_latency.end());
        const uint64_t bytes = static_cast<uint64_t>(count) * m_body.size();
        std::printf("PERFORMANCE_RESULT {\"bodyBytes\":%u,\"requests\":%u,\"responses\":%u,\"clientSentBodyBytes\":%llu,"
            "\"clientReceivedBodyBytes\":%llu,\"elapsedUs\":%llu,\"requestsPerSecond\":%.3f,\"p50Us\":%llu,\"p95Us\":%llu,"
            "\"p99Us\":%llu,\"producers\":%u,\"method\":\"%s\",\"producerReceived\":[",
            static_cast<uint32_t>(m_body.size()), count, count, static_cast<unsigned long long>(bytes),
            static_cast<unsigned long long>(bytes), static_cast<unsigned long long>(elapsed),
            1000000.0 * count / elapsed, static_cast<unsigned long long>(m_latency[count / 2]),
            static_cast<unsigned long long>(m_latency[(count * 95) / 100]),
            static_cast<unsigned long long>(m_latency[(count * 99) / 100]), producers, synchronous ? "send" : "post");
        for (uint32_t producer = 0; producer < producers; ++producer)
        {
            uint32_t received = 0;
            for (uint32_t index = producer; index < m_window; index += producers)
            {
                received += m_slots[index].m_received;
            }
            std::printf("%s%u", producer ? "," : "", received);
        }
        std::printf("],\"window\":%u,\"tcpSentBytes\":%llu,\"tcpReceivedBytes\":%llu}\n", m_window,
            static_cast<unsigned long long>(m_wireSent.load() - wireSent),
            static_cast<unsigned long long>(m_wireReceived.load() - wireReceived));
    }
    return true;
}

void NetGatewayPerformanceTest::produceData(uint32_t producer, uint32_t count, bool synchronous, uint64_t deadline)
{
    if (!PerformancePinThread("NET_GATEWAY_PERF_PRODUCER_CPU"))
    {
        m_failure.store(NI_INVALID_ARGUMENT);
        return;
    }
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_DATA;
    frame.m_productId = 1;
    frame.m_messageType = 0x7351;
    frame.m_payload = m_body.empty() ? nullptr : m_body.data();
    frame.m_payloadSize = static_cast<uint32_t>(m_body.size());
    NetWork& sender = NetWork::instance();
    NetWorkSenderState* client = m_senders.empty() ? m_client : m_senders[producer % m_senders.size()];
    if (!awaitProducers(deadline)) { return; }
    uint32_t submitted = 0;
    for (uint32_t index = 0; index < count; ++index)
    {
        // 总计时仍覆盖每条消息；期限每1024条检查一次，不把逐条读时钟当成库成本。
        if (m_failure.load(std::memory_order_relaxed) != 0 || ((index & 1023) == 0 && PerformanceNow() >= deadline))
        {
            m_failure.store(NI_TIMEOUT);
            break;
        }
        frame.m_requestId = (static_cast<uint64_t>(producer + 1) << 48) | (index + 1);
        int32_t result;
        if (index == 0) { m_firstSubmission[producer] = NetGatewayOneWayTest::now(); }
        do
        {
            result = synchronous ? sender.sendData(client, frame) : sender.postData(client, frame);
            if (result == NI_LIMIT_EXCEEDED)
            {
                ++m_backpressure[producer];
                // 没有人工在途窗口；实际容量不足时让执行者推进，不重新创建消息。
                std::this_thread::yield();
            }
        } while (result == NI_LIMIT_EXCEEDED && m_failure.load() == 0 && PerformanceNow() < deadline);
        if (result != NI_OK)
        {
            m_failure.store(result);
            break;
        }
        ++submitted;
    }
    m_lastSubmission[producer] = NetGatewayOneWayTest::now();
    // 主线程join后核对总数；生产者不为测试统计逐条争用同一个缓存行。
    m_submitted.fetch_add(submitted, std::memory_order_relaxed);
}

bool NetGatewayPerformanceTest::oneWay(uint32_t count, uint32_t producers, bool synchronous, const char* stopFile)
{
#ifndef _WIN32
    // 当前跨进程计时已验证Windows QPC；不把其他平台未经确认的时钟纪元当作相同。
    (void)count;
    (void)producers;
    (void)synchronous;
    (void)stopFile;
    return false;
#else
    const std::wstring stopPath = CStringManager::Utf8ToUnicode(stopFile);
    if (stopPath.empty() || CSystem::fileExists(stopPath))
    {
        return false;
    }
    std::vector<std::thread> threads;
    threads.reserve(producers);
    m_producersPrepared.store(producers);
    const uint64_t wireSent = m_wireSent.load();
    const uint64_t wireReceived = m_wireReceived.load();
    const uint64_t deadline = PerformanceNow() + (count > 1000000 ? UINT64_C(3570000000) : UINT64_C(120000000));
    if (NetGatewayOneWayTest::now() == 0)
    {
        return false;
    }
    try
    {
        for (uint32_t index = 0; index < producers; ++index)
        {
            threads.push_back(std::thread(&NetGatewayPerformanceTest::produceData, this, index,
                count / producers + (index < count % producers ? 1 : 0), synchronous, deadline));
        }
    }
    catch (...)
    {
        m_failure.store(NI_NO_MEMORY);
    }
    for (size_t index = 0; index < threads.size(); ++index)
    {
        threads[index].join();
    }
    const uint64_t started = *std::min_element(m_firstSubmission, m_firstSubmission + producers);
    const uint64_t finished = *std::max_element(m_lastSubmission, m_lastSubmission + producers);
    if (m_failure.load() != 0 || m_submitted.load() != count || started == 0 || finished < started)
    {
        std::fprintf(stderr, "ONEWAY_FAILED code=%d submitted=%u\n", m_failure.load(), m_submitted.load());
        return false;
    }
    uint64_t backpressure = 0;
    for (uint32_t index = 0; index < producers; ++index)
    {
        backpressure += m_backpressure[index];
    }
    std::printf("ONEWAY_SUBMITTED {\"submitted\":%u,\"startedUs\":%llu,\"submitFinishedUs\":%llu,\"backpressure\":%llu}\n",
        count, static_cast<unsigned long long>(started), static_cast<unsigned long long>(finished),
        static_cast<unsigned long long>(backpressure));
    std::fflush(stdout);
    // 提交完成后仍保持连接及执行者存活。此处检查不计入服务端已捕获的完成时间。
    while (m_failure.load() == 0 && PerformanceNow() < deadline)
    {
        if (CSystem::fileExists(stopPath))
        {
            std::printf("ONEWAY_WIRE {\"tcpSentBytes\":%llu,\"tcpReceivedBytes\":%llu}\n",
                static_cast<unsigned long long>(m_wireSent.load() - wireSent),
                static_cast<unsigned long long>(m_wireReceived.load() - wireReceived));
            return true;
        }
        CSystem::sleepPrecise(10);
    }
    return false;
#endif
}

int NetGatewayPerformanceTest::run(int argc, char** argv)
{
    uint32_t port = 0;
    uint32_t size = 0;
    uint32_t count = 0;
    uint32_t producers = 0;
    const bool fixed = argc == 8 && std::strcmp(argv[7], "fixed") == 0;
    const bool compact = argc == 8 && std::strcmp(argv[7], "compact") == 0;
    const bool oneWay = (argc == 7 || compact || fixed) && (std::strcmp(argv[5], "data-send") == 0 || std::strcmp(argv[5], "data-post") == 0);
    if ((!oneWay && argc != 6) || !PerformanceNumber(argv[1], port) || port == 0 || port > 65535 ||
        !PerformanceNumber(argv[2], size) || size > 1048560 || !PerformanceNumber(argv[3], count) || count < 8 || count > (oneWay ? 20000000U : 100000U) ||
        !PerformanceNumber(argv[4], producers) || (producers != 1 && producers != 4) ||
        (!oneWay && std::strcmp(argv[5], "send") != 0 && std::strcmp(argv[5], "post") != 0) || (oneWay && size > 65536))
    {
        return 2;
    }
    NetGatewayPerformanceTest test;
    NetWork& sender = NetWork::instance();
    s_active = &test;
    bool passed = false;
    uint32_t sessions = 1;
    uint32_t workers = 4;
    uint32_t queueInitial = 128;
    const char* requestedQueue = std::getenv("NET_GATEWAY_PERF_QUEUE_INITIAL");
    const char* requestedSessions = std::getenv("NET_GATEWAY_PERF_SESSIONS");
    const char* requestedWorkers = std::getenv("NET_GATEWAY_PERF_WORKERS");
    if ((requestedSessions != nullptr && (!PerformanceNumber(requestedSessions, sessions) ||
        (sessions != 1 && sessions != 4) || sessions > producers)) ||
        (requestedWorkers != nullptr && (!PerformanceNumber(requestedWorkers, workers) || workers == 0 || workers > 16))) { return 2; }
    if (requestedQueue != nullptr && (!PerformanceNumber(requestedQueue, queueInitial) || queueInitial < 128 || queueInitial > 20000001U))
    {
        return 2;
    }
    NetConnectionPoolConfig connectionPools;
    if (fixed) { connectionPools.fixedUseFrameHeaders(); }
    NetSenderSubmissionPools submissionPools;
    submissionPools.m_queue.initialCapacity = queueInitial;
    if (queueInitial > submissionPools.m_queue.maximumCapacity)
    {
        submissionPools.m_queue.maximumCapacity = queueInitial;
    }
    std::vector<std::unique_ptr<NetGatewayPerformanceTest>> extra;
    try
    {
        const char* window = oneWay ? nullptr : std::getenv("NET_GATEWAY_PERF_WINDOW");
        if (window != nullptr && (!PerformanceNumber(window, test.m_window) || test.m_window < producers || test.m_window > 128))
        {
            return 2;
        }
        test.m_slots.reset(new NetGatewayPerformanceSlot[test.m_window]);
        test.m_body.resize(size);
        for (uint32_t index = 0; index < size; ++index)
        {
            test.m_body[index] = size == 6 ? static_cast<uint8_t>('1' + index) : static_cast<uint8_t>(index * 31U + 17U);
        }
        NetHostFunctions functions = {};
        functions.structSize = sizeof(functions);
        functions.version = 1;
        functions.context = &test;
        functions.create = NetGatewayPerformanceTest::createHost;
        functions.listen = LibuvTcp::hostListen;
        functions.connect = LibuvTcp::hostConnect;
        functions.poll = LibuvTcp::hostPoll;
        functions.write = NetGatewayPerformanceTest::writeHost;
        functions.pauseRead = LibuvTcp::hostPauseRead;
        functions.close = LibuvTcp::hostClose;
        functions.shutdown = LibuvTcp::hostShutdown;
        functions.destroy = LibuvTcp::hostDestroy;
        functions.localPort = LibuvTcp::hostLocalPort;
        functions.peerCount = LibuvTcp::hostPeerCount;
        functions.entropy = CSystem::secureRandomBytesCallback;
        functions.execution.create = LibuvTcp::hostLoopCreate;
        functions.execution.exchange = LibuvTcp::hostLoopExchange;
        functions.execution.begin = LibuvTcp::hostLoopBegin;
        functions.execution.wait = LibuvTcp::hostLoopWait;
        functions.execution.wake = LibuvTcp::hostLoopWake;
        functions.execution.destroy = LibuvTcp::hostLoopDestroy;
        NetSenderGatewayOptions options = {};
        options.m_network.structSize = sizeof(options.m_network);
        options.m_network.version = 1;
        options.m_network.address = "127.0.0.1";
        options.m_network.port = port;
        options.m_network.platform = 1;
        // 只在显式请求时增加紧凑 DATA 帧能力，正文压缩继续关闭。
        options.m_network.capabilities = compact ? (7U | 16U) : 7U;
        options.m_network.maxRequests = test.m_window;
        options.m_network.maxChunk = 65536;
        options.m_network.handshakeTimeoutMs = 10000;
        options.m_network.tls.handshakeTimeoutMs = 10000;
        int32_t setup = NetWork::configureHost(functions);
        if (setup == NI_OK) { setup = CSystem::secureRandomBytesCallback(nullptr, options.m_network.device, sizeof(options.m_network.device)); }
        if (setup == NI_OK) { setup = sender.createClient(test.m_client); }
        if (setup == NI_OK) { setup = sender.prepareGateway(test.m_client); }
        if (setup == NI_OK && fixed) { setup = sender.configureConnectionPools(test.m_client, connectionPools); }
        if (setup == NI_OK && requestedQueue != nullptr && queueInitial != 128) { setup = sender.configureSubmissionPools(test.m_client, submissionPools); }
        if (setup == NI_OK) { setup = NetWork::configureWorkers(workers); }
        if (setup == NI_OK) { setup = sender.configureDispatch(test.m_client, std::strstr(argv[5], "send") != nullptr); }
        if (setup == NI_OK) { setup = sender.connectServiceGateway(test.m_client, 1, options, &test); }
        passed = setup == NI_OK;
        if (!passed) { std::fprintf(stderr, "PERFORMANCE_SETUP_FAILED code=%d\n", setup); }
        const uint64_t deadline = PerformanceNow() + 15000000;
        while (passed && test.m_generation.load() == 0 && test.m_failure.load() == 0 && PerformanceNow() < deadline)
        {
            CSystem::sleepPrecise(1);
        }
        passed = passed && test.m_generation.load() != 0 && test.m_failure.load() == 0;
        if (!passed) { std::fprintf(stderr, "PERFORMANCE_CONNECT_FAILED generation=%llu code=%d\n", static_cast<unsigned long long>(test.m_generation.load()), test.m_failure.load()); }
        if (passed)
        {
            test.m_senders.push_back(test.m_client);
            for (uint32_t session = 1; session < sessions && passed; ++session)
            {
                extra.push_back(std::unique_ptr<NetGatewayPerformanceTest>(new NetGatewayPerformanceTest));
                NetGatewayPerformanceTest& child = *extra.back();
                child.m_body = test.m_body;
                child.m_window = test.m_window;
                child.m_slots.reset(new NetGatewayPerformanceSlot[child.m_window]);
                setup = sender.createClient(child.m_client);
                if (setup == NI_OK) { setup = sender.prepareGateway(child.m_client); }
                if (setup == NI_OK && fixed) { setup = sender.configureConnectionPools(child.m_client, connectionPools); }
                if (setup == NI_OK && requestedQueue != nullptr && queueInitial != 128) { setup = sender.configureSubmissionPools(child.m_client, submissionPools); }
                if (setup == NI_OK) { setup = sender.configureDispatch(child.m_client, std::strstr(argv[5], "send") != nullptr); }
                if (setup == NI_OK) { setup = CSystem::secureRandomBytesCallback(nullptr, options.m_network.device, sizeof(options.m_network.device)); }
                if (setup == NI_OK) { setup = sender.connectServiceGateway(child.m_client, 1, options, &child); }
                while (setup == NI_OK && child.m_generation.load() == 0 && child.m_failure.load() == 0 && PerformanceNow() < deadline)
                {
                    CSystem::Sleep(0);
                }
                passed = setup == NI_OK && child.m_generation.load() != 0 && child.m_failure.load() == 0;
                if (passed) { test.m_senders.push_back(child.m_client); }
            }
        }
        if (passed)
        {
            const bool send = std::strstr(argv[5], "send") != nullptr;
            // 在预热和计时之前用真实就绪回调核对执行者分配，不能只回显环境变量。
            std::set<uint32_t> activeWorkers;
            activeWorkers.insert(test.m_callbackThread.load());
            for (size_t index = 0; index < extra.size(); ++index)
            {
                activeWorkers.insert(extra[index]->m_callbackThread.load());
            }
            const uint32_t expectedWorkers = send ? (std::min)(workers, sessions) : 1U;
            passed = activeWorkers.count(0) == 0 && activeWorkers.size() == expectedWorkers;
            std::printf("PERFORMANCE_CONFIGURATION {\"workers\":%u,\"activeWorkers\":%u,\"sessions\":%u,\"parallel\":%u,\"verified\":%u}\n",
                workers, static_cast<uint32_t>(activeWorkers.size()), sessions, send ? 1U : 0U, passed ? 1U : 0U);
            if (!passed) { std::fputs("PERFORMANCE_DISPATCH_MISMATCH\n", stderr); }
            if (passed) { passed = test.batch(size >= 65536 ? 8 : 64, producers, send, false); }
            for (size_t index = 0; index < extra.size() && passed; ++index)
            {
                passed = extra[index]->batch(size >= 65536 ? 8 : 64, 1, send, false);
            }
            if (passed) { passed = oneWay ? test.oneWay(count, producers, send, argv[6]) : test.batch(count, producers, send, true); }
        }
    }
    catch (...)
    {
        passed = false;
    }
    for (size_t index = 0; index < extra.size(); ++index)
    {
        passed = extra[index]->finishClient() && passed;
    }
    passed = test.finishClient() && passed;
    s_active = nullptr;
    return passed && test.m_failure.load() == 0 ? 0 : 1;
}

#ifdef NET_GATEWAY_PERFORMANCE_STANDALONE
int main(int argc, char** argv)
{
    return NetGatewayPerformanceTest::run(argc, argv);
}
#endif
void NetGatewayPerformanceTest::observerConcurrency()
{
    // 只在本用例内注入通知；真实性能运行使用同一终态检查。
    const uint64_t generations[] = {2, 2, 0, 1, 2, 2};
    const uint32_t counts[] = {1, 0, 1, 1, 2, 1};
    for (unsigned scenario = 0; scenario < 6; ++scenario)
    {
        NetGatewayPerformanceTest observer;
        observer.m_generation.store(2);
        observer.m_stopping.store(true);
        for (uint32_t call = 0; call < counts[scenario]; ++call)
        {
            observer.onSessionClosed(generations[scenario], scenario == 5 ? NI_TRUNCATED : NI_OK, 0);
        }
        if (observer.closedOnce() != (scenario == 0))
        {
            throw std::runtime_error("Performance session close oracle accepted the wrong terminal sequence");
        }
    }
    NetGatewayPerformanceTest owner;
    std::atomic<bool> start(false);
    std::atomic<unsigned> failures(0);
    std::thread workers[4];
    uint32_t identities[32] = {};
    try
    {
        for (unsigned worker = 0; worker < 4; ++worker)
        {
            // 无参数、无返回值；等待统一起跑后为本工作线程创建并销毁八个真实宿主，异常结果累计到 failures。
            workers[worker] = std::thread([&, worker]() {
                while (!start.load()) { std::this_thread::yield(); }
                for (unsigned item = 0; item < 8; ++item)
                {
                    const unsigned index = worker * 8 + item;
                    identities[index] = index;
                    void* host = nullptr;
                    const int32_t created = createHost(&owner, &identities[index],
                        // 未命名参数依次为借用上下文和连接号，本场景不观察就绪；无返回值。
                        [](void*, uint64_t) {},
                        // 未命名参数依次为借用上下文、连接号、借用正文、正文长度，本场景不处理输入；无返回值。
                        [](void*, uint64_t, const uint8_t*, uint32_t) {},
                        // 未命名参数依次为借用上下文和连接号，本场景不观察可写通知；无返回值。
                        [](void*, uint64_t) {},
                        // 未命名参数依次为借用上下文、连接号和诊断码，本场景不观察错误；无返回值。
                        [](void*, uint64_t, int32_t) {}, &host);
                    if (created != NI_OK || host == nullptr) { ++failures; }
                    if (host != nullptr && LibuvTcp::hostDestroy(host) != NI_OK) { ++failures; }
                }
            });
        }
    }
    catch (...)
    {
        ++failures;
    }
    start.store(true);
    for (unsigned worker = 0; worker < 4; ++worker)
    {
        if (workers[worker].joinable()) { workers[worker].join(); }
    }
    bool seen[32] = {};
    bool passed = failures.load() == 0;
    unsigned count = 0;
    for (const NetGatewayPerformanceObserver* entry = owner.m_observers.load(std::memory_order_acquire);
        entry != nullptr && count <= 32; entry = entry->m_next)
    {
        ++count;
        const NetGatewayPerformanceObserver& observer = *entry;
        unsigned index = 0;
        while (index < 32 && observer.m_context != &identities[index]) { ++index; }
        if (index == 32 || seen[index] || observer.m_owner != &owner)
        {
            passed = false;
        }
        else { seen[index] = true; }
    }
    if (!passed || count != 32) { throw std::runtime_error("Concurrent performance observers lost ownership"); }
}