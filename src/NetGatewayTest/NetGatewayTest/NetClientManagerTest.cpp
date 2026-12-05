#include "NetClientManagerTest.h"
#include "NetClientManagerAuthorizationTest.h"
#include "NetManagerTestSystem.h"
#include "NetIsolatedTest.h"
#include "NetTestProcess.h"
#include "NetGatewayProcessSystem.h"
#include "NetClientOpaqueGatewayTestAccess.h"
#include <stdexcept>
#include "../../NetClientManager/NetClientManager/NetClientManager.h"
#include "../../NetClientManager/NetClientManager/NetClientGatewayTask.h"
#include "../../NetClientManager/NetClientManager/NetClientGatewayLifetime.h"
#include "NetWork/NetWorkAPI.h"
#include "LibuvTcp/LibuvTcpAPI.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <csignal>
#include <cstdio>
#include <cstring>

template struct NetOpaqueTestMember<NetManagerTestTask, &NetClientManager::m_task>;

// 仅测试翻译单元隔离租约和守护，管理类方法及其控制流程取自生产源码。
#define CSystem NetManagerTestSystem
#define main NetClientManagerProductionEntryForTest
#include "../../NetClientManager/NetClientManager/NetClientGatewayConfiguration.cpp"
#include "../../NetClientManager/NetClientManager/NetClientGatewayChild.cpp"
#include "../../NetClientManager/NetClientManager/NetClientManager.cpp"
#undef main
#undef CSystem

NetManagerTestSignalScope::NetManagerTestSignalScope(NetClientManager& manager) :
m_manager(manager),
m_previous(std::signal(SIGINT, SIG_IGN))
{

}

NetManagerTestSignalScope::~NetManagerTestSignalScope()
{
    m_manager.uninit();
    if (m_previous != SIG_ERR)
    {
        std::signal(SIGINT, m_previous);
    }
}

bool NetManagerTestSignalScope::valid() const
{
    return m_previous != SIG_ERR;
}

#if defined(_WIN32) && defined(_DEBUG)
#include <crtdbg.h>

// 只拒绝当前测试主线程的一次分配，工作线程不参与故障注入。
static DWORD g_managerAllocationThread = 0;
// 剩余主线程分配次数，负数关闭注入。
static int g_managerAllocationBudget = -1;
// 当前注入点是否实际拒绝过分配。
static bool g_managerAllocationRejected = false;
// 当前主线程本次初始化实际经过的分配点数，先校准再逐点注入。
static uint32_t g_managerAllocationObserved = 0;
// 测试开始前已有的CRT分配钩子，未拒绝时继续调用。
static _CRT_ALLOC_HOOK g_managerPreviousAllocationHook = nullptr;

/** 仅在选定主线程分配点注入一次失败，释放动作及其他线程保持原行为
@param [in] operation CRT分配操作
@param [in] pointer 原块
@param [in] size 请求字节
@param [in] block CRT块类型
@param [in] request 分配编号
@param [in] filename CRT源文件
@param [in] line CRT源行
@return 是否允许本次CRT操作
*/
static int __cdecl ManagerAllocationHook(int operation, void* pointer, size_t size, int block, long request,
    const unsigned char* filename, int line)
{
    if (operation == _HOOK_ALLOC && GetCurrentThreadId() == g_managerAllocationThread)
    {
        ++g_managerAllocationObserved;
        if (g_managerAllocationBudget >= 0 && g_managerAllocationBudget-- == 0)
        {
            g_managerAllocationRejected = true;
            return FALSE;
        }
    }
    return g_managerPreviousAllocationHook == nullptr ? TRUE :
        g_managerPreviousAllocationHook(operation, pointer, size, block, request, filename, line);
}
#endif

int NetClientManagerTest::check(const std::string& root)
{
    return NetClientManagerAuthorizationTest::run(root);
}

int NetClientManagerTest::child(const std::vector<std::string>& input)
{
    if (input.size() < 4 || input[0] != "--manager-unit-child" ||
        (input[1] != "warm" && input[1] != "cycles" && input[1] != "faults"))
    {
        return 2;
    }
    const std::string group = input[1];
    const std::vector<std::string> arguments(input.begin() + 3, input.end());
    uint32_t guardPid = 0;
    uint64_t guardBirth = 0, launch = 0;
    std::vector<std::string> configuration;
    if (!NetClientGatewayChild::parse(arguments, guardPid, guardBirth, launch, configuration) ||
        !NetClientManagerAuthorizationTest::awaitGrant(input[2], guardPid) ||
        !ProcessWork::instance().setReceiveName("GWT." + NetGatewayProcessSystem::scope() + ".ManagerUnit"))
    {
        return 1;
    }
#if defined(_WIN32) && defined(_DEBUG)
    // 在工作线程启动前保存真实进入时钩子，早期异常也不能以空指针覆盖原钩子。
    g_managerPreviousAllocationHook = _CrtSetAllocHook(nullptr);
    _CrtSetAllocHook(g_managerPreviousAllocationHook);
#endif
    NetClientManager& manager = NetClientManager::instance();
    try
    {
        uint32_t checks = 0;
        // condition 为独立预期，message 为借用的用例名；返回 condition，失败时打印并累计检查数。
        const auto check = [&checks](bool condition, const char* message) -> bool
        {
            ++checks;
            if (!condition)
            {
                std::fprintf(stderr, "MANAGER_UNIT_FAILED %s\n", message);
            }
            return condition;
        };
        if (!check(&manager == &NetClientManager::instance(), "singleton") ||
            !check(manager.run() == 1, "run-before-init") ||
            !check(manager.uninit() && manager.uninit(), "empty-uninit"))
        {
            return 1;
        }
        std::vector<std::string> help(1, "--help");
        if (!check(manager.init(help) == 0, "help-init") ||
            !check(manager.init(help) == 1, "duplicate-init") ||
            !check(manager.run() == 0, "help-run") ||
            !check(manager.run() == 1, "duplicate-run") ||
            !check(manager.uninit() && manager.uninit(), "help-uninit"))
        {
            return 1;
        }
        std::vector<std::string> invalid(arguments);
        invalid[2] = "--port=70000";
        if (!check(manager.init(invalid) == 2, "invalid-config") ||
            !check(manager.run() == 1, "failed-init-not-runnable") ||
            !check(manager.uninit(), "failed-init-uninit"))
        {
            return 1;
        }
        if (group == "warm")
        {
            if (!check(manager.init(arguments) == 0, "warm-init") ||
                !check(manager.run() == 0, "warm-run") || !check(manager.uninit(), "warm-uninit") ||
                !check(NetClientManagerAuthorizationTest::ownsGrant(true), "warm-real-generation") ||
                !check(manager.init(arguments) == 2 && manager.uninit(), "completed-grant-reinit-rejected"))
            {
                return 1;
            }
            std::printf("MANAGER_UNIT_PASS group=warm checks=%u rejected=0\n", checks);
            return 0;
        }
        // 本子代实际启动任务至本地完成，但在run发布STARTED前停止，保留同一许可供失败重试。
        if (!check(manager.init(arguments) == 0, "unpublished-warm-init"))
        {
            return 1;
        }
        std::shared_ptr<NetClientGatewayTask> task = manager.*netOpaqueTestMember(NetManagerTestTask());
        const uint64_t warmStart = NetInterface::monotonicMilliseconds();
        while (task && !task->started() && !task->done() &&
            NetInterface::monotonicMilliseconds() - warmStart < 10000)
        {
            CSystem::Sleep(1);
        }
        if (!check(task && task->started() && !task->done() && task->error() == NI_OK, "actual-task-warmed"))
        {
            manager.uninit();
            return 1;
        }
        manager.stop();
        if (!check(manager.run() == 0 && manager.uninit(), "unpublished-warm-stop") ||
            !check(NetClientManagerAuthorizationTest::ownsGrant(false), "unpublished-grant-preserved"))
        {
            return 1;
        }
        task.reset();
        const int32_t threads = CTaskThreadManager::instance().count();
        for (uint32_t cycle = group == "cycles" ? 0 : 3; cycle < (group == "cycles" ? 3U : 4U); ++cycle)
        {
            NetManagerTestSignalScope signal(manager);
            if (!check(signal.valid(), "test-signal-install") ||
                !check(manager.init(arguments) == 0, "cycle-init") ||
                !check(manager.init(arguments) == 1, "live-duplicate-init"))
            {
                return 1;
            }
            if (cycle == 0)
            {
                manager.stop();
                manager.stop();
            }
            else if (cycle == 1)
            {
                std::raise(SIGINT);
            }
            if (cycle != 3 && !check(manager.run() == 0, "cycle-run"))
            {
                return 1;
            }
            if (!check(manager.uninit() && manager.uninit(), "cycle-uninit") ||
                !check(CTaskThreadManager::instance().count() == threads, "thread-reclaimed") ||
                !check(std::signal(SIGINT, SIG_IGN) == SIG_IGN, "signal-restored"))
            {
                return 1;
            }
        }
        if (group == "cycles")
        {
            if (!check(NetClientManagerAuthorizationTest::ownsGrant(true), "cycles-completed-generation"))
            {
                return 1;
            }
            std::printf("MANAGER_UNIT_PASS group=cycles checks=%u rejected=0\n", checks);
            return 0;
        }
        std::vector<std::string> failed(arguments);
        failed[1] = "--address=invalid-ip";
        if (!check(manager.init(failed) == 2, "invalid-address-rejected") ||
            !check(manager.run() == 1 && manager.uninit(), "invalid-address-no-task"))
        {
            return 1;
        }
        unsigned hookCalls = 0;
        NetClientResourceConfig failure;
        /** 记录真实初始化回调次数并注入异步初始化失败。
            @param [in] 未命名收件箱 借用实例，本用例不修改
            @param [in] 未命名本机运输 借用实例，本用例不修改
            @return 固定 NI_TIMEOUT，使宿主验证失败收尾和线程回收
        */
        failure.m_relay.m_local.m_configure = [&hookCalls](NetSenderLocalInbox&, NetSenderLocal&) -> int32_t
        {
            ++hookCalls;
            return NI_TIMEOUT;
        };
        if (!check(manager.configure(failure) == NI_OK && manager.init(arguments) == 0, "async-failure-prepare") ||
            !check(manager.run() == 1, "async-failure-reported") ||
            !check(manager.uninit() && hookCalls == 1, "async-failure-uninit") ||
            !check(CTaskThreadManager::instance().count() == threads, "failed-thread-reclaimed") ||
            !check(manager.configure(NetClientResourceConfig()) == NI_OK, "restore-configuration"))
        {
            return 1;
        }
        uint32_t rejected = 0;
#if defined(_WIN32) && defined(_DEBUG)
        g_managerAllocationThread = GetCurrentThreadId();
        g_managerAllocationObserved = 0;
        g_managerAllocationBudget = -1;
        g_managerPreviousAllocationHook = _CrtSetAllocHook(ManagerAllocationHook);
        const int calibrated = manager.init(arguments);
        _CrtSetAllocHook(g_managerPreviousAllocationHook);
        const uint32_t managerPoints = g_managerAllocationObserved;
        manager.stop();
        if (!check(calibrated == 0 && manager.run() == 0 && manager.uninit(), "allocation-calibration-cleanup") ||
            !check(managerPoints > 0 && managerPoints < 10000, "allocation-calibration-bounded"))
        {
            return 1;
        }
        const uint32_t managerAttempts = (std::max)(160U, managerPoints + 1);
        for (uint32_t budget = 0; budget < managerAttempts; ++budget)
        {
            g_managerAllocationBudget = budget;
            g_managerAllocationRejected = false;
            g_managerPreviousAllocationHook = _CrtSetAllocHook(ManagerAllocationHook);
            const int initialized = manager.init(arguments);
            _CrtSetAllocHook(g_managerPreviousAllocationHook);
            g_managerAllocationBudget = -1;
            if (g_managerAllocationRejected)
            {
                ++rejected;
            }
            // 返回成功的注入点可能属于可选准备；同样必须可停止且收回任务。
            if (initialized == 0)
            {
                const std::shared_ptr<NetClientGatewayTask> allocatedTask =
                    manager.*netOpaqueTestMember(NetManagerTestTask());
                manager.stop();
                const int runResult = manager.run();
                const int32_t taskError = allocatedTask ? allocatedTask->error() : NI_INVALID_STATE;
                const bool expectedFailure = g_managerAllocationRejected &&
                    (taskError == NI_NO_MEMORY || taskError == NI_INVALID_STATE);
                if (!check(allocatedTask && (allocatedTask->done() || !allocatedTask->started()) &&
                    ((runResult == 0 && taskError == NI_OK) || (runResult == 1 && expectedFailure)),
                    "allocation-stopped-run"))
                {
                    std::fprintf(stderr, "MANAGER_ALLOCATION budget=%u run=%d error=%d rejected=%d\n",
                        budget, runResult, taskError, g_managerAllocationRejected ? 1 : 0);
                    return 1;
                }
            }
            else if (!check(manager.run() == 1, "allocation-failed-not-runnable"))
            {
                return 1;
            }
            if (!check(manager.uninit() && manager.uninit(), "allocation-uninit") ||
                !check(NetClientManagerAuthorizationTest::ownsGrant(false), "allocation-preserved-real-grant") ||
                !check(CTaskThreadManager::instance().count() == threads, "allocation-thread-reclaimed"))
            {
                return 1;
            }
        }
        if (!check(rejected > 0, "allocation-rejection-exercised"))
        {
            return 1;
        }
        std::printf("MANAGER_INIT_ROLLBACK attempts=%u points=%u rejected=%u PASS\n",
            managerAttempts, managerPoints, rejected);
        // 直接在网关初始化阶段注入，不能仅检查外层管理任务的准备阶段。
        std::vector<NetClientGatewayAddress> seeds(1);
        seeds[0].m_address = "127.0.0.1";
        seeds[0].m_port = 9;
        const std::string emptyCache;
        NetClientOpaqueGateway calibratedGateway;
        g_managerAllocationObserved = 0;
        g_managerAllocationBudget = -1;
        g_managerPreviousAllocationHook = _CrtSetAllocHook(ManagerAllocationHook);
        const int32_t calibratedOpaque = calibratedGateway.init(seeds, emptyCache);
        _CrtSetAllocHook(g_managerPreviousAllocationHook);
        const uint32_t opaquePoints = g_managerAllocationObserved;
        calibratedGateway.shutdown();
        if (!check(calibratedOpaque == NI_OK && opaquePoints > 0 && opaquePoints < 10000,
            "opaque-allocation-calibration") ||
            !check(ProcessWork::instance().receiveBufferCount() == 0 &&
                CTaskThreadManager::instance().count() == threads, "opaque-calibration-cleanup"))
        {
            return 1;
        }
        uint32_t opaqueFailures = 0;
        const uint32_t opaqueAttempts = (std::max)(120U, opaquePoints + 1);
        for (uint32_t budget = 0; budget < opaqueAttempts; ++budget)
        {
            NetClientOpaqueGateway gateway;
            std::printf("OPAQUE_INIT_FAULT budget=%u\n", budget);
            g_managerAllocationBudget = budget;
            g_managerAllocationRejected = false;
            g_managerPreviousAllocationHook = _CrtSetAllocHook(ManagerAllocationHook);
            const int32_t initialized = gateway.init(seeds, emptyCache);
            _CrtSetAllocHook(g_managerPreviousAllocationHook);
            g_managerAllocationBudget = -1;
            if (initialized != NI_OK)
            {
                ++opaqueFailures;
                NetGatewayDiscovery& discovery = gateway.*netOpaqueTestMember(NetOpaqueTestDiscovery());
                if (!check(discovery.stopped(), "opaque-init-failure-stops-discovery"))
                {
                    gateway.shutdown();
                    return 1;
                }
            }
            gateway.shutdown();
            if (!check(ProcessWork::instance().receiveBufferCount() == 0 &&
                CTaskThreadManager::instance().count() == threads, "opaque-init-resources-reclaimed"))
            {
                return 1;
            }
        }
        if (!check(opaqueFailures != 0, "opaque-init-failure-exercised"))
        {
            return 1;
        }
        std::printf("OPAQUE_INIT_ROLLBACK attempts=%u points=%u failed_initializations=%u PASS\n",
            opaqueAttempts, opaquePoints, opaqueFailures);
#endif
        if (!check(manager.init(arguments) == 0 && manager.run() == 0 && manager.uninit(), "final-recovery"))
        {
            return 1;
        }
        if (!check(NetClientManagerAuthorizationTest::ownsGrant(true), "final-real-generation"))
        {
            return 1;
        }
        std::printf("MANAGER_UNIT_PASS group=faults checks=%u rejected=%u\n", checks, rejected);
        return 0;
    }
    catch (const std::exception& error)
    {
#if defined(_WIN32) && defined(_DEBUG)
        _CrtSetAllocHook(g_managerPreviousAllocationHook);
        g_managerAllocationBudget = -1;
#endif
        manager.uninit();
        std::fprintf(stderr, "MANAGER_UNIT_FAILED unexpected-exception %s\n", error.what());
        return 1;
    }
    catch (...)
    {
#if defined(_WIN32) && defined(_DEBUG)
        _CrtSetAllocHook(g_managerPreviousAllocationHook);
        g_managerAllocationBudget = -1;
#endif
        manager.uninit();
        std::fputs("MANAGER_UNIT_FAILED unknown-exception\n", stderr);
        return 1;
    }
}


void NetClientManagerTest::run()
{
    if (NetIsolatedTest::run("--isolated-manager=client", 150000) != 0)
    {
        throw std::runtime_error("NetClientManagerTest failed");
    }
}

int NetClientManagerTest::host(int argc, char** argv)
{
    return NetClientManagerProductionEntryForTest(argc, argv);
}