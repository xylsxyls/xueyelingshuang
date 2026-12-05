#include "CSystem/CSystemAPI.h"
#include <stdexcept>

template<class Wait, class Terminate, class Close>
bool NetClientBridgeTest::stopOwnedProcessCalls(uint64_t& monitor, Wait wait, Terminate terminate, Close close)
{
    if (monitor == 0) { return true; }
    int status = wait(0);
    if (status == 0) { status = wait(terminate() ? 5000U : 0U); }
    if (status != 1) { return false; }
    close();
    return monitor == 0;
}

template<class Check, class Clock, class Wait>
void NetClientBridgeTest::waitUntilClock(Check check, Clock clock, Wait wait, uint64_t deadline, const char* message)
{
    for (;;)
    {
        if (clock() >= deadline)
        {
            throw std::runtime_error(message);
        }
        const bool complete = check();
        if (clock() >= deadline)
        {
            throw std::runtime_error(message);
        }
        if (complete)
        {
            return;
        }
        wait();
    }
}

template<class Check>
void NetClientBridgeTest::waitUntil(Check check, const char* message)
{
    /** 取得当前单调毫秒
    @return 同一进程的单调毫秒
    */
    const auto clock = []() { return CSystem::monotonicMilliseconds(); };
    /** 两次操作之间让出执行线程一毫秒
    */
    const auto wait = []() { CSystem::Sleep(1); };
    waitUntilClock(check, clock, wait, clock() + UINT64_C(8000), message);
}