template<class Observe, class Clock, class Sleep>
int32_t NetTestProcess::waitObserved(uint32_t timeoutMs, Observe observe, Clock clock, Sleep sleep)
{
    if (timeoutMs == 0)
    {
        return observe();
    }
    const uint64_t deadline = clock() + timeoutMs;
    for (;;)
    {
        if (clock() >= deadline)
        {
            return 0;
        }
        const int32_t state = observe();
        if (clock() >= deadline)
        {
            return 0;
        }
        if (state != 0)
        {
            return state;
        }
        sleep();
    }
}