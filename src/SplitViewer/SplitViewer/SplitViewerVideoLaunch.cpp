#include "SplitViewerVideoLaunch.h"
#include "LogManager/LogManagerAPI.h"
#include <QtCore/QFileInfo>
#include <vector>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

SplitViewerVideoLaunch::SplitViewerVideoLaunch(const QString& program, const QString& path) :
m_program(program),
m_path(path),
m_processToken(0),
m_processId(0),
m_cancelled(false)
{
}

SplitViewerVideoLaunch::~SplitViewerVideoLaunch()
{
#ifdef Q_OS_WIN
    if (m_processToken)
    {
        const HANDLE process = reinterpret_cast<HANDLE>(m_processToken);
        if (WaitForSingleObject(process, 0) == WAIT_TIMEOUT && !TerminateProcess(process, 0))
        {
            LOGERROR("Unclaimed video launch could not be cancelled; pid=%lld error=%lu", m_processId, GetLastError());
        }
        CloseHandle(process);
    }
#endif
}

bool SplitViewerVideoLaunch::start(const std::atomic<bool>& exit)
{
    if (exit.load() || m_cancelled.load() || m_processToken)
    {
        return false;
    }
#ifdef Q_OS_WIN
    const std::wstring program = m_program.toStdWString();
    const std::wstring directory = QFileInfo(m_program).absolutePath().toStdWString();
    const std::wstring command = L"\"" + program + L"\" \"" + m_path.toStdWString() + L"\"";
    std::vector<wchar_t> buffer(command.begin(), command.end());
    buffer.push_back(L'\0');
    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process = {};
    if (!CreateProcessW(program.c_str(), buffer.data(), nullptr, nullptr, FALSE, CREATE_UNICODE_ENVIRONMENT,
        nullptr, directory.c_str(), &startup, &process))
    {
        return false;
    }
    CloseHandle(process.hThread);
    m_processToken = reinterpret_cast<quintptr>(process.hProcess);
    m_processId = process.dwProcessId;
    return !exit.load() && !m_cancelled.load();
#else
    return false;
#endif
}

void SplitViewerVideoLaunch::cancel()
{
    m_cancelled.store(true);
}

void SplitViewerVideoLaunch::transfer(SplitViewerVideoRequest& request)
{
    request.m_processToken = m_processToken;
    request.m_processId = m_processId;
    m_processToken = 0;
}