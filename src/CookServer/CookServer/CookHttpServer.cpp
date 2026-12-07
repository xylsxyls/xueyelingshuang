#include "CookHttpServer.h"
#include "CookMediaTickets.h"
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
        arguments[2].find_first_not_of("0123456789") != std::string::npos || !g_config.init()) return 1;
    const uint64_t parentValue = std::strtoull(arguments[2].c_str(), nullptr, 10);
    if (!parentValue || parentValue > UINT32_MAX) return 1;
    const uint32_t parent = static_cast<uint32_t>(parentValue);
#ifdef _WIN32
    m_owner = OpenProcess(SYNCHRONIZE, FALSE, parent);
    if (!m_owner) return 1;
#endif
    g_config.m_resourceRootPath = CSystem::canonicalPathUtf8(arguments[3], true);
    const std::string directory = CSystem::canonicalPathUtf8(arguments[1], true);
    if (g_config.m_resourceRootPath.empty() || directory.empty() ||
        (directory.compare(0, g_config.m_resourceRootPath.size() + 1, g_config.m_resourceRootPath + "/") != 0 &&
         directory.compare(0, g_config.m_resourceRootPath.size() + 1, g_config.m_resourceRootPath + "\\") != 0)) return 1;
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
    if (!CookVoiceService::instance().start() || !CookVoiceProcessManager::instance().startChild(static_cast<int32_t>(parent), channel)) return 1;
    m_ownsVoiceReceive = true;
    m_authority.reset(new CookMediaLease(channel));
    if (!m_runtime.start(arguments[1], m_authority.get())) return 1;
    for (int32_t attempt = 0; attempt < 5000 && !m_runtime.m_port.load() && !m_runtime.m_done.load(); ++attempt)
        CSystem::Sleep(1);
    if (!m_runtime.m_port.load())
    {
        return 1;
    }
    const std::string ready = CSystem::joinPath(arguments[1], "ready");
    intptr_t file = CSystem::openFileHandle(ready.c_str(), 2);
    if (file == -1) return 1;
    // v1两字节：协议版本和本代次是否已安装当前授权核验器；不构成授权证明
    const uint8_t readyState[2] = {1, static_cast<uint8_t>(m_runtime.m_authority != nullptr ? 1 : 0)};
    CookMediaTickets::init(directory, m_runtime.m_authority != nullptr);
    const bool readyWritten = CSystem::writeFileHandle(file, 0, readyState, sizeof(readyState));
    CSystem::closeFileHandle(&file);
    if (!readyWritten) return 1;
    uint32_t ticks = 0;
    for (;;)
    {
        if (m_runtime.m_done.load()) break;
        CookVoiceProcessManager::instance().poll();
        if (++ticks >= 100)
        {
            ticks = 0;
            if (CSystem::fileExists(CStringManager::Utf8ToUnicode(CSystem::joinPath(arguments[1], "stop")))) break;
#ifdef _WIN32
            if (WaitForSingleObject(static_cast<HANDLE>(m_owner), 0) != WAIT_TIMEOUT) break;
#else
            if (CSystem::processDefinitelyExited(parent)) break;
#endif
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