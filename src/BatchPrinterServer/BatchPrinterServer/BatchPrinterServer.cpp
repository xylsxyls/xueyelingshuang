#include "BatchPrinterServerNetworkTask.h"
#include "BatchPrinterServerHelper.h"
#include "BatchPrinterServerSignal.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <cstdio>
#include <memory>

int32_t main(int32_t argc, char** argv)
{
    std::vector<std::string> arguments;
    if (!CSystem::commandArguments(argc, argv, arguments))
    {
        return 2;
    }
    if (arguments.size() == 1 && arguments[0] == "--help")
    {
        std::puts("BatchPrinterServer " BATCHPRINTER_SERVER_VERSION ": product=106 protocol=3; --gateway-pid=N --run-for-ms=N --stop-file=UTF8_PATH");
        return 0;
    }
    BatchPrinterServerConfig config;
    if (!BatchPrinterServerHelper::arguments(arguments, config))
    {
        return 2;
    }
    BatchPrinterServerSignal signals;
    if (!signals.installed()) { return 1; }
    std::unique_ptr<BatchPrinterServerDispatcher> dispatcher;
    std::shared_ptr<BatchPrinterServerNetworkTask> network;
    uint32_t networkId = 0;
    bool networkAccepted = false;
    int32_t result = 1;
    try
    {
        dispatcher.reset(new BatchPrinterServerDispatcher(config));
        if (dispatcher->init())
        {
            network.reset(new BatchPrinterServerNetworkTask(config, *dispatcher));
            CTaskThreadConfig thread;
            thread.m_taskBuckets = BatchPrinterServerConfig::taskBuckets;
            networkId = CTaskThreadManager::instance().init(thread);
            std::shared_ptr<CTaskThread> executor = CTaskThreadManager::instance().getThreadInterface(networkId);
            networkAccepted = executor && executor->postTaskResult(network, 1).m_committed;
            executor.reset();
            const uint64_t started = BatchPrinterServerState::now();
            while (networkAccepted && !network->done())
            {
                if (signals.requested() || (config.m_runForMs != 0 && BatchPrinterServerState::now() - started >= config.m_runForMs) ||
                    (!config.m_stopFile.empty() && CSystem::fileExists(CStringManager::Utf8ToUnicode(config.m_stopFile))))
                {
                    network->stopTask();
                }
                CSystem::sleepPrecise(10);
            }
            result = networkAccepted && network->error() == NI_OK ? 0 : 1;
        }
    }
    catch (...)
    {
        result = 1;
    }
    if (network)
    {
        network->stopTask();
    }
    while (networkId != 0)
    {
        const CTaskThreadResult stopped = CTaskThreadManager::instance().uninit(networkId);
        if (stopped.m_status == CTaskThreadOk || stopped.m_status == CTaskThreadNotFound)
        {
            networkId = 0;
            break;
        }
        // 网络任务借用dispatcher；确认停止前不能销毁后者。
        if (stopped.m_status != CTaskThreadRetry && stopped.m_status != CTaskThreadBusy &&
            stopped.m_status != CTaskThreadNoMemory && (!networkAccepted || (network && network->done())))
        {
            std::fprintf(stderr, "BATCHPRINTER_NETWORK_REGISTRY_CLEANUP_FAILED status=%d\n", stopped.m_status);
            result = 1;
            break;
        }
        CSystem::sleepPrecise(config.m_pollMs);
    }
    if (dispatcher)
    {
        dispatcher->finish();
    }
    std::puts("BATCHPRINTER_SERVICE_STOPPED");
    return result;
}
