#include "SplitViewerServerTestGatewayTask.h"
#include "Config.h"
#include "SplitViewerServerDispatchHelper.h"
#include "NetServerEnrollment.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <cstdio>

SplitViewerServerTestGatewayTask::SplitViewerServerTestGatewayTask(int32_t gatewayPid, const std::string& stopFile) :
m_done(false),
m_failed(false),
m_gatewayPid(gatewayPid),
m_stopFile(stopFile),
m_exit(false),
m_workerId(0),
m_readyEndpoint(0),
m_closed(false)
{

}

void SplitViewerServerTestGatewayTask::stopTask()
{
    m_exit.store(true);
}

void SplitViewerServerTestGatewayTask::onServiceReady(uint64_t endpoint)
{
    m_readyEndpoint = endpoint;
}

void SplitViewerServerTestGatewayTask::onServiceClosed(int32_t reason)
{
    (void)reason;
    m_closed = true;
}

bool SplitViewerServerTestGatewayTask::onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin)
{
    if (m_pending.size() >= 32 || frame.m_payloadSize > 8208 ||
        (frame.m_payloadSize != 0 && frame.m_payload == nullptr))
    {
        return false;
    }
    const auto executor = CTaskThreadManager::instance().getThreadInterface(m_workerId);
    if (!executor)
    {
        return false;
    }
    try
    {
        const auto request = std::make_shared<SplitViewerServerRequest>(frame, origin, 1, 0);
        const auto task = std::make_shared<SplitViewerServerTestEchoTask>(request);
        m_pending.push_back(task);
        try
        {
            if (!executor->tryPostTaskResult(task).m_committed)
            {
                m_pending.pop_back();
                return false;
            }
        }
        catch (...)
        {
            m_pending.pop_back();
            return false;
        }
        return true;
    }
    catch (...)
    {
        return false;
    }
}

void SplitViewerServerTestGatewayTask::doTask()
{
    bool receiving = false;
    bool registered = false;
    std::unique_ptr<NetSenderService> service;
    try
    {
        m_workerId = CTaskThreadManager::instance().init();
        registered = ProcessWork::instance().canStartExclusiveReceive() &&
            ProcessWork::instance().addProcessReceiveCallback(&m_inbox);
        receiving = registered && m_workerId != 0 && ProcessWork::instance().initReceive(16452, 64);
        if (receiving)
        {
            service.reset(new NetSenderService(m_inbox));
            const int32_t connected = service->connectManaged(m_gatewayPid, 0, NetServerEnrollment::proof,
                nullptr, this, 32, 1, 64);
            if (connected != NI_OK)
            {
                m_failed.store(true);
            }
            const uint64_t deadline = SplitViewerServerDispatchHelper::now() + 300000;
            while (!m_exit.load() && !m_failed.load() && !m_closed &&
                SplitViewerServerDispatchHelper::now() < deadline &&
                !CSystem::fileExists(CStringManager::Utf8ToUnicode(m_stopFile)))
            {
                if (!service->poll())
                {
                    m_failed.store(true);
                    break;
                }
                if (m_readyEndpoint != 0)
                {
                    std::printf("SPLITVIEWER_TRANSPORT_STUB_READY endpoint=%llu product=0\n",
                        static_cast<unsigned long long>(m_readyEndpoint));
                    std::fflush(stdout);
                    m_readyEndpoint = 0;
                }
                // 完成的取消先使尚未发送的工具响应失效，业务处理仍在有限Task
                for (const auto& task : m_pending)
                {
                    if (task->m_request->m_done.load() && task->m_request->m_frame.m_kind == NI_CANCEL)
                    {
                        for (const auto& pending : m_pending)
                        {
                            if (pending->m_request->m_frame.m_kind == NI_REQUEST &&
                                SplitViewerServerDispatchHelper::sameRequest(*pending->m_request, *task->m_request))
                            {
                                pending->m_request->m_drop = true;
                            }
                        }
                    }
                }
                for (auto item = m_pending.begin(); item != m_pending.end();)
                {
                    const auto& task = *item;
                    if (!task->m_request->m_done.load())
                    {
                        ++item;
                        continue;
                    }
                    if (task->m_request->m_result == SPLITVIEWER_SERVER_IGNORE || task->m_request->m_drop ||
                        task->m_request->m_frame.m_kind == NI_CANCEL)
                    {
                        item = m_pending.erase(item);
                        continue;
                    }
                    if (SplitViewerServerDispatchHelper::now() < task->m_readyAt)
                    {
                        ++item;
                        continue;
                    }
                    NetInterfaceFrame reply = task->m_request->m_frame;
                    reply.m_kind = NI_RESPONSE;
                    reply.m_payload = task->m_response.data();
                    reply.m_payloadSize = static_cast<uint32_t>(task->m_response.size());
                    const int32_t sent = service->send(reply);
                    if (sent == NI_LIMIT_EXCEEDED)
                    {
                        ++item;
                    }
                    else
                    {
                        if (sent != NI_OK && sent != NI_NOT_FOUND)
                        {
                            m_failed.store(true);
                        }
                        item = m_pending.erase(item);
                    }
                }
                CSystem::sleepPrecise(2);
            }
            // 只有停止请求或本批停止文件是预期退出；意外断开/五分钟到期必须失败
            if (!m_exit.load() && !CSystem::fileExists(CStringManager::Utf8ToUnicode(m_stopFile)))
            {
                m_failed.store(true);
            }
        }
        else
        {
            m_failed.store(true);
        }
    }
    catch (...)
    {
        m_failed.store(true);
    }
    if (service)
    {
        service->shutdown();
        service.reset();
    }
    if (registered)
    {
        while (!ProcessWork::instance().uninitReceiveCallback(&m_inbox))
        {
            CSystem::sleepPrecise(1);
        }
    }
    if (m_workerId != 0)
    {
        SplitViewerServerDispatchHelper::retire(m_workerId, g_config.m_retireRetryMs);
        m_workerId = 0;
    }
    m_pending.clear();
    m_done.store(true);
}

int SplitViewerServerTestGatewayTask::run(int argc, char** argv)
{
    std::vector<std::string> arguments;
    int32_t pid = 0;
    std::string stopFile;
    if (!CSystem::commandArguments(argc, argv, arguments))
    {
        return 2;
    }
    for (const auto& argument : arguments)
    {
        if (argument == "--transport-fixture")
        {
            continue;
        }
        if (argument.compare(0, 14, "--gateway-pid=") == 0 && pid == 0)
        {
            pid = CStringManager::parseInt32(CStringManager::Utf8ToUnicode(argument.substr(14)), -1);
        }
        else if (argument.compare(0, 12, "--stop-file=") == 0 && stopFile.empty())
        {
            stopFile = argument.substr(12);
        }
        else
        {
            return 2;
        }
    }
    if (pid <= 0 || stopFile.empty() || CSystem::fileExists(CStringManager::Utf8ToUnicode(stopFile)))
    {
        return 2;
    }
    uint32_t id = 0;
    try
    {
        const auto task = std::make_shared<SplitViewerServerTestGatewayTask>(pid, stopFile);
        id = CTaskThreadManager::instance().init();
        auto executor = CTaskThreadManager::instance().getThreadInterface(id);
        if (!executor)
        {
            if (id != 0)
            {
                SplitViewerServerDispatchHelper::retire(id, g_config.m_retireRetryMs);
            }
            return 1;
        }
        if (!executor->tryPostTaskResult(task).m_committed)
        {
            SplitViewerServerDispatchHelper::retire(id, g_config.m_retireRetryMs);
            return 1;
        }
        executor.reset();
        while (!task->m_done.load())
        {
            CSystem::sleepPrecise(5);
        }
        SplitViewerServerDispatchHelper::retire(id, g_config.m_retireRetryMs);
        id = 0;
        return task->m_failed.load() ? 1 : 0;
    }
    catch (...)
    {
        if (id != 0)
        {
            SplitViewerServerDispatchHelper::retire(id, g_config.m_retireRetryMs);
        }
        return 1;
    }
}