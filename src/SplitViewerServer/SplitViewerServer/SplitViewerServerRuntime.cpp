#include "SplitViewerServerRuntime.h"
#include "SplitViewerServerNetworkTask.h"
#include "SplitViewerServerDispatchHelper.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <cstdio>

volatile std::sig_atomic_t SplitViewerServerRuntime::s_signal = 0;

void SplitViewerServerRuntime::signal(int value)
{
    (void)value;
    s_signal = 1;
}

int SplitViewerServerRuntime::run(int argc, char** argv)
{
    std::vector<std::string> arguments;
    if (!CSystem::commandArguments(argc, argv, arguments) || !g_config.load(arguments))
    {
        std::fputs("Invalid SplitViewerServer option; use --help\n", stderr);
        return 2;
    }
    if (g_config.m_help)
    {
        std::puts("SplitViewerServer product=102: --protocol=3 --gateway-pid=N --workers=2..8 --run-for-ms=N --stop-file=UTF8_PATH --low-memory (automatic up to 2 GiB physical RAM)");
        return 0;
    }
    if (!g_config.m_stopFile.empty() && CSystem::fileExists(CStringManager::Utf8ToUnicode(g_config.m_stopFile)))
    {
        std::fputs("Stop file already exists\n", stderr);
        return 2;
    }
    std::signal(SIGINT, &SplitViewerServerRuntime::signal);
    std::signal(SIGTERM, &SplitViewerServerRuntime::signal);
    uint32_t threadId = 0;
    try
    {
        std::shared_ptr<SplitViewerServerNetworkTask> task(new SplitViewerServerNetworkTask(g_config));
        threadId = CTaskThreadManager::instance().init();
        std::shared_ptr<CTaskThread> executor = CTaskThreadManager::instance().getThreadInterface(threadId);
        if (!executor)
        {
            if (threadId != 0)
            {
                SplitViewerServerDispatchHelper::retire(threadId, g_config.m_retireRetryMs);
            }
            return 3;
        }
        if (!executor->tryPostTaskResult(task).m_committed)
        {
            SplitViewerServerDispatchHelper::retire(threadId, g_config.m_retireRetryMs);
            std::fputs("SplitViewerServer network task was not accepted\n", stderr);
            return 3;
        }
        executor.reset();
        const std::wstring stopFile = CStringManager::Utf8ToUnicode(g_config.m_stopFile);
        const uint64_t start = SplitViewerServerDispatchHelper::now();
        while (!task->m_done.load())
        {
            if (s_signal != 0 ||
                (g_config.m_runForMs != 0 && SplitViewerServerDispatchHelper::now() - start >= g_config.m_runForMs) ||
                (!stopFile.empty() && CSystem::fileExists(stopFile)))
            {
                task->stopTask();
            }
            CSystem::sleepPrecise(g_config.m_stopPollMs);
        }
        SplitViewerServerDispatchHelper::retire(threadId, g_config.m_retireRetryMs);
        threadId = 0;
        if (task->m_error.load() != NI_OK)
        {
            std::fprintf(stderr, "SplitViewerServer failed: %d\n", task->m_error.load());
            return 1;
        }
        std::puts("SPLITVIEWER_SERVICE_STOPPED");
        return 0;
    }
    catch (...)
    {
        if (threadId != 0)
        {
            SplitViewerServerDispatchHelper::retire(threadId, g_config.m_retireRetryMs);
        }
        std::fputs("SplitViewerServer initialization or execution failed\n", stderr);
        return 1;
    }
}
