#pragma once
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

inline std::string SenderTestTempDirectory()
{
#ifdef _WIN32
    const DWORD capacity = GetTempPathW(0, nullptr);
    if (capacity == 0)
    {
        return std::string();
    }
    std::vector<wchar_t> path(capacity);
    const DWORD length = GetTempPathW(capacity, path.data());
    if (length == 0 || length >= capacity)
    {
        return std::string();
    }
    return CStringManager::UnicodeToUtf8(std::wstring(path.data(), length));
#else
    const std::string directory = CSystem::GetSystemTempPath();
    if (!directory.empty() && directory[0] == '/')
    {
        return directory;
    }
    const std::string absolute = CSystem::canonicalPathUtf8(directory, true, true);
    return absolute.empty() || absolute.back() == '/' ? absolute : absolute + "/";
#endif
}