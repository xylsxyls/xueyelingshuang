#include "CookHttpServer.h"
#include "CookMediaTickets.h"
#include "CookProcessMemory.h"
#include "CookVoiceProcessManager.h"
#include "CookVoiceService.h"
#include "CookServerHelper.h"
#include "Config.h"
#include "CDump/CDumpAPI.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <cstdlib>
#include <iostream>
#ifdef _WIN32
#include <windows.h>
#endif

// Publish only complete diagnostics inside the same private directory as the ready handshake.
static int32_t MediaStartupFailure(const std::string& directory, const std::string& reason)
{
    LOGERROR("Cook media HTTP startup failed: %s", reason.c_str());
    const std::string target = CSystem::joinPath(directory, "startup-error");
    const std::string temporary = target + ".part";
    intptr_t file = CSystem::openFileHandle(temporary.c_str(), 2);
    if (file != -1)
    {
        const bool written = CSystem::writeFileHandle(file, 0, reinterpret_cast<const uint8_t*>(reason.data()),
            static_cast<uint32_t>(reason.size()));
        if (CSystem::closeFileHandle(&file) && written)
            CSystem::publishFileUtf8(temporary.c_str(), target.c_str());
    }
    return 1;
}

CookHttpServer::CookHttpServer() :
m_owner(nullptr), m_ownsVoiceReceive(false)
{
}

CookHttpServer::~CookHttpServer()
{
    stop();
}

void CookHttpServer::stop()
{
    m_runtime.stop();
    m_authority.reset();
    if (m_ownsVoiceReceive)
    {
        CookVoiceProcessManager::instance().shutdown(true);
        m_ownsVoiceReceive = false;
    }
    CookVoiceService::instance().shutdown();
    CookMediaTickets::uninit();
#ifdef _WIN32
    if (m_owner)
    {
        CloseHandle(static_cast<HANDLE>(m_owner));
        m_owner = nullptr;
    }
#endif
}

int32_t CookHttpServer::run(const std::vector<std::string>& arguments)
{
    if (arguments.empty() || arguments[0] != "--video-http-child") return -1;
    if (arguments.size() != 4 || arguments[2].empty() || arguments[2].size() > 10 ||
        arguments[2].find_first_not_of("0123456789") != std::string::npos || !g_config.init()) return 2;
    const uint64_t parentValue = std::strtoull(arguments[2].c_str(), nullptr, 10);
    if (!parentValue || parentValue > UINT32_MAX) return 2;
    const uint32_t parent = static_cast<uint32_t>(parentValue);
#ifdef _WIN32
    m_owner = OpenProcess(SYNCHRONIZE, FALSE, parent);
    if (!m_owner) return 3;
#endif
    g_config.m_resourceRootPath = CSystem::canonicalPathUtf8(arguments[3], true);
    const std::string directory = CSystem::canonicalPathUtf8(arguments[1], true);
    if (g_config.m_resourceRootPath.empty() || directory.empty() ||
        (directory.compare(0, g_config.m_resourceRootPath.size() + 1, g_config.m_resourceRootPath + "/") != 0 &&
         directory.compare(0, g_config.m_resourceRootPath.size() + 1, g_config.m_resourceRootPath + "\\") != 0)) return 4;
    CookMediaTickets::init(directory);
    const std::string channel = directory.substr(directory.find_last_of("/\\") + 1);
    LogManagerConfig logConfig;
    logConfig.m_path = CStringManager::Utf8ToAnsi(CookServerHelper::textToJsonUtf8(g_config.m_logPath));
    logConfig.m_maxFileBytes = g_config.m_logMaxFileBytes;
    logConfig.m_maxFileCount = g_config.m_logMaxFileCount;
    logConfig.m_outputConsole = false;
    logConfig.m_archiveOldLog = g_config.m_logArchiveOldLog;
    LogManager::instance().init(logConfig);
    // 音频字节只能由HTTP读取；控制回应禁止base64回传CookServer。
    g_config.m_voiceInlineAudioMaxBytes = 0;
    std::string error;
    if (!CookProcessMemory::configure(error)) return MediaStartupFailure(directory, error);
    LOGINFO("Cook media startup: initializing voice service and IPC");
    if (!CookVoiceService::instance().start()) return MediaStartupFailure(directory, "cannot start voice service");
    if (!CookVoiceProcessManager::instance().startChild(static_cast<int32_t>(parent), channel, error))
        return MediaStartupFailure(directory, error);
    m_ownsVoiceReceive = true;
    m_authority.reset(new CookMediaLease(channel));
    LOGINFO("Cook media startup: initializing HTTP listener host=%s port=%u", g_config.m_videoHttpListenHost.c_str(),
        static_cast<unsigned>(g_config.m_videoHttpPort));
    if (!m_runtime.start(directory, m_authority.get())) return MediaStartupFailure(directory, "cannot submit HTTP network task");
    const std::wstring stopPath = CStringManager::Utf8ToUnicode(CSystem::joinPath(directory, "stop"));
    const auto ownerStopped = [&]() -> bool
    {
#ifdef _WIN32
        return WaitForSingleObject(static_cast<HANDLE>(m_owner), 0) != WAIT_TIMEOUT || CSystem::fileExists(stopPath);
#else
        return CSystem::processDefinitelyExited(parent) || CSystem::fileExists(stopPath);
#endif
    };
    while (!m_runtime.m_port.load() && !m_runtime.m_done.load())
    {
        if (ownerStopped()) return 1;
        CSystem::Sleep(20);
    }
    if (m_runtime.m_done.load())
        return MediaStartupFailure(directory, m_runtime.m_startError.empty() ? "HTTP network task stopped during startup" : m_runtime.m_startError);
    const std::string ready = CSystem::joinPath(arguments[1], "ready");
    const std::string readyPart = ready + ".part";
    uint32_t fileError = 0;
    intptr_t file = CSystem::openFileHandle(readyPart.c_str(), 2, &fileError);
    if (file == -1) return MediaStartupFailure(directory, "cannot create ready file: OS error " + std::to_string(fileError));
    // v1两字节：协议版本和本代次是否已安装当前授权核验器；不构成授权证明
    const uint8_t readyState[2] = {1, static_cast<uint8_t>(m_runtime.m_authority != nullptr ? 1 : 0)};
    CookMediaTickets::init(directory, m_runtime.m_authority != nullptr);
    const bool readyWritten = CSystem::writeFileHandle(file, 0, readyState, sizeof(readyState), &fileError);
    uint32_t closeError = 0;
    const bool closed = CSystem::closeFileHandle(&file, &closeError);
    if (!readyWritten || !closed)
        return MediaStartupFailure(directory, "cannot publish ready file: OS error " + std::to_string(readyWritten ? closeError : fileError));
    if (!CSystem::publishFileUtf8(readyPart.c_str(), ready.c_str(), false, &fileError))
        return MediaStartupFailure(directory, "cannot install ready file: OS error " + std::to_string(fileError));
    uint32_t ticks = 0;
    for (;;)
    {
        if (m_runtime.m_done.load()) break;
        CookVoiceProcessManager::instance().poll();
        if (++ticks >= 100)
        {
            ticks = 0;
            if (ownerStopped()) break;
            CookMediaTickets::collectExpired();
        }
        CSystem::sleepPrecise(1);
    }
    const bool failed = m_runtime.m_failed.load();
    stop();
    LogManager::instance().uninitAll();
    return failed ? 1 : 0;
}

/** 独立媒体进程入口，仅接受CookServer提供的父进程与私有通道参数
@param [in] argc 操作系统参数数量
@param [in] argv 操作系统参数，Windows下由CSystem重新取得Unicode原文
@return 正常停止为0，缺少父进程或初始化失败为非0
*/
int32_t main(int32_t argc, char** argv)
{
    static bool s_declareDumpFile = CDump::declareDumpFile();
    (void)s_declareDumpFile;
    std::vector<std::string> arguments;
    if (!CSystem::commandArguments(argc, argv, arguments))
    {
        return 1;
    }
    CookHttpServer server;
    const int32_t result = server.run(arguments);
    if (result < 0)
    {
        std::cerr << "CookHttpServer must be started by CookServer with its private media channel" << std::endl;
        return 1;
    }
    return result < 0 ? 1 : result;
}
