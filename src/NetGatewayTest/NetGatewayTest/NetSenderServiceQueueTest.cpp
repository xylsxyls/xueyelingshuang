#include "NetServiceTestAccess.h"
#include "NetSenderTestAccess.h"
#include <LibuvTcp/LibuvTcpAPI.h>
#include "NetSenderServiceQueueTest.h"
#include "NetServiceRegistrationHeapScope.h"
#include "NetIsolatedTest.h"
#include "NetSenderServiceWhiteBoxCases.h"
#include "NetWorkConcurrencyTestCases.h"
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
#include <atomic>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#endif

#if defined(_WIN32) && defined(_DEBUG)
// 在钩子读取任何可变预算之前核对拥有线程，其他线程的分配直接放行。
static std::atomic<DWORD> s_serviceManagedOwner(0);
// 只由已核对的审计线程读写；负数表示不拒绝分配。
static int32_t s_serviceManagedRejectAfter = -1;
// 当前拥有线程本轮实际请求的普通分配数，包含失败请求。
static uint32_t s_serviceManagedAllocations = 0;
// 当前拥有线程本轮因预算耗尽实际拒绝的分配数。
static uint32_t s_serviceManagedRejected = 0;
// 仅拥有线程读取，首次拒绝后是否立即恢复后续分配。
static bool s_serviceManagedSingle = false;
// 只延迟拥有线程在本作用域的首次分配，以观察登记解析跨过绝对期限。
static uint32_t s_serviceAllocationPauseMs = 0;

/** 对独立审计的当前线程注入普通CRT分配失败，不影响其他线程或CRT内部块
@param [in] operation 分配、重分配或释放操作
@param [in] pointer 未使用的原地址
@param [in] size 未使用的请求长度
@param [in] block CRT块类型
@param [in] request 未使用的分配序号
@param [in] filename 未使用的来源文件
@param [in] line 未使用的来源行号
@return TRUE允许，FALSE仅拒绝当前拥有线程预算耗尽的分配
*/
static int __cdecl ServiceManagedMemoryHook(int operation, void* pointer, size_t size, int block,
    long request, const unsigned char* filename, int line)
{
    (void)pointer; (void)size; (void)request; (void)filename; (void)line;
    if (s_serviceManagedOwner.load(std::memory_order_relaxed) != GetCurrentThreadId() ||
        _BLOCK_TYPE(block) == _CRT_BLOCK || (operation != _HOOK_ALLOC && operation != _HOOK_REALLOC))
    {
        return TRUE;
    }
    ++s_serviceManagedAllocations;
    if (s_serviceManagedAllocations == 1 && s_serviceAllocationPauseMs)
    {
        ::Sleep(s_serviceAllocationPauseMs);
    }
    if (s_serviceManagedRejectAfter == 0)
    {
        ++s_serviceManagedRejected;
        if (s_serviceManagedSingle) { s_serviceManagedRejectAfter = -1; }
        return FALSE;
    }
    if (s_serviceManagedRejectAfter > 0) { --s_serviceManagedRejectAfter; }
    return TRUE;
}

NetServiceRegistrationHeapScope::NetServiceRegistrationHeapScope(int32_t budget, bool single, uint32_t pauseMs) : m_previous(nullptr)
{
    s_serviceManagedRejectAfter = budget;
    s_serviceManagedSingle = single;
    s_serviceAllocationPauseMs = pauseMs;
    s_serviceManagedAllocations = 0;
    s_serviceManagedRejected = 0;
    s_serviceManagedOwner.store(GetCurrentThreadId(), std::memory_order_relaxed);
    m_previous = _CrtSetAllocHook(ServiceManagedMemoryHook);
}

NetServiceRegistrationHeapScope::~NetServiceRegistrationHeapScope()
{
    _CrtSetAllocHook(m_previous);
    s_serviceManagedOwner.store(0, std::memory_order_relaxed);
    s_serviceManagedRejectAfter = -1;
}

uint32_t NetServiceRegistrationHeapScope::attempts() const
{
    return s_serviceManagedAllocations;
}

uint32_t NetServiceRegistrationHeapScope::rejected() const
{
    return s_serviceManagedRejected;
}

/** 用真实分配验证预算已启用且只约束安装线程，安装期间不创建测试线程
*/
static void ServiceRegistrationHookCheck()
{
    std::atomic<bool> begin(false), done(false), otherAllowed(false);
    // 无参数、无返回值；在旁支线程等待测试启动，尝试一次实际分配并记录成功与完成状态。
    std::thread other([&]() {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!begin.load() && std::chrono::steady_clock::now() < deadline) { Sleep(0); }
        void* bytes = std::malloc(32);
        otherAllowed.store(bytes != nullptr);
        std::free(bytes);
        done.store(true);
    });
    void* denied = nullptr;
    uint32_t rejected = 0;
    bool completedUnderHook = false;
    {
        NetServiceRegistrationHeapScope heap(0);
        begin.store(true);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!done.load() && std::chrono::steady_clock::now() < deadline) { Sleep(0); }
        completedUnderHook = done.load();
        denied = std::malloc(32);
        rejected = heap.rejected();
    }
    other.join();
    const bool valid = completedUnderHook && otherAllowed.load() && denied == nullptr && rejected != 0;
    std::free(denied);
    if (!valid) { throw std::runtime_error("service allocation hook inactive or affected another thread"); }
}
#endif

NetSenderServiceQueueTest::NetSenderServiceQueueTest() :
m_mode(0),
m_service(nullptr),
m_admitted(0),
m_closedCount(0),
m_allow(false),
m_healthy(0),
m_bad(false)
{

}

void NetSenderServiceQueueTest::onServiceReady(uint64_t endpoint)
{
    (void)endpoint; m_bad = true;
}

void NetSenderServiceQueueTest::onServiceClosed(int32_t reason)
{
    ++m_closedCount;
    if (m_mode != 3 || reason != NI_CANCELLED)
    {
        m_bad = true;
    }
}

bool NetSenderServiceQueueTest::onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin)
{
    if (m_mode != 0)
    {
        const uint32_t size = m_mode == 2 ? 1048576U : 1U;
        if (frame.m_kind != NI_EVENT || frame.m_payloadSize != size || frame.m_payload[0] != 0x59)
        {
            m_bad = true;
            return true;
        }
        if (m_mode == 1 || m_mode == 2)
        {
            const uint32_t count = m_mode == 1 ? 256U : 8U;
            for (uint32_t index = 0; index < count; ++index)
            {
                const int32_t result = ((*m_service).*netServiceTestMember(NetServiceTestManagedPush()))(0, 1, frame, origin);
                if (result == NI_OK)
                {
                    ++m_admitted;
                }
                else if (result != NI_LIMIT_EXCEEDED)
                {
                    m_bad = true;
                }
            }
        }
        else if (m_mode == 3)
        {
            ((*m_service).*netServiceTestMember(NetServiceTestManagedServiceClosed()))(NI_CANCELLED);
            m_bad = m_bad || ((*m_service).*netServiceTestMember(NetServiceTestManagedQueue())).size() != 1 || ((*m_service).*netServiceTestMember(NetServiceTestManagedQueue())).bytes() != size;
        }
        else if (m_mode == 4)
        {
            throw std::runtime_error("controlled service callback exception");
        }
        m_bad = m_bad || frame.m_payload[0] != 0x59 || frame.m_payload[size - 1] != 0x59;
        return false;
    }
    NetInterfaceRpcView rpc = {};
    if (NetInterfaceRpc::parse(frame, rpc) != NI_OK || rpc.m_size != 1 ||
        frame.m_productId != 101 || (origin.m_endpoint != 41 && origin.m_endpoint != 42))
    {
        m_bad = true; return true;
    }
    if (origin.m_endpoint == 42) { ++m_healthy; return true; }
    if (!m_allow) { return false; }
    m_seen.push_back(rpc.m_data[0]);
    return true;
}

/** 验证真实服务队列存储、扩容中借用和显式小池回收，不连接网络
*/
static void ServiceQueuePoolCheck()
{
    // passed 为独立预期，message 为借用说明；无返回值，失败抛出 runtime_error。
    const auto require = [](bool passed, const char* message)
    {
        if (!passed) { throw std::runtime_error(message); }
    };
    NetSenderServiceQueue queue;
    NetInterfaceOrigin origin = {};
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_EVENT;
    frame.m_productId = 101;
    frame.m_messageType = 707;
    const uint8_t saved[] = {'1', '2', '3', '4', '5', '6'};
    frame.m_payload = saved;
    frame.m_payloadSize = sizeof(saved);
    require(queue.push(0, 1, frame, origin, 1) == NI_OK, "prepare service queue borrowed frame");
    const uint32_t held = queue.first(0);
    NetSenderServiceManagedFrame* borrowed = queue.borrow(held);
    require(borrowed != nullptr && queue.size() == 1 && queue.size(0) == 0, "borrow remains accounted");
    for (uint32_t round = 0; round < 2; ++round)
    {
        uint64_t total = sizeof(saved);
        for (uint32_t index = 0; index < 4096; ++index)
        {
            const uint32_t length = index < 400 ? 16384 : index < 432 ? 131072 : 6;
            std::vector<uint8_t> body(length, static_cast<uint8_t>(index % 251));
            frame.m_payload = body.data();
            frame.m_payloadSize = length;
            frame.m_requestId = index + 1;
            require(queue.push(index % 3, 1, frame, origin, 1) == NI_OK, "default service pools accept beyond old fixed gates");
            total += length;
        }
        require(queue.size() == 4097 && queue.bytes() == total && total > 8 * 1048576 &&
            queue.get(held) == borrowed && std::memcmp(borrowed->m_bytes.data(), saved, sizeof(saved)) == 0,
            "growing directory preserves borrowed object and exact accounting");
        for (uint32_t lane = 0; lane < 3; ++lane)
        {
            for (uint32_t index = lane; index < 4096; index += 3)
            {
                const uint32_t entry = queue.first(lane);
                const NetSenderServiceManagedFrame* value = queue.get(entry);
                const uint32_t length = index < 400 ? 16384 : index < 432 ? 131072 : 6;
                require(value != nullptr && value->m_frame.m_requestId == index + 1 && value->m_frame.m_payloadSize == length &&
                    value->m_bytes.data()[0] == index % 251 && value->m_bytes.data()[length - 1] == index % 251,
                    "each service lane remains FIFO with owned bytes");
                queue.release(entry);
            }
        }
        queue.clear();
        require(queue.size() == 1 && queue.bytes() == sizeof(saved) && queue.get(held) == borrowed,
            "queue clear does not release active callback borrow");
    }
    require(queue.restore(held) && queue.first(0) == held, "borrow can return without allocation");
    queue.release(held);
    require(queue.size() == 0 && queue.bytes() == 0 && queue.get(held) == nullptr && queue.first(0) == UINT32_MAX,
        "final loan releases its storage");
    NetBufferPoolConfig bodies;
    LockFreeHashMapPoolConfig records = NetSenderServiceQueue::defaultRecords();
    records.initialCapacity = records.maximumCapacity = 2;
    require(queue.configurePools(bodies, records) == NI_INVALID_STATE, "used queue cannot replace pool");
    NetSenderServiceQueue bounded;
    require(bounded.configurePools(bodies, records) == NI_OK, "configure explicit two-slot fixture");
    records.initialCapacity = 3;
    require(bounded.configurePools(bodies, records) == NI_INVALID_ARGUMENT, "invalid service queue pool rolls back");
    frame.m_payload = saved;
    frame.m_payloadSize = sizeof(saved);
    for (uint32_t round = 0; round < 4; ++round)
    {
        require(bounded.size() == 0 && bounded.bytes() == 0, "released records restore all capacity");
        require(bounded.push(0, 1, frame, origin, 1) == NI_OK && bounded.push(1, 1, frame, origin, 1) == NI_OK,
            "two six-byte records use two distinct finite pool slots");
        require(bounded.push(2, 1, frame, origin, 1) == NI_LIMIT_EXCEEDED && bounded.size() == 2 && bounded.bytes() == 12 &&
            bounded.first(2) == UINT32_MAX && !std::memcmp(bounded.get(bounded.first(1))->m_bytes.data(), saved, sizeof(saved)),
            "full pool leaves the previous bytes and queue order intact");
        bounded.clear();
    }
    NetInterfaceFrame empty = {};
    require(bounded.push(3, 1, empty, origin, 1) == NI_INVALID_ARGUMENT, "invalid lane refuses even an empty frame");
    empty.m_payloadSize = 1;
    require(bounded.push(1, 1, empty, origin, 1) == NI_INVALID_ARGUMENT && bounded.size() == 0,
        "nonempty body requires readable input and admits no partial record");
    empty.m_payloadSize = 0;
    require(bounded.push(1, 1, empty, origin, 1) == NI_OK && bounded.bytes() == 0, "valid empty body consumes only a record");
    bounded.clear();
    NetSenderLocalInbox inbox;
    NetSenderService service(inbox);
    records.initialCapacity = 2;
    require(service.configureQueuePools(bodies, records) == NI_OK, "public managed service pool configuration");
    records.initialCapacity = 3;
    require(service.configureQueuePools(bodies, records) == NI_INVALID_ARGUMENT, "public invalid pool preserves prior config");
    std::printf("SERVICE_QUEUE_POOL rounds=2 frames_per_round=4096 borrowed=1 PASS\n");
}

void NetSenderServiceQueueTest::run()
{
    ServiceQueuePoolCheck();
    NetSenderServiceQueueTest one;
    if (!NetSenderServiceWhiteBoxCases::queueBudget(one, one.m_allow, one.m_healthy, one.m_seen) || one.m_bad)
    {
        throw std::runtime_error("one-frame budget starved a source or bypassed its FIFO");
    }
    std::printf("SERVICE_QUEUE_BUDGET budget=1 healthy_on_poll=2 resumed_fifo=%u,%u PASS\n",
        static_cast<unsigned>(one.m_seen[0]), static_cast<unsigned>(one.m_seen[1]));
    NetSenderLocalInbox inbox;
    NetSenderServiceManaged service(inbox);
    NetSenderServiceQueueTest observer;
    ((service).*netServiceTestMember(NetServiceTestManagedListener())) = &observer;
    uint8_t payload[17] = {};
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_REQUEST; frame.m_productId = 101; frame.m_messageType = 700;
    frame.m_payload = payload; frame.m_payloadSize = sizeof(payload);
    NetInterfaceOrigin origin = {};
    origin.m_endpoint = 41; origin.m_platform = 1; origin.m_device[0] = 7;
    for (uint32_t index = 0; index < 101; ++index)
    {
        const uint8_t byte = static_cast<uint8_t>(index);
        uint32_t required = 0;
        if (NetInterfaceRpc::encode(NI_REQUEST, 5000, 0, &byte, 1, payload, sizeof(payload), required) != NI_OK)
        {
            throw std::runtime_error("service FIFO fixture encoding failed");
        }
        frame.m_requestId = index + 1;
        if (index == 100) { origin.m_endpoint = 42; }
        if (((service).*netServiceTestMember(NetServiceTestManagedPush()))(0, 1, frame, origin) != NI_OK)
        {
            throw std::runtime_error("service FIFO fixture admission failed");
        }
    }
    ((service).*netServiceTestMember(NetServiceTestManagedPump()))(0);
    const uint32_t healthyDuringPressure = observer.m_healthy;
    observer.m_allow = true;
    for (uint32_t round = 0; round < 8 && ((service).*netServiceTestMember(NetServiceTestManagedQueue())).size(0) != 0; ++round)
    {
        ((service).*netServiceTestMember(NetServiceTestManagedPump()))(0);
    }
    bool ordered = observer.m_seen.size() == 100;
    for (uint32_t index = 0; ordered && index < observer.m_seen.size(); ++index) { ordered = observer.m_seen[index] == index; }
    std::printf("SERVICE_QUEUE_FIFO healthy_while_blocked=%u first_after_resume=%u count=%u ordered=%u\n",
        healthyDuringPressure, observer.m_seen.empty() ? 999U : observer.m_seen[0],
        static_cast<uint32_t>(observer.m_seen.size()), ordered ? 1U : 0U);
    if (healthyDuringPressure != 1 || !ordered || observer.m_bad || ((service).*netServiceTestMember(NetServiceTestManagedQueue())).size(0) != 0 || ((service).*netServiceTestMember(NetServiceTestManagedQueue())).bytes() != 0)
    {
        throw std::runtime_error("service backpressure reordered a source or starved a healthy source");
    }
}

void NetSenderServiceQueueTest::reentrant()
{
    for (uint32_t mode = 1; mode <= 4; ++mode)
    {
        NetSenderLocalInbox inbox;
        NetSenderServiceManaged service(inbox);
        // 显式配置实际池，验证回调借用仍占槽，不把旧256/8计数门槛带回生产代码。
        NetBufferPoolConfig bodies;
        bodies.m_classes[4].maximumCapacity = 8;
        LockFreeHashMapPoolConfig records = NetSenderServiceQueue::defaultRecords();
        records.initialCapacity = records.maximumCapacity = 256;
        if (service.configureQueuePools(bodies, records) != NI_OK)
        {
            throw std::runtime_error("service reentrant physical pool fixture");
        }
        NetSenderServiceQueueTest observer;
        observer.m_mode = mode;
        observer.m_service = &service;
        ((service).*netServiceTestMember(NetServiceTestManagedListener())) = &observer;
        std::vector<uint8_t> payload(mode == 2 ? 1048576U : 1U, 0x59);
        NetInterfaceFrame frame = {};
        frame.m_kind = NI_EVENT;
        frame.m_productId = 101;
        frame.m_messageType = 700;
        frame.m_payload = payload.data();
        frame.m_payloadSize = static_cast<uint32_t>(payload.size());
        NetInterfaceOrigin origin = {};
        origin.m_endpoint = 41;
        const uint32_t count = mode >= 3 ? 2U : 1U;
        for (uint32_t index = 0; index < count; ++index)
        {
            if (((service).*netServiceTestMember(NetServiceTestManagedPush()))(0, 1, frame, origin) != NI_OK)
            {
                throw std::runtime_error("service reentrant fixture admission failed");
            }
        }
        bool caught = false;
        try
        {
            ((service).*netServiceTestMember(NetServiceTestManagedPump()))(0);
        }
        catch (...)
        {
            caught = true;
        }
        const uint32_t expected = mode == 1 ? 256U : mode == 2 ? 8U : mode == 3 ? 0U : 1U;
        if (observer.m_bad || caught != (mode == 4) || ((service).*netServiceTestMember(NetServiceTestManagedQueue())).size() != expected ||
            ((service).*netServiceTestMember(NetServiceTestManagedQueue())).size(0) != expected || ((service).*netServiceTestMember(NetServiceTestManagedQueue())).bytes() != static_cast<uint64_t>(expected) * payload.size() ||
            (mode <= 2 && observer.m_admitted != expected - 1) || observer.m_closedCount != (mode == 3 ? 1U : 0U))
        {
            throw std::runtime_error("service reentrant capacity, borrowed lifetime or exception cleanup failed");
        }
        netTestCheckpoint();
    }
}

void NetSenderServiceQueueTest::registration()
{
    if (NetIsolatedTest::run("--isolated-allocation=service-registration", 25000) != 0)
    {
        throw std::runtime_error("isolated service registration audit failed");
    }
    netTestCheckpoint();
}

int32_t NetSenderServiceQueueTest::registrationAudit()
{
#if defined(_WIN32) && defined(_DEBUG)
    ServiceRegistrationHookCheck();
#else
    std::puts("SERVICE_REGISTRATION_FAULTS NOT_EXECUTED requires_Windows_Debug_CRT");
#endif
    uint32_t rejected = 0;
    bool completed = false;
    for (uint32_t step = 0; step < 64 && !completed; ++step)
    {
        NetSenderLocalInbox inbox;
        NetSenderServiceManaged service(inbox);
        NetSenderServiceQueueTest observer;
        ((service).*netServiceTestMember(NetServiceTestManagedListener())) = &observer;
        ((service).*netServiceTestMember(NetServiceTestManagedProduct())) = 101;
        if (((service).*netServiceTestMember(NetServiceTestManagedRouter())).addHandler(101, 128, ((service).*netServiceTestMember(NetServiceTestManagedHandler()))) != NI_OK)
        {
            throw std::runtime_error("service registration handler fixture failed");
        }
        NetInterfaceOrigin origin = {};
        origin.m_endpoint = 71;
        origin.m_platform = 1;
        origin.m_device[0] = 9;
        uint32_t fields[4] = {1, 7, 128, 65536};
        uint64_t endpoint = 99;
        int32_t result = NI_INVALID_STATE;
        uint32_t injected = 0;
#if defined(_WIN32) && defined(_DEBUG)
        uint32_t attempts = 0;
        {
            NetServiceRegistrationHeapScope heap(static_cast<int32_t>(step));
            result = ((service).*netServiceTestMember(NetServiceTestManagedAdd()))(11, NI_LINK_CLIENT, origin, fields, endpoint);
            attempts = heap.attempts();
            injected = heap.rejected();
        }
        if (attempts == 0 || (result != NI_OK && injected == 0))
        {
            throw std::runtime_error("service registration fault sweep did not observe real allocation failure");
        }
#else
        result = ((service).*netServiceTestMember(NetServiceTestManagedAdd()))(11, NI_LINK_CLIENT, origin, fields, endpoint);
#endif
        if (result == NI_OK)
        {
            completed = injected == 0;
        }
        else
        {
            ++rejected;
            if (result != NI_NO_MEMORY || endpoint != 0 || !((service).*netServiceTestMember(NetServiceTestManagedPeers())).empty() || !((service).*netServiceTestMember(NetServiceTestManagedRoots())).empty())
            {
                throw std::runtime_error("service registration failed without atomic rollback");
            }
            ((service).*netServiceTestMember(NetServiceTestManagedRouter())).poll();
            if (((service).*netServiceTestMember(NetServiceTestManagedAdd()))(11, NI_LINK_CLIENT, origin, fields, endpoint) != NI_OK)
            {
                throw std::runtime_error("service registration leaked route or blocked retry after rollback");
            }
        }
        const uint64_t registered = endpoint;
        if (endpoint == 0 || ((service).*netServiceTestMember(NetServiceTestManagedPeers())).size() != 1 || ((service).*netServiceTestMember(NetServiceTestManagedRoots())).size() != 1 ||
            ((service).*netServiceTestMember(NetServiceTestManagedAttach()))(11, NI_LINK_CLIENT, origin, endpoint) != NI_OK || endpoint != registered)
        {
            throw std::runtime_error("service registration did not publish consistent route and indexes");
        }
        for (uint32_t mode = 0; mode < 4; ++mode)
        {
            NetInterfaceOrigin changed = origin;
            if (mode == 2)
            {
                changed.m_platform = 2;
            }
            if (mode == 3)
            {
                ++changed.m_device[0];
            }
            if (((service).*netServiceTestMember(NetServiceTestManagedAttach()))(mode == 0 ? 12 : 11, mode == 1 ? NI_LINK_SERVICE : NI_LINK_CLIENT,
                changed, endpoint) != NI_PROTOCOL_ERROR || endpoint != 0)
            {
                throw std::runtime_error("service reused an origin from a different authenticated channel or identity");
            }
        }
        for (uint32_t index = 0; index < 16; ++index)
        {
            origin.m_endpoint = 100 + index;
            if (((service).*netServiceTestMember(NetServiceTestManagedAdd()))(index % 2 == 0 ? 11 : 12, NI_LINK_CLIENT, origin, fields, endpoint) != NI_OK)
            {
                throw std::runtime_error("service close fixture failed");
            }
        }
#if defined(_WIN32) && defined(_DEBUG)
        uint32_t cleanupAllocations = 0;
        {
            NetServiceRegistrationHeapScope heap(0);
            ((service).*netServiceTestMember(NetServiceTestManagedClientClosed()))(11, NI_TRUNCATED);
            cleanupAllocations = heap.attempts();
        }
        if (cleanupAllocations != 0)
        {
            throw std::runtime_error("service channel cleanup attempted allocation");
        }
#else
        ((service).*netServiceTestMember(NetServiceTestManagedClientClosed()))(11, NI_TRUNCATED);
#endif
        if (((service).*netServiceTestMember(NetServiceTestManagedPeers())).size() != 8 || ((service).*netServiceTestMember(NetServiceTestManagedRoots())).size() != 8)
        {
            throw std::runtime_error("service channel cleanup affected an unrelated channel or retained closed roots");
        }
        ((service).*netServiceTestMember(NetServiceTestManagedClientClosed()))(12, NI_TRUNCATED);
        ((service).*netServiceTestMember(NetServiceTestManagedRouter())).poll();
        if (!((service).*netServiceTestMember(NetServiceTestManagedPeers())).empty() || !((service).*netServiceTestMember(NetServiceTestManagedRoots())).empty() || ((service).*netServiceTestMember(NetServiceTestManagedRouter())).pendingCount() != 0)
        {
            throw std::runtime_error("service close failed to release registration");
        }
        netTestCheckpoint();
    }
    if (!completed)
    {
        throw std::runtime_error("service registration never reached successful allocation");
    }
#if defined(_WIN32) && defined(_DEBUG)
    if (rejected < 4)
    {
        throw std::runtime_error("service registration fault sweep did not exercise all ownership layers");
    }
#endif
    std::printf("Service registration rejected=%u identity_routes=PASS\n", rejected);
#if defined(_WIN32) && defined(_DEBUG)
    std::puts("SERVICE_REGISTRATION_FAULTS injected=1 owner_thread_only=1 cleanup_allocations=0 PASS");
#endif
    return 0;
}