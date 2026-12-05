#include "NetTestProcessStartTest.h"
#ifdef _WIN32
#include <windows.h>
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

// 单独编译实际测试启动器；替换仅存在本测试翻译单元，不向任何生产工程加入开关。
#define NetTestProcess NetFaultLaunchProcess
#define AssignProcessToJobObject NetTestProcessStartTest::assign
#define ResumeThread NetTestProcessStartTest::resume
#define TerminateProcess NetTestProcessStartTest::terminate
#include "NetTestProcess.cpp"
#undef TerminateProcess
#undef ResumeThread
#undef AssignProcessToJobObject
#undef NetTestProcess

bool NetTestProcessStartTest::m_resumeFailure = false;
bool NetTestProcessStartTest::m_terminateFailure = false;
uint32_t NetTestProcessStartTest::m_terminateCalls = 0;
void* NetTestProcessStartTest::m_observation = nullptr;

int32_t NetTestProcessStartTest::assign(void* job, void* process)
{
    HANDLE observed = nullptr;
    if (!DuplicateHandle(GetCurrentProcess(), process, GetCurrentProcess(), &observed,
        SYNCHRONIZE | PROCESS_TERMINATE, FALSE, 0))
    {
        return FALSE;
    }
    m_observation = observed;
    return m_resumeFailure ? AssignProcessToJobObject(job, process) : FALSE;
}

uint32_t NetTestProcessStartTest::resume(void* thread)
{
    (void)thread;
    return UINT32_MAX;
}

int32_t NetTestProcessStartTest::terminate(void* process, uint32_t code)
{
    ++m_terminateCalls;
    if (m_terminateFailure)
    {
        m_terminateFailure = false;
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    return TerminateProcess(process, code);
}

bool NetTestProcessStartTest::run(const std::string& executable, const std::string& output)
{
    bool all = true;
    for (uint32_t scenario = 0; scenario < 6; ++scenario)
    {
        const uint32_t path = scenario < 4 ? scenario : (scenario == 4 ? 1 : 3);
        m_resumeFailure = path >= 2;
        m_terminateFailure = (path & 1) != 0;
        m_terminateCalls = 0;
        bool valid = false;
        {
            NetFaultLaunchProcess child;
            const bool started = child.start(executable, { "--test-process-probe", "wait" },
                output + "/907-launch-" + std::to_string(scenario) + ".log");
            int32_t code = 0;
            const int32_t before = child.poll(code);
            valid = !started && child.pid() != 0 && m_observation != nullptr &&
                before == ((path & 1) != 0 ? 0 : 1);
            if (scenario < 4)
            {
                valid = child.terminate() && child.poll(code) == 1 && code == 125 &&
                    child.terminate() && valid;
            }
            else
            {
                // 让析构的首次终止再次失败；无作业路径须重试，已绑定路径通过原作业终止后代并核对退出。
                m_terminateFailure = true;
            }
        }
        // 独立句柄核对真正退出；反例运行也会清理，不能因被测实现丢失句柄遗留挂起进程。
        m_terminateFailure = false;
        const bool exited = m_observation != nullptr &&
            WaitForSingleObject(m_observation, scenario < 4 ? 0 : 5000) == WAIT_OBJECT_0;
        if (scenario >= 4)
        {
            valid = valid && m_terminateCalls == (scenario == 4 ? 3U : 2U);
        }
        if (m_observation != nullptr)
        {
            while (WaitForSingleObject(m_observation, 0) != WAIT_OBJECT_0)
            {
                // 负对照可能丢掉被测拥有者；仅用独立原句柄重试直到确认回收。
                TerminateProcess(m_observation, 125);
                WaitForSingleObject(m_observation, 5000);
            }
            CloseHandle(m_observation);
            m_observation = nullptr;
        }
        if (!valid || !exited)
        {
            std::fprintf(stderr, "launch ownership scenario=%u valid=%u exited=%u\n",
                scenario, valid ? 1U : 0U, exited ? 1U : 0U);
            all = false;
        }
    }
    return all;
}
#endif