#include "NetServerLifetimeHost.h"
#include "../../NetServerManager/NetServerManager/NetServerManager.h"
#include "CStringManager/CStringManagerAPI.h"
#include <cstdio>
#include <cerrno>
#ifdef _WIN32
#include <windows.h>
#endif

// 隔离进程内已安装的目标路径和本次排他创建的暂存路径。
static std::wstring g_winner;
static std::wstring g_ownedTemporary;
// 用例先模拟一次安装竞争，随后仅拒绝删除已记录的暂存文件。
static bool g_beforeWinner = false;
static bool g_deleteFailed = false;

bool NetServerIdentityTestSystem::fileExists(const std::wstring& path)
{
    if (g_beforeWinner && path == g_winner)
    {
        g_beforeWinner = false;
        return false;
    }
    return CSystem::fileExists(path);
}

bool NetServerIdentityTestSystem::installFileIfAbsent(const std::wstring& source, const std::wstring& destination)
{
    if (!g_winner.empty() && destination == g_winner)
    {
        g_ownedTemporary = source;
    }
    return CSystem::installFileIfAbsent(source, destination);
}

bool NetServerIdentityTestSystem::deleteFile(const std::wstring& path, uint32_t* error)
{
    if (!g_ownedTemporary.empty() && path == g_ownedTemporary)
    {
        g_deleteFailed = true;
        if (error)
        {
#ifdef _WIN32
            *error = ERROR_ACCESS_DENIED;
#else
            *error = EACCES;
#endif
        }
        return false;
    }
    return CSystem::deleteFile(path, error);
}

#define CSystem NetServerIdentityTestSystem
#include "../../NetServerManager/NetServerManager/NetGatewayIdentity.cpp"
#undef CSystem

bool NetServerLifetimeSystem::verifyIdentityCleanup(const std::vector<std::string>& args, const std::string& directory)
{
    const std::string canonical = CSystem::canonicalPathUtf8(directory, true, true);
    if (canonical.empty())
    {
        return false;
    }
    const std::wstring finalPath = CStringManager::Utf8ToUnicode(NetGatewayIdentity::dataPath(canonical, "identity.dat"));
    NetGatewayIdentity winner;
    if (!CSystem::fileExists(finalPath) || winner.loadOrCreate(canonical) != NI_OK)
    {
        return false;
    }
    g_winner = finalPath;
    g_beforeWinner = true;
    NetServerManager& manager = NetServerManager::instance();
    const int status = manager.init(args);
    const bool released = manager.uninit();
    const bool residual = g_deleteFailed && CSystem::fileExists(g_ownedTemporary);
    if (residual)
    {
        const std::wstring leaf = g_ownedTemporary.substr(g_ownedTemporary.rfind(L'/') + 1);
        std::printf("FIXTURE_OWNED_TEMPORARY=%s\n", CStringManager::UnicodeToUtf8(leaf).c_str());
    }
    const bool cleaned = !g_ownedTemporary.empty() && CSystem::deleteFile(g_ownedTemporary);
    g_winner.clear();
    g_ownedTemporary.clear();
    NetGatewayIdentity recovered;
    const bool preserved = recovered.loadOrCreate(canonical) == NI_OK && recovered.m_name == winner.m_name &&
        recovered.m_certificate == winner.m_certificate;
    std::printf("IDENTITY_CLEANUP init=%d removed=%d preserved=%d\n", status, cleaned, preserved);
    return status == 1 && released && residual && cleaned && preserved;
}