#include "CookGatewayHost.h"
#include "NetWork/NetWorkAPI.h"
#include "CookGatewayNetwork.h"
#include "CookGatewayDispatcher.h"
#include "Config.h"
#include "LogManager/LogManagerAPI.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <limits.h>

CookGatewayHost::CookGatewayHost(const CookGatewayConfiguration& configuration, CookApiService& api) :
m_configuration(configuration),
m_api(api),
m_networkThread(0),
m_workerThread(0)
{
}

CookGatewayHost::~CookGatewayHost()
{
    stop();
}

bool CookGatewayHost::start()
{
    if (m_networkThread || m_workerThread || m_queue.m_stop.load())
    {
        return false;
    }
    if (!m_queue.initialize() || NetWork::configureNativeFileIo() != NI_OK || m_fileIo.init() != NI_OK)
    {
        return false;
    }
    bool dispatcherPosted = false;
    bool networkPosted = false;
    try
    {
        if (createExecutors(g_config.m_gatewayBusinessThreads, m_businessThreads) &&
            createExecutors(g_config.m_gatewayVoiceThreads, m_voiceThreads) &&
            createExecutors(g_config.m_gatewayMediaThreads, m_mediaThreads) &&
            createExecutors(g_config.m_gatewayPlanThreads, m_planThreads))
        {
            m_workerThread = CTaskThreadManager::instance().init();
            m_networkThread = CTaskThreadManager::instance().init();
            const auto worker = CTaskThreadManager::instance().getThreadInterface(m_workerThread);
            const auto network = CTaskThreadManager::instance().getThreadInterface(m_networkThread);
            if (worker && network)
            {
                const std::shared_ptr<CookGatewayDispatcher> dispatcher(new CookGatewayDispatcher(
                    m_api, m_queue, m_businessThreads, m_voiceThreads, m_mediaThreads, m_planThreads));
                const std::shared_ptr<CookGatewayNetwork> transport(new CookGatewayNetwork(
                    m_configuration, m_queue, m_fileIo, m_api, m_networkThread));
                m_queue.m_done.store(false);
                dispatcherPosted = worker->tryPostTask(dispatcher, 1);
                if (dispatcherPosted)
                {
                    m_queue.m_networkDone.store(false);
                    networkPosted = network->tryPostTask(transport, 1);
                }
            }
        }
    }
    catch (...)
    {
        LOGERROR("Cook gateway task startup failed");
    }
    if (!networkPosted)
    {
        m_queue.m_done.store(!dispatcherPosted);
        m_queue.m_networkDone.store(true);
        stop();
        return false;
    }
    LOGINFO("Cook gateway executors business=%d voice=%d media=%d", g_config.m_gatewayBusinessThreads,
        g_config.m_gatewayVoiceThreads, g_config.m_gatewayMediaThreads);
    return true;
}

bool CookGatewayHost::createExecutors(int32_t count, std::vector<uint32_t>& threads)
{
    threads.reserve(static_cast<size_t>(count));
    for (int32_t index = 0; index < count; ++index)
    {
        const uint32_t id = CTaskThreadManager::instance().init();
        if (!id)
        {
            return false;
        }
        threads.push_back(id);
        if (!CTaskThreadManager::instance().getThreadInterface(id))
        {
            return false;
        }
    }
    return true;
}

void CookGatewayHost::stop()
{
    m_queue.m_stop.store(true);
    if (m_queue.m_execution) m_queue.m_execution->wake();
    m_queue.m_wake.signal();
    while (!m_queue.m_done.load() || !m_queue.m_networkDone.load() || m_queue.m_activeTasks.load())
    {
        CSystem::Sleep(5);
    }
    if (m_networkThread)
    {
        CTaskThreadManager::instance().uninit(m_networkThread);
    }
    if (m_workerThread)
    {
        CTaskThreadManager::instance().uninit(m_workerThread);
    }
    for (uint32_t thread : m_businessThreads) CTaskThreadManager::instance().uninit(thread);
    for (uint32_t thread : m_voiceThreads) CTaskThreadManager::instance().uninit(thread);
    for (uint32_t thread : m_mediaThreads) CTaskThreadManager::instance().uninit(thread);
    for (uint32_t thread : m_planThreads) CTaskThreadManager::instance().uninit(thread);
    m_businessThreads.clear();
    m_voiceThreads.clear();
    m_mediaThreads.clear();
    m_planThreads.clear();
    m_networkThread = 0;
    m_workerThread = 0;
    m_fileIo.stop();
    while (!m_fileIo.done())
    {
        CSystem::Sleep(2);
    }
    m_fileIo.uninit();
}

uint64_t CookGatewayHost::endpoint() const
{
    return m_queue.m_endpoint.load();
}

bool CookGatewayHost::failed() const
{
    return m_queue.m_stop.load();
}

bool CookGatewayHost::parse(const std::vector<std::string>& arguments, CookGatewayConfiguration& configuration, std::string& message)
{
    std::map<std::string, std::string> options;
    for (size_t index = 0; index < arguments.size(); ++index)
    {
        const std::string& argument = arguments[index];
        if (argument == "--gateway")
        {
            configuration.m_enabled = true;
            continue;
        }
        if (argument == "--legacy-http")
        {
            configuration.m_legacyHttp = true;
            continue;
        }
        if (argument == "--http-only")
        {
            configuration.m_enabled = false;
            configuration.m_legacyHttp = true;
            continue;
        }
        const size_t equals = argument.find('=');
        const std::string name = argument.substr(0, equals);
        if (equals == std::string::npos || equals + 1 == argument.size() || options.count(name) ||
            (name != "--gateway-pid" && name != "--gateway-process" && name != "--product" && name != "--hostname" && name != "--ca" &&
             name != "--secret-file" && name != "--run-for-ms" && name != "--stop-file" && name != "--export-accounts" && name != "--protocol"))
        {
            message = "Invalid or repeated CookServer option";
            return false;
        }
        options[name] = argument.substr(equals + 1);
    }
    if (options.count("--protocol"))
    {
        if (options["--protocol"] != "2" && options["--protocol"] != "3") { message = "Unsupported gateway protocol"; return false; }
        configuration.m_protocol = options["--protocol"] == "3" ? 3 : 2;
    }
    const char* numbers[] = {"--gateway-pid", "--product", "--run-for-ms"};
    uint32_t* targets[] = {&configuration.m_gatewayPid, &configuration.m_product, &configuration.m_runForMs};
    for (size_t index = 0; index < 3; ++index)
    {
        const auto found = options.find(numbers[index]);
        if (found == options.end())
        {
            continue;
        }
        const std::string& text = found->second;
        if (text.size() > 10 || text.find_first_not_of("0123456789") != std::string::npos)
        {
            message = "Invalid numeric CookServer option";
            return false;
        }
        uint64_t value = 0;
        for (char digit : text)
        {
            value = value * 10 + digit - '0';
        }
        if (!value || value > INT32_MAX)
        {
            message = "CookServer option out of range";
            return false;
        }
        *targets[index] = static_cast<uint32_t>(value);
    }
    if (options.count("--gateway-process"))
    {
        configuration.m_gatewayProcess = options["--gateway-process"];
    }
    if (options.count("--hostname"))
    {
        configuration.m_hostname = options["--hostname"];
    }
    if (configuration.m_hostname.empty() || configuration.m_hostname.size() > 253 ||
        configuration.m_hostname.find_first_of("\r\n ") != std::string::npos || configuration.m_hostname.find('\0') != std::string::npos)
    {
        message = "Invalid TLS hostname";
        return false;
    }
    if (options.count("--stop-file"))
    {
        configuration.m_stopFile = CSystem::canonicalPathUtf8(options["--stop-file"], false);
    }
    if (options.count("--export-accounts"))
    {
        configuration.m_exportPath = CSystem::canonicalPathUtf8(options["--export-accounts"], false);
        if (configuration.m_enabled || configuration.m_exportPath.empty() ||
            CSystem::fileExists(CStringManager::Utf8ToUnicode(configuration.m_exportPath)))
        {
            message = "Offline export requires a new local output file and no gateway";
            return false;
        }
    }
    if (!configuration.m_enabled)
    {
        return true;
    }
    if (configuration.m_protocol == 3)
    {
        if (options.count("--ca") || options.count("--secret-file") || options.count("--hostname"))
        {
            message = "Protocol 3 uses the built-in trust root and server enrollment provider";
            return false;
        }
        return true;
    }
    std::vector<uint8_t> authority;
    std::vector<uint8_t> secret;
    if (!options.count("--ca") || !options.count("--secret-file") ||
        !CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(options["--ca"]), 262144, authority) || authority.empty() ||
        !CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(options["--secret-file"]), 66, secret))
    {
        message = "Gateway requires a readable CA and service secret file";
        return false;
    }
    configuration.m_authority.assign(reinterpret_cast<const char*>(authority.data()), authority.size());
    while (!secret.empty() && (secret.back() == '\r' || secret.back() == '\n'))
    {
        secret.pop_back();
    }
    bool valid = secret.size() == 64;
    uint8_t combined = 0;
    for (size_t index = 0; valid && index < secret.size(); ++index)
    {
        const uint8_t digit = secret[index];
        const int32_t value = digit >= '0' && digit <= '9'   ? digit - '0'
                              : digit >= 'a' && digit <= 'f' ? digit - 'a' + 10
                              : digit >= 'A' && digit <= 'F' ? digit - 'A' + 10
                                                             : -1;
        if (value < 0)
        {
            valid = false;
            break;
        }
        configuration.m_secret[index / 2] = static_cast<uint8_t>((index % 2 ? configuration.m_secret[index / 2] << 4 : 0) | value);
        combined |= configuration.m_secret[index / 2];
    }
    NetInterface::wipe(secret.empty() ? nullptr : secret.data(), static_cast<uint32_t>(secret.size()));
    if (!valid || !combined || configuration.m_authority.find('\0') != std::string::npos)
    {
        message = "Invalid gateway credential file";
        return false;
    }
    return true;
}