#include "NetClientManager.h"
#include "NetClientGatewayTask.h"
#include "NetClientGatewayLifetime.h"
#include "NetClientGatewayChild.h"
// 原生文件后端由NetWork正式宿主入口配置
#include "NetWork/NetWorkAPI.h"
#include "LibuvTcp/LibuvTcpAPI.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#ifdef _WIN32
#include "CDump/CDumpAPI.h"
#endif
#include <csignal>
#include <algorithm>
#include <cstdio>
#include <cstring>
#ifndef _WIN32
#include <cerrno>
#include <sys/stat.h>
#include <unistd.h>
#endif

// 信号可能由工作线程接收，处理器只写始终无锁的停止位。
#if ATOMIC_BOOL_LOCK_FREE != 2
#error NetClientManager requires an always lock-free atomic bool for signal handling
#endif
static std::atomic<bool> g_clientGatewaySignal(false);

#ifdef _WIN32

/** 系统回调只置停止位
@param [in] event 控制台事件
@return 是否接纳
*/
static BOOL WINAPI ClientGatewayConsole(DWORD event)
{
    if (event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT || event == CTRL_CLOSE_EVENT || event == CTRL_SHUTDOWN_EVENT ||
        event == CTRL_LOGOFF_EVENT)
    {
        g_clientGatewaySignal.store(true, std::memory_order_relaxed);
        return TRUE;
    }
    return FALSE;
}

#endif

/** 标准信号只置位
@param [in] signal 标准信号
*/
static void ClientGatewaySignal(int signal)
{
    (void)signal;
    g_clientGatewaySignal.store(true, std::memory_order_relaxed);
}

int32_t NetClientManager::configure(const NetClientResourceConfig& config)
{
    if (m_initialized || m_running || m_task || m_thread != 0 || m_child ||
        m_interruptInstalled || m_terminateInstalled || m_platformSignalInstalled)
    {
        return NI_INVALID_STATE;
    }
    try
    {
        if (!config.valid())
        {
            return NI_INVALID_ARGUMENT;
        }
        std::shared_ptr<NetClientResourceConfig> prepared(new NetClientResourceConfig(config));
        // 各位置独立建池。使用公共模板的路径在此只预检一次。
        bool checkedCommon = false;
        const NetClientHostPoolOverride* positions[] = { &prepared->m_relay.m_discoveryHostPools,
            &prepared->m_relay.m_dialHostPools, &prepared->m_session.m_dialHostPools };
        for (const NetClientHostPoolOverride* position : positions)
        {
            if (position->m_enabled || !checkedCommon)
            {
                const int32_t status = (position->m_enabled ? position->m_pools : prepared->m_hostPools).validate();
                if (status != NI_OK)
                {
                    return status;
                }
            }
            if (!position->m_enabled)
            {
                checkedCommon = true;
            }
        }
        if (config.m_executor)
        {
            prepared->m_executor = std::make_shared<CTaskThreadConfig>(*config.m_executor);
        }
        if (config.m_filePools.m_thread)
        {
            prepared->m_filePools.m_thread = std::make_shared<CTaskThreadConfig>(*config.m_filePools.m_thread);
        }
        m_resources = prepared;
        return NI_OK;
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

int32_t NetClientManager::connectHost(void* host, const char* address, uint32_t port, uint64_t* peer)
{
    return NetClientDialOperation::connectHost(LibuvTcp::hostConnect, host, address, port, peer);
}

/** 本程序入口将LibuvTcp接入通用宿主表；NetWork不选择具体实现
@return NI_OK或错误码
*/
int32_t NetClientManager::configureHost()
{
    NetHostFunctions functions = {};
    functions.structSize = sizeof(functions);
    functions.version = 1;
    functions.create = LibuvTcp::hostCreate;
    functions.listen = LibuvTcp::hostListen;
    functions.connect = &connectHost;
    functions.poll = LibuvTcp::hostPoll;
    functions.write = LibuvTcp::post;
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
    const int32_t result = NetWork::configureHost(functions, LibuvTcp::hostDialOutputPending, 16U * 1024U * 1024U);
    return result == NI_OK ? NetExecution::configure(functions.execution) : result;
}

NetClientManager::NetClientManager() :
m_stop(false),
m_hostConfigured(false),
m_initialized(false),
m_running(false),
m_completed(false),
m_cleanupFailed(false),
m_runForMs(0),
m_timeFromReady(false),
m_thread(0),
m_previousInterrupt(),
m_previousTerminate(),
m_interruptInstalled(false),
m_terminateInstalled(false),
m_platformSignalInstalled(false)
{

}

NetClientManager::~NetClientManager()
{
    uninit();
}

NetClientManager& NetClientManager::instance()
{
    // 先构造任务管理器，保证本管理对象析构兜底时任务管理器仍然存在；此处不创建线程。
    CTaskThreadManager::instance();
    static NetClientManager s_manager;
    return s_manager;
}

int NetClientManager::init(const std::vector<std::string>& arguments)
{
    if (m_initialized || m_running || m_thread != 0 || m_task || m_child ||
        m_interruptInstalled || m_terminateInstalled || m_platformSignalInstalled)
    {
        return 1;
    }
    m_stop.store(false);
    m_completed = false;
    m_cleanupFailed = false;
    g_clientGatewaySignal.store(false, std::memory_order_relaxed);
    int result = 1;
    try
    {
        result = prepare(arguments);
    }
    catch (...)
    {
        CSystem::writeTextOutput("NetClientManager startup failed\n", stderr);
    }
    if (result != 0)
    {
        return uninit() ? result : 1;
    }
    m_initialized = true;
    return 0;
}

int NetClientManager::prepare(const std::vector<std::string>& input)
{
    std::vector<std::string> arguments(input);
    if (arguments.size() == 1 && arguments[0] == "--help")
    {
        const char* help =
            "NetClientManager is an internal Guard-owned process. Business code uses NetSender.\n"
            "Internal startup requires --guard-pid=<PID> --guard-birth=<uint64> --launch=<uint64>.\n"
            "Configure the gateway through NetClientManagerGuard --help; this process does not replace or launch Guard.\n";
        if (!CSystem::writeTextOutput(help, stdout))
        {
            CSystem::writeTextOutput("Cannot write client gateway help\n", stderr);
            return 1;
        }
        return 0;
    }
    uint32_t guardPid = 0;
    uint64_t guardBirth = 0, launch = 0;
    std::vector<std::string> configurationArguments;
    if (!NetClientGatewayChild::parse(arguments, guardPid, guardBirth, launch, configurationArguments))
    {
        CSystem::writeTextOutput("Missing or invalid Guard launch identity\n", stderr);
        return 2;
    }
    arguments.swap(configurationArguments);
    NetClientGatewayConfiguration configuration(m_resources ? *m_resources : NetClientResourceConfig());
    if (!NetClientGatewayConfiguration::parseArguments(arguments, configuration, m_stopFile))
    {
        CSystem::writeTextOutput("invalid client gateway configuration; use --help\n", stderr);
        return 2;
    }
    const int32_t tlsValidated = configuration.validateTls();
    if (tlsValidated != NI_OK)
    {
        CSystem::writeTextOutput("Invalid client gateway TLS configuration\n", stderr);
        return tlsValidated == NI_NO_MEMORY ? 1 : 2;
    }
    if (!installSignals())
    {
        return 1;
    }
    m_child.reset(new NetClientGatewayChild());
    const int32_t authorized = m_child->authorize(guardPid, guardBirth, launch,
        configuration.m_resources.m_leaseWaitMs, m_stop, &g_clientGatewaySignal);
    if (authorized != NI_OK)
    {
        CSystem::writeTextOutput("Guard launch authorization was not granted\n", stderr);
        return authorized == NI_CANCELLED ? 2 : 1;
    }
    if (!m_hostConfigured)
    {
        // NetWork同时登记默认文件后端；本对象后续init继续使用同一份进程宿主表。
        if (configureHost() != NI_OK)
        {
            return 1;
        }
        m_hostConfigured = true;
    }
    // 取得Guard许可后按本代用途安装接收器和文件后端；本代失败仍由生命周期负责回收。
    ProcessWork& work = NetSenderDesktopBackend::processWork();
    const bool cache = configuration.m_protocol == 3 && !configuration.m_cachePath.empty() && NetWork::nativeFileIoConfigured();
    const bool lowMemory = ProcessWorkMemory::needsLowMemory(ProcessWorkMemory::Role::Client);
    if (lowMemory)
    {
        configuration.m_resources.m_process.useLowMemory();
        for (auto* local : { &configuration.m_resources.m_relay.m_local, &configuration.m_resources.m_session.m_local })
        {
            local->m_receiver.useLowMemory();
            local->m_reserve = (std::min)(local->m_reserve, 8U);
        }
    }
    if (!work.canStartExclusiveReceive() ||
        (m_resources && cache && NetWork::configureFilePools(m_resources->m_filePools) != NI_OK) ||
        ((lowMemory || m_resources || work.lowMemoryMode()) && !work.configure(configuration.m_resources.m_process)))
    {
        return 1;
    }
    const NetSenderReceiverConfig& receive = configuration.m_protocol == 3 ?
        configuration.m_resources.m_relay.m_local.m_receiver : configuration.m_resources.m_session.m_local.m_receiver;
    const auto fileThread = cache ? NetWork::nativeFileThreadConfig() : std::shared_ptr<const CTaskThreadConfig>();
    const bool usesDefault = !configuration.m_resources.m_executor || (cache && !fileThread);
    if ((fileThread && !fileThread->acceptsStartupTask()) ||
        !CTaskThreadManager::instance().canStartThreads(cache ? 4U : 3U, usesDefault) ||
        work.configuredReceivePayloadLimit(receive.m_bytes, receive.m_initial) < 16440)
    {
        return 1;
    }
    m_lifetime.reset(new NetClientGatewayLifetime());
    /** 在当前主线程停止本对象的任务，捕获对象存活至 m_lifetime 销毁
    */
    const auto stop = [this]() { stopTask(); };
    if (!m_lifetime->init(stop))
    {
        return 1;
    }
    m_runForMs = configuration.m_runForMs;
    m_timeFromReady = configuration.m_protocol == 3;
    m_task.reset(new NetClientGatewayTask(configuration, static_cast<bool>(m_resources)));
    const int32_t stopping = m_stop.load() || g_clientGatewaySignal.load(std::memory_order_relaxed) ?
        1 : m_child->stopping();
    if (stopping != 0)
    {
        m_task->stopTask();
        return stopping > 0 ? 2 : 1;
    }
    m_thread = m_resources && m_resources->m_executor ? CTaskThreadManager::instance().init(*m_resources->m_executor) :
        CTaskThreadManager::instance().init();
    if (m_thread == 0)
    {
        return 1;
    }
    auto executor = CTaskThreadManager::instance().getThreadInterface(m_thread);
    if (!executor)
    {
        return 1;
    }
    if (!executor->tryPostTaskResult(m_task, 1, true, false).m_committed)
    {
        return 1;
    }
    executor.reset();
    return 0;
}

bool NetClientManager::installSignals()
{
#ifdef _WIN32
    m_previousInterrupt = std::signal(SIGINT, ClientGatewaySignal);
    if (m_previousInterrupt == SIG_ERR)
#else
    struct sigaction stopAction = {};
    stopAction.sa_handler = ClientGatewaySignal;
    stopAction.sa_flags = SA_RESTART;
    if (sigemptyset(&stopAction.sa_mask) != 0 || sigaction(SIGINT, &stopAction, &m_previousInterrupt) != 0)
#endif
    {
        return false;
    }
    m_interruptInstalled = true;
#ifdef _WIN32
    m_previousTerminate = std::signal(SIGTERM, ClientGatewaySignal);
    if (m_previousTerminate == SIG_ERR)
#else
    if (sigaction(SIGTERM, &stopAction, &m_previousTerminate) != 0)
#endif
    {
        return false;
    }
    m_terminateInstalled = true;
#ifdef _WIN32
    if (!SetConsoleCtrlHandler(ClientGatewayConsole, TRUE))
    {
        return false;
    }
    m_platformSignalInstalled = true;
#else
    if (sigaction(SIGPIPE, nullptr, &m_previousPipe) != 0)
    {
        return false;
    }
    if (m_previousPipe.sa_handler == SIG_DFL)
    {
        struct sigaction handled = {};
        // 默认动作可能已有被宿主屏蔽的挂起信号；安装非终止处理器时保留该信号。
        handled.sa_handler = [](int) {};
        handled.sa_flags = SA_RESTART;
        if (sigemptyset(&handled.sa_mask) != 0 || sigaction(SIGPIPE, &handled, nullptr) != 0)
        {
            return false;
        }
        m_platformSignalInstalled = true;
    }
#endif
    return true;
}

void NetClientManager::stop()
{
    m_stop.store(true);
}

bool NetClientManager::stopTask()
{
    stop();
    try
    {
        const bool readinessRevoked = !m_child || m_child->revoke() == NI_OK;
        if (!readinessRevoked)
        {
            m_cleanupFailed = true;
            CSystem::writeTextOutput("Cannot revoke client gateway readiness\n", stderr);
        }
        if (m_task)
        {
            m_task->stopTask();
        }
        if (m_thread != 0)
        {
            // 关闭接纳并通知当前实际任务；有限任务自行收尾，排队任务不再开始。
            const CTaskThreadResult joined = CTaskThreadManager::instance().uninit(m_thread);
            if (joined.m_status != CTaskThreadOk && joined.m_status != CTaskThreadNotFound)
            {
                m_cleanupFailed = true;
                return false;
            }
            m_thread = 0;
        }
        return readinessRevoked;
    }
    catch (...)
    {
        m_cleanupFailed = true;
        CSystem::writeTextOutput("NetClientManager cannot finish task cleanup\n", stderr);
        return false;
    }
}

int NetClientManager::run()
{
    if (!m_initialized || m_running || m_completed)
    {
        return 1;
    }
    if (!m_task)
    {
        m_completed = true;
        return 0;
    }
    m_running = true;
    int result = 1;
    try
    {
        bool announced = false;
        uint64_t deadline = m_runForMs && !m_timeFromReady ? NetInterface::monotonicMilliseconds() + m_runForMs : 0;
        while (!m_task->done())
        {
            if (!m_lifetime->poll())
            {
                break;
            }
            const int32_t lifecycleStop = m_child ? m_child->stopping() : NI_INVALID_STATE;
            if (lifecycleStop < 0)
            {
                CSystem::writeTextOutput("Cannot inspect client gateway stop request\n", stderr);
                m_cleanupFailed = true;
                break;
            }
            bool stopRequested = m_stop.load() || g_clientGatewaySignal.load(std::memory_order_relaxed) || lifecycleStop != 0;
            if (!stopRequested && !m_stopFile.empty())
            {
                const int state = NetClientGatewayConfiguration::stopFileState(m_stopFile);
                if (state < 0)
                {
                    CSystem::writeTextOutput("Cannot inspect client gateway stop file\n", stderr);
                    m_cleanupFailed = true;
                    break;
                }
                stopRequested = state == 1;
            }
            if (stopRequested)
            {
                break;
            }
            const bool started = m_task->started();
            const bool ready = m_task->ready();
            const int32_t published = m_child->publish(started, ready);
            if (published != NI_OK)
            {
                m_cleanupFailed = published != NI_CANCELLED;
                break;
            }
            if (started && !announced)
            {
                const std::string announcement = CStringManager::Format("CLIENT_GATEWAY_STARTED pid=%u\n",
                    static_cast<uint32_t>(CSystem::currentProcessPid()));
                if (announcement.empty() || !CSystem::writeTextOutput(announcement.c_str(), stdout))
                {
                    m_cleanupFailed = true;
                    break;
                }
                announced = true;
                if (m_runForMs && m_timeFromReady)
                {
                    deadline = NetInterface::monotonicMilliseconds() + m_runForMs;
                }
            }
            uint32_t sleepMs = m_resources ? m_resources->m_pollMs : 10;
            if (deadline)
            {
                const uint64_t now = NetInterface::monotonicMilliseconds();
                if (now >= deadline)
                {
                    break;
                }
                sleepMs = static_cast<uint32_t>((std::min<uint64_t>)(sleepMs, deadline - now));
            }
            CSystem::Sleep(sleepMs);
        }
        if (stopTask() && !m_cleanupFailed && m_task->error() == 0 && !m_lifetime->failed())
        {
            result = CSystem::writeTextOutput("CLIENT_GATEWAY_STOPPED\n", stdout) ? 0 : 1;
        }
        else
        {
            const std::string error = CStringManager::Format("NetClientManager shutdown failed: lifecycle=%s task=%d\n",
                m_cleanupFailed || m_lifetime->failed() ? "failed" : "ok", m_task->error());
            CSystem::writeTextOutput(error.empty() ? "NetClientManager shutdown failed\n" : error.c_str(), stderr);
        }
    }
    catch (...)
    {
        CSystem::writeTextOutput("NetClientManager run failed\n", stderr);
        stopTask();
    }
    m_running = false;
    m_completed = true;
    return result;
}

bool NetClientManager::uninit()
{
    if (m_running)
    {
        stop();
        return false;
    }
    if (!stopTask())
    {
        return false;
    }
    m_task.reset();
    m_child.reset();
    m_lifetime.reset();
    m_stopFile.clear();
    bool restored = true;
    if (m_platformSignalInstalled)
    {
#ifdef _WIN32
        const bool removed = SetConsoleCtrlHandler(ClientGatewayConsole, FALSE) != FALSE;
#else
        const bool removed = sigaction(SIGPIPE, &m_previousPipe, nullptr) == 0;
#endif
        if (removed)
        {
            m_platformSignalInstalled = false;
        }
        else
        {
            restored = false;
        }
    }
    if (m_interruptInstalled)
    {
#ifdef _WIN32
        if (std::signal(SIGINT, m_previousInterrupt) != SIG_ERR)
#else
        if (sigaction(SIGINT, &m_previousInterrupt, nullptr) == 0)
#endif
        {
            m_interruptInstalled = false;
        }
        else
        {
            restored = false;
        }
    }
    if (m_terminateInstalled)
    {
#ifdef _WIN32
        if (std::signal(SIGTERM, m_previousTerminate) != SIG_ERR)
#else
        if (sigaction(SIGTERM, &m_previousTerminate, nullptr) == 0)
#endif
        {
            m_terminateInstalled = false;
        }
        else
        {
            restored = false;
        }
    }
    m_initialized = false;
    m_completed = false;
    return restored;
}

/** 进程入口，只读取平台参数并顺序调用管理器的生命周期
@param [in] argc 原平台参数数量
@param [in] argv 原平台参数，Windows经CSystem读取Unicode命令行
@return 正常退出0，启动运行失败1，参数错误2
*/
int main(int argc, char** argv)
{
#ifdef _WIN32
    if (!CSystem::bindInheritedOutput())
    {
        return 1;
    }
    if (!CDump::declareDumpFile())
    {
        std::fputs("Cannot install gateway crash diagnostics\n", stderr);
    }
#endif
    try
    {
        std::vector<std::string> arguments;
        if (!CSystem::commandArguments(argc, argv, arguments))
        {
            return 2;
        }
        NetClientManager& manager = NetClientManager::instance();
        int result = manager.init(arguments);
        if (result == 0)
        {
            result = manager.run();
        }
        return manager.uninit() ? result : 1;
    }
    catch (...)
    {
        CSystem::writeTextOutput("NetClientManager entry failed\n", stderr);
        return 1;
    }
}

// 嵌入式宿主示例。用此入口替换上面的命令行 main，缺省执行帮助。
// 正常启动由Guard传入完整的一次性启动许可；业务通过NetSender启动，不直接调用本入口。
// int main(int argc, char** argv)
// {
// #ifdef _WIN32
//     if (!CSystem::bindInheritedOutput())
//     {
//         return 1;
//     }
//     if (!CDump::declareDumpFile())
//     {
//         std::fputs("Cannot install gateway crash diagnostics\n", stderr);
//     }
// #endif
//     std::vector<std::string> arguments;
//     if (!CSystem::commandArguments(argc, argv, arguments))
//     {
//         return 2;
//     }
//     if (arguments.empty())
//     {
//         arguments.push_back("--help");
//     }
//     NetClientResourceConfig resources;
//     resources.m_relay.m_drainMs = 3000;
//     resources.m_session.m_requestsPerPeer = 16;
//     NetClientManager& manager = NetClientManager::instance();
//     if (manager.configure(resources) != NI_OK)
//     {
//         return 1;
//     }
//     int result = manager.init(arguments);
//     if (result == 0)
//     {
//         // 需要提前退出时，其他普通线程可调用 manager.stop()。
//         result = manager.run();
//     }
//     return manager.uninit() ? result : 1;
// }