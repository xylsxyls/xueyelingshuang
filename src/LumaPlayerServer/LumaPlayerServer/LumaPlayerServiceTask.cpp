#include "LumaPlayerServer.h"
#include "NetServerEnrollment.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include "CSystem/CSystemAPI.h"
#include <chrono>
#include <cstdio>

LumaPlayerServiceTask::LumaPlayerServiceTask(int32_t pid) :
m_gatewayPid(pid),
m_stop(false),
m_done(false),
m_error(NI_OK),
m_generationClosed(false)
{

}

void LumaPlayerServiceTask::stopTask()
{
    m_stop.store(true);
}

bool LumaPlayerServiceTask::done() const
{
    return m_done.load();
}

int32_t LumaPlayerServiceTask::error() const
{
    return m_error.load();
}

bool LumaPlayerServiceTask::isAccountRequest(uint32_t operation)
{
    return (operation >= ACCOUNT_REGISTER_PASSWORD && operation <= ACCOUNT_QUERY_CHANNELS) ||
        operation == ACCOUNT_VERIFY_PASSWORD_SMS || operation == ACCOUNT_RESET_PASSWORD;
}

void LumaPlayerServiceTask::onServiceReady(uint64_t endpoint)
{
    std::printf("LUMA_SERVICE_READY endpoint=%llu product=101 pid=%u\n", static_cast<unsigned long long>(endpoint), CSystem::currentProcessPid());
    std::fflush(stdout);
}

bool LumaPlayerServiceTask::onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin)
{
    if (frame.m_kind == NI_REQUEST && !isAccountRequest(frame.m_messageType))
    {
        NetInterfaceFrame reply = frame;
        reply.m_kind = NI_RESPONSE;
        uint8_t bytes[16];
        uint32_t required = 0;
        if (NetInterfaceRpc::encode(NI_RESPONSE, NI_RPC_FAILED, 0, nullptr, 0, bytes, sizeof(bytes), required) != NI_OK)
        {
            m_generationClosed = true;
            return true;
        }
        reply.m_payload = bytes;
        reply.m_payloadSize = required;
        const int32_t sent = m_service->send(reply);
        if (sent != NI_OK && sent != NI_LIMIT_EXCEEDED)
        {
            m_generationClosed = true;
        }
        return sent != NI_LIMIT_EXCEEDED;
    }
    return m_proxy->accept(frame, origin);
}

void LumaPlayerServiceTask::onServiceClosed(int32_t reason)
{
    std::fprintf(stderr, "LUMA_SERVICE_CLOSED reason=%d\n", reason);
    m_generationClosed = true;
}

void LumaPlayerServiceTask::doTask()
{
    NetExecution execution;
    NetExecutionScope hostScope(execution);
    NetSenderExecutionScope executionScope(execution);
    if (execution.status() != NI_OK)
    {
        m_error.store(execution.status());
        m_done.store(true);
        return;
    }
    bool receiving = false;
    bool callbackRegistered = false;
    try
    {
        // 生命周期由本Task独占；登记失败不能关闭其他模块已有的接收器。
        callbackRegistered = ProcessWork::instance().canStartExclusiveReceive() &&
            ProcessWork::instance().addProcessReceiveCallback(&m_inbox);
        receiving = callbackRegistered && ProcessWork::instance().initReceive(16452, 64);
        if (!receiving)
        {
            m_error.store(NI_INVALID_STATE);
        }
        auto retryAt = std::chrono::steady_clock::now();
        while (receiving && !m_stop.load())
        {
            execution.begin();
            if (!m_service && std::chrono::steady_clock::now() >= retryAt)
            {
                int32_t selectedPid = 0;
                const int32_t selected = NetSenderService::findGateway(m_gatewayPid, selectedPid);
                if (selected != NI_OK && selected != NI_NOT_FOUND)
                {
                    std::fprintf(stderr, "Gateway lease lookup failed; reason=%d\n", selected);
                    m_error.store(selected);
                    break;
                }
                if (selected == NI_OK)
                {
                    m_generationClosed = false;
                    m_service.reset(new NetSenderService(m_inbox));
                    m_proxy.reset(new NetSenderServiceProxy(*m_service));
                    const int32_t connected = m_service->connectManaged(selectedPid, LUMA_PLAYER_PRODUCT,
                        NetServerEnrollment::proof, nullptr, this, 32, 1, 256);
                    if (connected != NI_OK)
                    {
                        std::fprintf(stderr, "LUMA_SERVICE_CONNECT_FAILED reason=%d\n", connected);
                        m_service->shutdown();
                        m_proxy.reset();
                        m_service.reset();
                    }
                }
                retryAt = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
            }
            if (m_service)
            {
                const bool running = m_service->poll();
                if (running && !m_generationClosed)
                {
                    m_proxy->poll();
                }
                if (!running || m_generationClosed || !m_proxy->valid())
                {
                    m_service->shutdown();
                    m_proxy.reset();
                    m_service.reset();
                }
            }
            CSystem::sleepPrecise(execution.remainingWaitMs(2));
        }
    }
    catch (...)
    {
        m_error.store(NI_NO_MEMORY);
    }
    if (m_service)
    {
        m_service->shutdown();
    }
    m_proxy.reset();
    m_service.reset();
    if (callbackRegistered)
    {
        // 初始化失败也移除已登记的借用回调，防止任务析构后仍留下悬空收件箱。
        while (!ProcessWork::instance().uninitReceiveCallback(&m_inbox))
        {
            // 回调借用尚未归还时保留收件箱；不能带悬空指针退出Task。
            CSystem::sleepPrecise(1);
        }
    }
    m_done.store(true);
}