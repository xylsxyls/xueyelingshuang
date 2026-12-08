#include "BatchPrinterGatewayTests.h"
#include "BatchPrinterAccountLifecycleTestTask.h"
#include "BatchPrinterGatewayProducerTask.h"
#include "BatchPrinterServerTestClient.h"
#define BATCHPRINTERCORE_USE_C_API
#include "BatchPrinterCore/BatchPrinterCoreAPI.h"
#include "NetInterface/NetInterfaceAPI.h"
#include "CSystem/CSystemAPI.h"
#include <chrono>
#include <memory>
#include <stdexcept>
#include <cstdio>

void BatchPrinterGatewayTests::queueBoundary()
{
    BatchPrinterAccountEventQueue queue(2, 4);
    BatchPrinterAccountEvent event;
    event.m_request = 17;
    event.m_body.assign(3, 31);
    if (!queue.push(event))
    {
        throw std::runtime_error("queue first admission");
    }
    if (!event.m_body.empty())
    {
        throw std::runtime_error("successful admission transfers body ownership");
    }
    event.m_body.assign(3, 99);
    if (queue.push(event))
    {
        throw std::runtime_error("queue byte budget must reject");
    }
    event.m_request = 18;
    event.m_body.assign(1, 32);
    if (!queue.push(event) || queue.push(event))
    {
        throw std::runtime_error("queue exact count and byte budget");
    }
    BatchPrinterAccountEvent output;
    if (!queue.pop(output) || output.m_request != 17 || output.m_body.size() != 3 || output.m_body[0] != 31)
    {
        throw std::runtime_error("queue owns its original FIFO input");
    }
    event.m_request = 18;
    event.m_body.assign(1, 32);
    if (!queue.push(event) || !queue.pop(output) || output.m_request != 18 || !queue.pop(output) || queue.pop(output))
    {
        throw std::runtime_error("queue releases admission budget");
    }
    if (output.m_request != 18 || output.m_body[0] != 32)
    {
        throw std::runtime_error("empty pop preserves output");
    }
    if (!queue.push(event))
    {
        throw std::runtime_error("queue refilled before clear");
    }
    queue.clear();
    event.m_body.assign(4, 33);
    if (!queue.push(event))
    {
        throw std::runtime_error("clear restores complete byte budget");
    }
}

void BatchPrinterGatewayTests::producers()
{
    const auto queue = std::make_shared<BatchPrinterAccountEventQueue>(128, 8192);
    const auto failed = std::make_shared<std::atomic<bool>>(false);
    std::vector<uint32_t> threads;
    threads.reserve(4);
    uint32_t next[4] = {};
    uint32_t received = 0;
    try
    {
        for (uint32_t producer = 0; producer < 4; ++producer)
        {
            const uint32_t id = CTaskThreadManager::instance().init();
            if (!id)
            {
                throw std::runtime_error("producer thread creation");
            }
            threads.push_back(id);
            std::shared_ptr<CTaskThread> thread = CTaskThreadManager::instance().getThreadInterface(id);
            if (!thread)
            {
                throw std::runtime_error("producer thread interface");
            }
            if (!thread->postTaskResult(std::make_shared<BatchPrinterGatewayProducerTask>(queue, producer, failed), 1).m_committed)
            {
                throw std::runtime_error("producer task not admitted");
            }
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (received < 64 && !failed->load() && std::chrono::steady_clock::now() < deadline)
        {
            BatchPrinterAccountEvent event;
            if (!queue->pop(event))
            {
                CSystem::sleepPrecise(1);
                continue;
            }
            if (event.m_body.size() != 2 || event.m_body[0] >= 4)
            {
                throw std::runtime_error("producer copied payload");
            }
            const uint32_t producer = event.m_body[0];
            if (event.m_body[1] != next[producer] || event.m_request != producer * 16 + next[producer] + 1)
            {
                throw std::runtime_error("each producer preserves submission order and request identity");
            }
            ++next[producer];
            ++received;
        }
        if (!finishProducers(threads, true))
        {
            throw std::runtime_error("producer thread drain failed");
        }
        if (failed->load() || received != 64)
        {
            throw std::runtime_error("all finite producers completed without loss");
        }
    }
    catch (...)
    {
        if (!finishProducers(threads, false))
        {
            std::fputs("BATCHPRINTER_PRODUCER_CLEANUP_FAILED\n", stderr);
        }
        throw;
    }
}

bool BatchPrinterGatewayTests::finishProducers(std::vector<uint32_t>& threads, bool drain)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    bool complete = true;
    for (uint32_t& id : threads)
    {
        while (id != 0)
        {
            const CTaskThreadResult result = drain ? CTaskThreadManager::instance().waitForEnd(id) :
                CTaskThreadManager::instance().uninit(id);
            if (result.m_status == CTaskThreadOk || result.m_status == CTaskThreadNotFound)
            {
                id = 0;
                break;
            }
            if ((result.m_status != CTaskThreadRetry && result.m_status != CTaskThreadBusy &&
                result.m_status != CTaskThreadNoMemory) || std::chrono::steady_clock::now() >= deadline)
            {
                complete = false;
                break;
            }
            CSystem::sleepPrecise(1);
        }
    }
    return complete;
}

void BatchPrinterGatewayTests::configuration()
{
    BatchPrinterCoreAccountConfig config;
    batchPrinterAccountDefaultConfig(&config);
    if (config.m_callbackLimit != 32 || config.m_callbackBytes != 262144 || config.m_shutdownWarningMs != 5000 ||
        config.m_requestObserver != nullptr || config.m_requestObserverContext != nullptr ||
        batchPrinterAccountConfigureNetworkHost(nullptr) != NI_NOT_SUPPORTED)
    {
        throw std::runtime_error("new configuration defaults and desktop host boundary");
    }
    BatchPrinterAccountHandle account = batchPrinterAccountCreate();
    if (!account)
    {
        throw std::runtime_error("create inactive configuration fixture");
    }
    config.m_device[0] = 1;
    config.m_callbackLimit = 0;
    const bool countRejected = batchPrinterAccountStart(account, &config) != 0;
    config.m_callbackLimit = 129;
    const bool largeCountRejected = batchPrinterAccountStart(account, &config) != 0;
    config.m_callbackLimit = 32;
    config.m_callbackBytes = 1048577;
    const bool bytesRejected = batchPrinterAccountStart(account, &config) != 0;
    config.m_callbackBytes = 8191;
    const bool smallBytesRejected = batchPrinterAccountStart(account, &config) != 0;
    config.m_callbackBytes = 262144;
    config.m_shutdownWarningMs = 99;
    const bool shortWarningRejected = batchPrinterAccountStart(account, &config) != 0;
    config.m_shutdownWarningMs = 60001;
    const bool longWarningRejected = batchPrinterAccountStart(account, &config) != 0;
    config.m_shutdownWarningMs = 5000;
    config.m_structSize -= 4;
    const bool sizeRejected = batchPrinterAccountStart(account, &config) != 0;
    batchPrinterAccountDestroy(account);
    if (!countRejected || !largeCountRejected || !bytesRejected || !smallBytesRejected ||
        !shortWarningRejected || !longWarningRejected || !sizeRejected)
    {
        throw std::runtime_error("invalid new or old ABI configuration rejected before startup");
    }
}

void BatchPrinterGatewayTests::transport(int32_t gatewayPid)
{
    if (gatewayPid <= 0)
    {
        throw std::runtime_error("transport case requires owned diagnostic client gateway");
    }
    BatchPrinterServerTestClient survivor(gatewayPid);
    survivor.wait([](const BatchPrinterCoreAccountSnapshot& state) { return state.m_connected && !state.m_busy; });
    {
        BatchPrinterServerTestClient closing(gatewayPid);
        const auto state = closing.wait([](const BatchPrinterCoreAccountSnapshot& value)
            { return value.m_connected && !value.m_busy; });
        if (state.m_authenticated || state.m_vipLevel || state.m_result == 0)
        {
            throw std::runtime_error("missing account authority cannot grant legal identity");
        }
        const auto stopping = std::chrono::steady_clock::now();
        closing.close();
        if (std::chrono::steady_clock::now() - stopping >= std::chrono::seconds(5))
        {
            throw std::runtime_error("closing one sender exceeded the shutdown budget");
        }
    }
    const auto state = survivor.snapshot();
    if (!state.m_connected || state.m_authenticated || state.m_vipLevel)
    {
        throw std::runtime_error("closing one sender preserves other transport and no authority");
    }
    const auto stopping = std::chrono::steady_clock::now();
    survivor.close();
    if (std::chrono::steady_clock::now() - stopping >= std::chrono::seconds(5))
    {
        throw std::runtime_error("closing the final sender exceeded the shutdown budget");
    }
}
void BatchPrinterGatewayTests::concurrentLifecycle()
{
    const int32_t baseline = CTaskThreadManager::instance().count();
    std::vector<uint32_t> threads;
    std::vector<std::shared_ptr<BatchPrinterAccountLifecycleTestTask>> tasks;
    threads.reserve(8);
    tasks.reserve(8);
    try
    {
        for (int index = 0; index < 8; ++index)
        {
            const auto task = std::make_shared<BatchPrinterAccountLifecycleTestTask>();
            const uint32_t id = CTaskThreadManager::instance().init();
            if (!id) { throw std::runtime_error("lifecycle worker unavailable"); }
            threads.push_back(id);
            tasks.push_back(task);
            const auto worker = CTaskThreadManager::instance().getThreadInterface(id);
            if (!worker || !worker->postTaskResult(task).m_committed || !task->m_ready.wait(5000))
            {
                throw std::runtime_error("lifecycle start barrier failed");
            }
        }
        for (const auto& task : tasks) { task->m_start.signal(); }
        if (!finishProducers(threads, true)) { throw std::runtime_error("lifecycle worker drain failed"); }
    }
    catch (...)
    {
        for (const auto& task : tasks) { task->stopTask(); }
        finishProducers(threads, false);
        throw;
    }
    for (const auto& task : tasks)
    {
        if (!task->m_passed.load()) { throw std::runtime_error("concurrent account start or snapshot failed"); }
    }
    if (CTaskThreadManager::instance().count() != baseline) { throw std::runtime_error("account worker retained"); }
}