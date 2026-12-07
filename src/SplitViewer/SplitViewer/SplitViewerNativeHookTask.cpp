#include "SplitViewerNativeHookTask.h"
#ifdef Q_OS_WIN
#include "SplitViewerNativeMouseHelper.h"
#include "LogManager/LogManagerAPI.h"

SplitViewerNativeHookTask::SplitViewerNativeHookTask(uint32_t pollMs, uint32_t steps) :
m_exit(false), m_pollMs(pollMs), m_steps(steps)
{
}

void SplitViewerNativeHookTask::stopTask()
{
    m_exit.store(true);
}

void SplitViewerNativeHookTask::doTask()
{
    HHOOK hook = SetWindowsHookExW(WH_MOUSE_LL, SplitViewerNativeMouseHelper::mouseHook,
        GetModuleHandleW(nullptr), 0);
    if (hook == nullptr)
    {
        LOGERROR("Native mouse hook installation failed; error=%lu", GetLastError());
        return;
    }
    try
    {
        while (!m_exit.load())
        {
            MSG message;
            uint32_t consumed = 0;
            // 限制一轮消息，持续移动也必须观察停止，不执行任何Qt界面操作。
            while (consumed++ < m_steps && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            {
                if (message.message == WM_QUIT)
                {
                    m_exit.store(true);
                    break;
                }
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            SplitViewerNativeMouseHelper::expireClicks();
            if (MsgWaitForMultipleObjectsEx(0, nullptr, m_pollMs, QS_ALLINPUT, MWMO_INPUTAVAILABLE) == WAIT_FAILED)
            {
                LOGERROR("Native mouse hook wait failed; error=%lu", GetLastError());
                break;
            }
        }
    }
    catch (...)
    {
        LOGERROR("Native mouse hook task failed");
    }
    if (!UnhookWindowsHookEx(hook))
    {
        LOGERROR("Native mouse hook removal failed; error=%lu", GetLastError());
    }
}
#endif