#include "SplitViewerForeignWindowIdentity.h"
#include <QtCore/QCoreApplication>
#ifdef Q_OS_WIN
#include "SplitViewerNativeMouseManager.h"
#include <windows.h>
#endif

SplitViewerForeignWindowIdentity::SplitViewerForeignWindowIdentity(quintptr window, QObject* parent) :
QObject(parent),
m_inputToken(0),
m_window(window),
m_process(0),
m_processId(0),
m_threadId(0),
m_cookieName(QStringLiteral("SplitViewer.Identity.%1.%2").arg(QCoreApplication::applicationPid()).arg(reinterpret_cast<quintptr>(this)))
{
#ifdef Q_OS_WIN
    const HWND hwnd = reinterpret_cast<HWND>(window);
    DWORD pid = 0;
    m_threadId = GetWindowThreadProcessId(hwnd, &pid);
    m_processId = pid;
    if (m_threadId && pid)
    {
        m_process = reinterpret_cast<quintptr>(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
        if (m_process && !SetPropW(hwnd, reinterpret_cast<LPCWSTR>(m_cookieName.utf16()), reinterpret_cast<HANDLE>(this)))
        {
            CloseHandle(reinterpret_cast<HANDLE>(m_process));
            m_process = 0;
        }
    }
#endif
}

SplitViewerForeignWindowIdentity::~SplitViewerForeignWindowIdentity()
{
#ifdef Q_OS_WIN
    const HWND hwnd = reinterpret_cast<HWND>(m_window);
    unregisterInput();
    const LPCWSTR name = reinterpret_cast<LPCWSTR>(m_cookieName.utf16());
    if (GetPropW(hwnd, name) == reinterpret_cast<HANDLE>(this))
    {
        RemovePropW(hwnd, name);
    }
    if (m_process)
    {
        CloseHandle(reinterpret_cast<HANDLE>(m_process));
    }
#endif
}

#ifdef Q_OS_WIN
bool SplitViewerForeignWindowIdentity::registerInput()
{
    SplitViewerNativeMouseManager& manager = SplitViewerNativeMouseManager::instance();
    m_inputToken = ++manager.m_nextWindowToken;
    return m_inputToken && matches(m_window) && SetPropW(reinterpret_cast<HWND>(m_window),
        manager.m_windowProperty.c_str(), reinterpret_cast<HANDLE>(m_inputToken));
}

void SplitViewerForeignWindowIdentity::unregisterInput()
{
    const HWND window = reinterpret_cast<HWND>(m_window);
    const wchar_t* name = SplitViewerNativeMouseManager::instance().m_windowProperty.c_str();
    if (m_inputToken && GetPropW(window, name) == reinterpret_cast<HANDLE>(m_inputToken))
    {
        RemovePropW(window, name);
    }
    m_inputToken = 0;
}
#endif

bool SplitViewerForeignWindowIdentity::matches(quintptr window) const
{
#ifdef Q_OS_WIN
    const HWND hwnd = reinterpret_cast<HWND>(window);
    DWORD pid = 0;
    return window == m_window && m_process &&
        WaitForSingleObject(reinterpret_cast<HANDLE>(m_process), 0) == WAIT_TIMEOUT &&
        GetWindowThreadProcessId(hwnd, &pid) == m_threadId && pid == m_processId &&
        GetPropW(hwnd, reinterpret_cast<LPCWSTR>(m_cookieName.utf16())) == reinterpret_cast<HANDLE>(const_cast<SplitViewerForeignWindowIdentity*>(this));
#else
    return window && window == m_window;
#endif
}

quintptr SplitViewerForeignWindowIdentity::windowId() const
{
    return matches(m_window) ? m_window : 0;
}

quintptr SplitViewerForeignWindowIdentity::capturedWindowId() const
{
    return m_window;
}