template<class Wait> void NetSenderLinkOrderCase::until(Wait ready, const char* message, uint32_t timeoutMs)
{
    const uint64_t start = NetInterface::monotonicMilliseconds();
    for (;;)
    {
        check(NetInterface::monotonicMilliseconds() - start < timeoutMs, message);
        const bool completed = ready();
        check(NetInterface::monotonicMilliseconds() - start < timeoutMs, message);
        if (completed) { return; }
        CSystem::Sleep(1);
    }
}