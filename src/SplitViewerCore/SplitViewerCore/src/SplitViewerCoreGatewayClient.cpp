#include "SplitViewerCoreGatewayClient.h"
#include "SplitViewerCoreGatewayRuntime.h"
#include "CSystem/CSystemAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <memory>

SplitViewerCoreGatewayClient::SplitViewerCoreGatewayClient() :
m_runtime(nullptr)
{

}

SplitViewerCoreGatewayClient::~SplitViewerCoreGatewayClient()
{
    shutdown();
}

bool SplitViewerCoreGatewayClient::shutdown()
{
    if (m_runtime == nullptr)
    {
        return true;
    }
    // 正常owner先异步停止；析构只作有截止兜底，不向正在析构的业务交付回调
    m_runtime->stopForwarding();
    close();
    const uint64_t deadline = SplitViewerCoreGatewayRuntime::now() + m_runtime->m_config.m_closeTimeoutMs;
    while (!uninit() && SplitViewerCoreGatewayRuntime::now() < deadline)
    {
        poll();
        CSystem::sleepPrecise(1);
    }
    if (m_runtime != nullptr)
    {
        // SDK违反停止/销毁契约时不能释放仍被借用的context；明确报错，禁止伪报资源已释放
        LOGERROR("Gateway did not release before shutdown deadline; disabled callback context retained, error=%d",
            m_runtime->m_error.load());
        return false;
    }
    return true;
}

int32_t SplitViewerCoreGatewayClient::init(const SplitViewerCoreGatewayConfig& config,
    const NetInterfaceClientCallbacks& callbacks)
{
    if (m_runtime != nullptr)
    {
        return NI_INVALID_STATE;
    }
    if (!config.isValid() || callbacks.structSize != sizeof(callbacks) || callbacks.version != 1 ||
        callbacks.ready == nullptr || callbacks.result == nullptr || callbacks.frame == nullptr || callbacks.closed == nullptr)
    {
        return NI_INVALID_ARGUMENT;
    }
    try
    {
#if defined(SPLITVIEWER_IN_PROCESS_GATEWAY)
        const int32_t prepared = config.m_prepareHost(config.m_hostContext);
        if (prepared != NI_OK)
        {
            return prepared;
        }
#endif
        m_runtime = new SplitViewerCoreGatewayRuntime(config, callbacks);
        return NI_OK;
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

int32_t SplitViewerCoreGatewayClient::poll()
{
    return m_runtime == nullptr ? NI_INVALID_STATE : m_runtime->poll();
}

int32_t SplitViewerCoreGatewayClient::begin(uint32_t operation, uint32_t timeoutMs, uint64_t& request)
{
    request = 0;
    if (m_runtime == nullptr || !m_runtime->state().m_ready)
    {
        return NI_INVALID_STATE;
    }
    return NetSender::instance().beginRequest(m_runtime->m_handle, m_runtime->m_config.m_productId,
        operation, timeoutMs, request);
}

int32_t SplitViewerCoreGatewayClient::post(uint64_t request, const uint8_t* bytes, uint32_t size)
{
    return m_runtime == nullptr || m_runtime->m_closing || m_runtime->m_stopped || m_runtime->m_handle == nullptr ?
        NI_INVALID_STATE : NetSender::instance().postRequest(m_runtime->m_handle, request, bytes, size);
}

int32_t SplitViewerCoreGatewayClient::cancel(uint64_t request)
{
    return m_runtime == nullptr || m_runtime->m_handle == nullptr ? NI_INVALID_STATE :
        NetSender::instance().cancelRequest(m_runtime->m_handle, request);
}

void SplitViewerCoreGatewayClient::close(int32_t reason)
{
    if (m_runtime != nullptr && !m_runtime->m_closing)
    {
        m_runtime->m_closing = true;
        m_runtime->m_closeReason = reason;
    }
}

bool SplitViewerCoreGatewayClient::uninit()
{
    if (m_runtime == nullptr)
    {
        return true;
    }
    if (!m_runtime->m_stopped)
    {
        return false;
    }
    const int32_t released = m_runtime->m_handle ? NetSender::instance().destroyClient(m_runtime->m_handle) : NI_OK;
    if (released != NI_OK)
    {
        m_runtime->m_error.store(released);
        return false;
    }
#if !defined(SPLITVIEWER_IN_PROCESS_GATEWAY)
    const int32_t detached = m_runtime->releaseRegistration();
    if (detached != NI_OK)
    {
        m_runtime->m_error.store(detached);
        return false;
    }
#endif
    // 客户端销毁后，仍需由原执行者推进 Guard 启动辅助进程和接收器的回收。
    const int32_t control = NetSender::instance().pollGatewayControl();
    if (control != NI_OK)
    {
        if (control != NI_READY)
        {
            m_runtime->m_error.store(control);
        }
        return false;
    }
    delete m_runtime;
    m_runtime = nullptr;
    return true;
}

SplitViewerCoreGatewayState SplitViewerCoreGatewayClient::state() const
{
    return m_runtime == nullptr ? SplitViewerCoreGatewayState() : m_runtime->state();
}
