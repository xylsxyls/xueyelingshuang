#include "CookApiService.h"
#include "CookCatalog.h"
#include "CookResourcePaths.h"
#include "CookDependencyService.h"
#include "CookBusinessHttpServer.h"
#include "CookStorageService.h"
#include "CookVoiceService.h"
#include "CookVoiceProcessManager.h"
#include "CookGatewayHost.h"
#include "CookVideoHttp.h"
#include "CookMediaTickets.h"
#include "CookProcessMemory.h"
#include "CookVideoOptimization.h"
#include "CookServerHelper.h"
#include "Config.h"
#include "CDump/CDumpAPI.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <stdint.h>
#include <atomic>
#include <csignal>
#include <iostream>
#include <chrono>
#ifdef _WIN32
#include <windows.h>
#endif

// 服务退出标记，由系统信号回调写入，主线程循环读取。
static std::atomic<bool> s_stopRequested(false);

/** 接收控制台停止信号，通知主循环退出
@param [in] signalValue 操作系统传入的信号值，当前不区分具体信号
*/
static void OnSignal(int32_t signalValue)
{
	(void)signalValue;
	s_stopRequested.store(true);
}

#ifdef _WIN32
// 生命周期为整个进程；不在仍有控制回调等待时关闭句柄
static HANDLE s_shutdownFinished = nullptr;

/** Windows控制台关闭请求只置停止标记，并给生命周期所有者有限收尾窗口
@param [in] control Windows控制事件
@return 是否由本程序处理
*/
static BOOL WINAPI OnConsoleControl(DWORD control)
{
    if (control != CTRL_C_EVENT && control != CTRL_BREAK_EVENT && control != CTRL_CLOSE_EVENT &&
        control != CTRL_LOGOFF_EVENT && control != CTRL_SHUTDOWN_EVENT)
    {
        return FALSE;
    }
    s_stopRequested.store(true);
    if (control != CTRL_C_EVENT && control != CTRL_BREAK_EVENT && s_shutdownFinished != nullptr)
    {
        WaitForSingleObject(s_shutdownFinished, 4500);
    }
    return TRUE;
}
#endif

/** 判断服务是否已经收到退出请求
@return 返回true表示需要退出主循环
*/
static bool IsStopRequested()
{
	return s_stopRequested.load();
}

/** CookServer控制台程序入口
@return 返回0表示正常退出，返回非0表示启动失败
*/
int32_t main(int32_t argc, char** argv)
{
    CookGatewayConfiguration gatewayConfiguration;
    std::vector<std::string> arguments;
    std::string optionMessage;
    if (!CSystem::commandArguments(argc, argv, arguments)) return 1;
    if (!arguments.empty() && arguments.front() == "--reconcile-redis")
        return CookStorageService::instance().reconcileRedis(arguments);
    static bool s_declareDumpFile = CDump::declareDumpFile();
    if (!CookGatewayHost::parse(arguments, gatewayConfiguration, optionMessage))
    {
        std::cerr << "CookServer options: " << optionMessage << std::endl;
        return 1;
    }

	if (!Config::instance().init())
	{
		std::cerr << "CookServer config init failed." << std::endl;
		return 1;
	}

	LogManagerConfig logConfig;
	logConfig.m_fileId = 0;
	logConfig.m_path = g_config.m_logPath;
#ifdef _WIN32
    // LogManager沿用Windows窄路径；配置中的UTF8必须在调用边界转为系统编码。
    const std::string logPathUtf8 = CookServerHelper::textToJsonUtf8(g_config.m_logPath);
    logConfig.m_path = CStringManager::Utf8ToAnsi(logPathUtf8);
    if (CStringManager::AnsiToUtf8(logConfig.m_path) != logPathUtf8)
    {
        std::cerr << "CookServer log path cannot be represented in the Windows system encoding." << std::endl;
        Config::instance().uninit();
        return 1;
    }
#endif
	logConfig.m_maxFileBytes = g_config.m_logMaxFileBytes;
	logConfig.m_maxFileCount = g_config.m_logMaxFileCount;
	logConfig.m_checkFileSizeInterval = g_config.m_logCheckFileSizeInterval;
	logConfig.m_outputConsole = g_config.m_logOutputConsole;
	logConfig.m_archiveOldLog = g_config.m_logArchiveOldLog;
	LogManager::instance().init(logConfig);
    std::string memoryError;
    if (!CookProcessMemory::configure(memoryError))
    {
        std::cerr << "COOK_START_FAILED memory: " << memoryError << std::endl;
        LOGERROR("Cook startup: %s", memoryError.c_str());
        return 1;
    }

	LOGINFO("CookServer startup begin pid=%d exePath=%s dumpDeclared=%d",
	        static_cast<int32_t>(CSystem::currentProcessPid()),
	        CSystem::GetCurrentExePath().c_str(),
	        s_declareDumpFile ? 1 : 0);
	std::string maxRequestBytesText = CStringManager::toStringInt64(g_config.m_maxRequestBytes);
	LOGINFO("CookServer config publicIp=%s listenHost=%s port=%d apiVersion=%s workerThreads=%d maxRequestBytes=%s",
	        g_config.m_serverPublicIp.c_str(),
	        g_config.m_httpListenHost.c_str(),
	        static_cast<int32_t>(g_config.m_httpPort),
	        g_config.m_apiVersion.c_str(),
	        g_config.m_httpWorkerThreads,
	        maxRequestBytesText.c_str());
	LOGINFO("CookServer voice config provider=%s cacheDirectory=%s audioApiPath=%s commandFormat=%s commandUseShell=%d initialRequiredCount=%d initialPromptGroupCount=%d workerThreads=%d clientConcurrency=%d fetchWaitMs=%d fetchMaxAttempts=%d",
	        g_config.m_voiceTtsProvider.c_str(),
	        g_config.m_voiceCacheDirectoryName.c_str(),
	        g_config.m_voiceAudioApiPath.c_str(),
	        g_config.m_voiceCommandAudioFormat.c_str(),
	        g_config.m_voiceCommandUseShell ? 1 : 0,
	        g_config.m_voiceInitialRequiredCount,
	        g_config.m_voiceInitialPromptGroupCount,
	        g_config.m_voiceWorkerThreadCount,
	        g_config.m_voiceClientConcurrency,
	        g_config.m_voiceFetchWaitMilliseconds,
	        g_config.m_voiceFetchMaxAttempts);
	LOGINFO("CookServer storage config backend=%s mysqlHost=%s mysqlPort=%d mysqlDatabase=%s mysqlPoolSize=%d redisHost=%s redisPort=%d redisDb=%d redisPoolSize=%d syncThreads=%d",
	        g_config.m_storageBackend.c_str(),
	        g_config.m_mysqlHost.c_str(),
	        g_config.m_mysqlPort,
	        g_config.m_mysqlDatabase.c_str(),
	        g_config.m_mysqlPoolSize,
	        g_config.m_redisHost.c_str(),
	        g_config.m_redisPort,
	        g_config.m_redisDbIndex,
	        g_config.m_redisPoolSize,
	        g_config.m_storageSyncThreadCount);
	LOGINFO("CookServer video config resourceDirectory=%s storageDirectory=%s resourceScanIntervalSeconds=%d feedDefaultCount=%d seenExpireDays=%d streamChunkBytes=%s posterEnabled=%d posterApiPath=%s posterMaxWidth=%d posterMaxHeight=%d posterJpegQuality=%d posterTimeoutMs=%d posterApplyRotation=%d",
	        g_config.m_videoResourceDirectoryName.c_str(),
	        g_config.m_videoStorageDirectoryName.c_str(),
	        g_config.m_videoResourceScanIntervalSeconds,
	        g_config.m_videoFeedDefaultCount,
	        g_config.m_videoSeenExpireDays,
	        CStringManager::toStringInt64(g_config.m_videoStreamChunkBytes).c_str(),
	        g_config.m_videoPosterGenerateEnabled ? 1 : 0,
	        g_config.m_videoPosterApiPath.c_str(),
	        g_config.m_videoPosterMaxWidth,
	        g_config.m_videoPosterMaxHeight,
	        g_config.m_videoPosterJpegQuality,
	        g_config.m_videoPosterTimeoutMilliseconds,
	        g_config.m_videoPosterApplyRotation ? 1 : 0);

    std::string resourceMessage;
    if (!CookResourcePaths::prepare(resourceMessage))
    {
        std::cerr << "COOK_START_FAILED resources: " << resourceMessage << std::endl;
        LOGERROR("CookServer resource initialization failed reason=%s", resourceMessage.c_str());
        LogManager::instance().uninitAll();
        Config::instance().uninit();
        return 1;
    }
    LOGINFO("CookServer external resource root=%s", g_config.m_resourceRootPath.c_str());
	if (!CookDependencyService::ensureStartupDependencies())
	{
		LOGFATAL("CookServer dependency startup failed.");
		LogManager::instance().uninitAll();
		Config::instance().uninit();
		return 1;
	}

	if (!CookCatalog::init())
	{
		std::cerr << "COOK_START_FAILED recipe catalog: " << CookResourcePaths::path(g_config.m_recipeResourceDirectoryName) << std::endl;
		LOGFATAL("CookServer recipe catalog init failed.");
		LogManager::instance().uninitAll();
		Config::instance().uninit();
		return 1;
	}
	LOGINFO("CookServer recipe catalog ready recipeCount=%d", static_cast<int32_t>(CookCatalog::recipeCatalog().size()));
	if (!CookStorageService::instance().init())
	{
		std::cerr << "COOK_START_FAILED storage initialization. Check the CookServer log for the MySQL or Redis error." << std::endl;
		LOGFATAL("CookServer storage init failed.");
		CookCatalog::uninit();
		LogManager::instance().uninitAll();
		Config::instance().uninit();
		return 1;
	}

	// 注册控制台退出信号，避免服务进程只能被强杀。
#ifdef _WIN32
    s_shutdownFinished = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (s_shutdownFinished == nullptr || !SetConsoleCtrlHandler(OnConsoleControl, TRUE))
    {
        std::cerr << "COOK_START_FAILED console control handler" << std::endl;
        LOGERROR("CookServer cannot install Windows shutdown control handler");
        LogManager::instance().uninitAll();
        return 1;
    }
#endif
	std::signal(SIGINT, OnSignal);
	std::signal(SIGTERM, OnSignal);
	LOGINFO("CookServer signal handlers registered.");
#ifdef _WIN32
    // Console text selection must not suspend writes while a logging lock is held.
    DWORD consoleMode = 0;
    const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    if (GetConsoleMode(input, &consoleMode))
    {
        SetConsoleMode(input, (consoleMode | ENABLE_EXTENDED_FLAGS) & ~ENABLE_QUICK_EDIT_MODE);
    }
#endif

	CookApiService apiService;
	std::string identityMessage;
	if (!apiService.initialize(identityMessage))
	{
		std::cerr << "COOK_START_FAILED identity: " << identityMessage << std::endl;
		LOGERROR("CookServer identity initialization failed reason=%s", identityMessage.c_str());
		CookStorageService::instance().shutdown();
		CookCatalog::uninit();
		LogManager::instance().uninitAll();
		Config::instance().uninit();
		return 1;
	}
    if (!gatewayConfiguration.m_exportPath.empty())
    {
        std::string json;
        std::string message;
        bool ok = apiService.exportLegacyCredentials(json, message);
        intptr_t output = ok ? CSystem::openFileHandle(gatewayConfiguration.m_exportPath.c_str(), 2) : -1;
        ok = ok && output != -1;
        if (output != -1)
        {
            ok = CSystem::writeFileHandle(output, 0, reinterpret_cast<const uint8_t*>(json.data()), static_cast<uint32_t>(json.size())) &&
                 CSystem::flushFileHandle(output);
            const bool closed = CSystem::closeFileHandle(&output);
            ok = ok && closed;
        }
        NetInterface::wipe(json.empty() ? nullptr : reinterpret_cast<uint8_t*>(&json[0]), static_cast<uint32_t>(json.size()));
        CookStorageService::instance().shutdown();
        CookCatalog::uninit();
        LogManager::instance().uninitAll();
        Config::instance().uninit();
        std::cout << (ok ? "COOK_ACCOUNTS_EXPORTED" : "COOK_EXPORT_FAILED") << std::endl;
        return ok ? 0 : 1;
    }
    CookVideoHttp videoHttp;
    std::string videoHttpMessage;
    if (!videoHttp.start(videoHttpMessage))
    {
        std::cerr << "COOK_START_FAILED media HTTP: " << videoHttpMessage << std::endl;
        LOGERROR("CookServer video HTTP startup failed reason=%s", videoHttpMessage.c_str());
        CookStorageService::instance().shutdown();
        CookCatalog::uninit();
        return 1;
    }
    CookGatewayHost gateway(gatewayConfiguration, apiService);
    if (!CookVideoOptimization::instance().start(&apiService))
    {
        std::cerr << "COOK_START_FAILED video optimization" << std::endl;
        LOGERROR("CookServer video optimization startup failed");
        videoHttp.stop();
        CookStorageService::instance().shutdown();
        return 1;
    }
	CookBusinessHttpServer httpServer(&apiService);
    const bool httpEnabled = !gatewayConfiguration.m_enabled || gatewayConfiguration.m_legacyHttp;
	const bool ownsVoiceReceive = !gatewayConfiguration.m_enabled && CookVoiceProcessManager::instance().remote();
	if (ownsVoiceReceive && !CookProcessMemory::startReceiver(memoryError))
    {
        std::cerr << "COOK_START_FAILED voice receiver: " << memoryError << std::endl;
        CookVideoOptimization::instance().stop();
        videoHttp.stop();
        CookStorageService::instance().shutdown();
        return 1;
    }
	const bool gatewayStarted = !gatewayConfiguration.m_enabled || gateway.start();
	if (!gatewayStarted || (httpEnabled && !httpServer.start()))
	{
		const char* component = gatewayStarted ? "business HTTP listener" : "gateway executor";
		std::cerr << "COOK_START_FAILED " << component << std::endl;
		LOGFATAL("CookServer %s start failed.", component);
        gateway.stop();
		CookVideoOptimization::instance().stop();
		CookStorageService::instance().shutdown();
		CookCatalog::uninit();
		LogManager::instance().uninitAll();
		Config::instance().uninit();
		return 1;
	}

	std::cout << "Press Ctrl+C to stop CookServer." << std::endl;
	LOGINFO("CookServer startup complete.");
	// 主线程只负责保持进程存活，HTTP工作线程由HttpService内部管理。
    const auto began = std::chrono::steady_clock::now();
    uint64_t announced = 0;
	while (!IsStopRequested() && !gateway.failed() && videoHttp.alive())
	{
        CookMediaTickets::collectExpired();
        if (gatewayConfiguration.m_enabled && gateway.endpoint() && gateway.endpoint() != announced)
        {
            announced = gateway.endpoint();
            std::cout << "COOK_GATEWAY_READY endpoint=" << announced << " product=" << gatewayConfiguration.m_product << std::endl;
        }
        const uint64_t elapsed = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - began).count());
        if ((gatewayConfiguration.m_runForMs && elapsed >= gatewayConfiguration.m_runForMs) ||
            (!gatewayConfiguration.m_stopFile.empty() && CSystem::fileExists(CStringManager::Utf8ToUnicode(gatewayConfiguration.m_stopFile))))
        {
            s_stopRequested.store(true);
            break;
        }
		CSystem::Sleep(g_config.m_mainLoopSleepMilliseconds);
	}
	LOGINFO("CookServer stop requested.");
	httpServer.stop();
    const bool gatewayFailed = (gatewayConfiguration.m_enabled && gateway.failed()) || !videoHttp.alive();
    if (gatewayFailed)
        std::cerr << "COOK_SERVER_FAILED " << (videoHttp.alive() ? "gateway executor stopped" : "media HTTP process exited") << std::endl;
    gateway.stop();
    CookVideoOptimization::instance().stop();
    if (ownsVoiceReceive) CookVoiceProcessManager::instance().shutdown(true);
    videoHttp.stop();
	CookVoiceService::instance().shutdown();
	CookStorageService::instance().shutdown();
	CookCatalog::uninit();
	LOGINFO("CookServer shutdown complete.");
	LogManager::instance().uninitAll();
	Config::instance().uninit();
#ifdef _WIN32
    SetEvent(s_shutdownFinished);
#endif
	return gatewayFailed ? 1 : 0;
}
