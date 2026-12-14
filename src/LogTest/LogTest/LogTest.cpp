#include "LogReceive.h"
#include "LogTask.h"
#include "NetReceive.h"
#include "ScreenTask.h"
#include "CDump/CDumpAPI.h"
#include "CSystem/CSystemAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <csignal>
#include <cstdio>

static_assert(ATOMIC_BOOL_LOCK_FREE == 2, "LogTest requires a signal-safe stop flag");
static std::atomic<bool> g_stopping(false);

/** Signal handlers only publish shutdown intent to the lifecycle owner. */
static void RequestStop(int)
{
    g_stopping.store(true);
}

#ifdef _WIN32
static std::atomic<bool> g_stopped(false);

static BOOL WINAPI ConsoleStop(DWORD event)
{
    if (event == CTRL_CLOSE_EVENT || event == CTRL_BREAK_EVENT || event == CTRL_C_EVENT)
    {
        RequestStop(0);
        if (event == CTRL_CLOSE_EVENT)
        {
            for (size_t attempt = 0; attempt < 450 && !g_stopped.load(); ++attempt)
            {
                CSystem::Sleep(10);
            }
        }
        return TRUE;
    }
    return FALSE;
}
#endif

/** Keep the thread ID even if submission fails so that startup can unwind. */
static bool StartOutput(const std::shared_ptr<LogOutput>& output, uint32_t& id)
{
    CTaskThreadManager& manager = CTaskThreadManager::instance();
    if (!output->init())
    {
        return false;
    }
    id = manager.init();
    const std::shared_ptr<CTaskThread> worker = manager.getThreadInterface(id);
    return worker && worker->postTask(output) && output->waitStarted();
}

int main()
{
    CDump::declareDumpFile();
    std::signal(SIGTERM, RequestStop);
    std::signal(SIGINT, RequestStop);
#ifdef _WIN32
    SetConsoleCtrlHandler(ConsoleStop, TRUE);
#endif
    LogManager::instance().set(true, false);
    std::shared_ptr<ScreenTask> screen(new ScreenTask);
    std::shared_ptr<LogTask> file(new LogTask);
    NetExecution execution;
    NetSenderExecutionScope scope(execution);
    NetReceive network(*screen, *file);
    LogReceive receive(*screen, *file, network, g_stopping);
    ProcessWork& work = NetSenderDesktopBackend::processWork();
    uint32_t screenId = 0;
    uint32_t fileId = 0;
    const bool outputs = StartOutput(screen, screenId) && StartOutput(file, fileId);
#ifdef _WIN32
    const bool external = outputs && NetSenderDesktopBackend::prepareExternalReceiver() == NI_OK;
    const bool receiving = external && work.setReceiveName("LogTest1.3") &&
        work.addProcessReceiveCallback(&receive) && work.initReceive();
#else
    const bool external = outputs && NetSenderDesktopBackend::configureClientMemory() == NI_OK &&
        NetSenderDesktopBackend::prepareExternalReceiver() == NI_OK;
    const bool receiving = external && work.setReceiveName("LogTest1.3") &&
        work.addProcessReceiveCallback(&receive) &&
        (work.lowMemoryMode() ? work.initLowMemoryReceive(500 * 1024) : work.initReceive());
#endif
    const bool online = receiving && execution.status() == NI_OK && network.init();
    if (!online)
    {
        std::fprintf(stderr, "LogTest %s unavailable\n", receiving ? "network forwarding" : "local receiver");
    }
    while (receiving && !g_stopping.load())
    {
        execution.begin();
        if (online)
        {
            network.poll();
        }
        CSystem::Sleep(execution.remainingWaitMs(online ? 2 : 25));
    }
    g_stopping.store(true);
    bool clean = !online || network.shutdown();
    if (external)
    {
        work.uninitReceive();
        clean = NetSenderDesktopBackend::externalReceiverStopped() == NI_OK && clean;
    }
    if (screenId)
    {
        clean = CTaskThreadManager::instance().uninit(screenId).m_committed && clean;
    }
    if (fileId)
    {
        clean = CTaskThreadManager::instance().uninit(fileId).m_committed && clean;
    }
    LogManager::instance().uninitAll();
#ifdef _WIN32
    g_stopped.store(true);
#endif
    return receiving && clean ? 0 : 1;
}