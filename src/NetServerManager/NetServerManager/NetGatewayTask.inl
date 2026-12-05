template<class Runtime>
void NetGatewayTask::runListener(Runtime& runtime, int32_t status, uint32_t port)
{
    if (status != NI_OK || port == 0 || port >= kStarting)
    {
        m_state.store(status < 0 ? status : NI_INVALID_STATE);
        return;
    }
    int32_t expected = kStarting;
    if (!m_state.compare_exchange_strong(expected, static_cast<int32_t>(port)))
    {
        // 启动期间已收到停止请求，不能重新发布端口。
        return;
    }
    try
    {
        while (m_state.load() > 0)
        {
            m_execution.begin();
            if (!runtime.poll())
            {
                // 正常停止和运输失败只接受最先发生的转换。
                expected = static_cast<int32_t>(port);
                m_state.compare_exchange_strong(expected, NI_INVALID_STATE);
                return;
            }
            if (m_state.load() > 0)
            {
                const int32_t waited = waitForWork();
                if (waited < 0)
                {
                    m_state.store(waited);
                    return;
                }
            }
        }
    }
    catch (...)
    {
        // 先撤回已发布端口，再由调用方关闭可能需要异步收尾的运输及缓存。
        m_state.store(NI_INVALID_STATE);
    }
}