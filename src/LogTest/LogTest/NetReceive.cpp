#include "NetReceive.h"
#include "LogOutput.h"
#include "CSystem/CSystemAPI.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include <cstdio>
#include <cstring>

// Publish a complete installation ID without replacing another process's winner.
static bool LoadDevice(uint8_t (&device)[16])
{
    const std::string path = CSystem::GetCurrentExePath() + "LogTest.device";
    if (!CSystem::DirOrFileExist(path))
    {
        const std::string temp = path + "." + CSystem::uuid(0);
        if (!CSystem::secureRandomBytes(device, sizeof(device)))
        {
            return false;
        }
        intptr_t file = CSystem::openFileHandle(temp.c_str(), 2);
        if (file != -1)
        {
            const bool written = CSystem::writeFileHandle(file, 0, device, sizeof(device)) && CSystem::flushFileHandle(file);
            const bool closed = CSystem::closeFileHandle(&file);
            if (written && closed)
            {
                CSystem::publishFileUtf8(temp.c_str(), path.c_str(), false);
            }
            CSystem::deleteFile(temp.c_str());
        }
    }
    intptr_t file = CSystem::openSnapshotReadHandle(path.c_str());
    if (file == -1)
    {
        return false;
    }
    uint64_t size = 0;
    uint32_t received = 0;
    const bool valid = CSystem::fileHandleSize(file, &size) && size == sizeof(device) &&
        CSystem::readFileHandle(file, 0, device, sizeof(device), &received) && received == sizeof(device);
    const uint8_t zero[16] = {};
    return CSystem::closeFileHandle(&file) && valid && std::memcmp(device, zero, sizeof(device)) != 0;
}

/** 推进网关控制并记录异步错误
@param [in] sender 主线程驱动的桌面网关门面
@return 本轮控制状态，退出时须继续轮询至 NI_OK
*/
static int32_t PollGatewayControl(NetSender& sender)
{
    const int32_t result = sender.pollGatewayControl();
    if (result < NI_OK)
    {
        std::fprintf(stderr, "LogTest gateway control failed (%d)\n", result);
        std::fflush(stderr);
    }
    return result;
}

NetReceive::NetReceive(LogOutput& screen, LogOutput& file) :
    m_screen(screen), m_file(file), m_options(), m_client(nullptr), m_queue(false),
    m_name(CSystem::getComputerName()), m_next(), m_registered(0), m_generation(0), m_pending(0),
    m_retryAt(0), m_startResult(NI_READY), m_requestLimit(0), m_dropped(0), m_connecting(false), m_reset(false)
{
}

bool NetReceive::init()
{
    m_next.m_generation = 0;
    NetWorkClientOptions& options = m_options.m_network;
    options.structSize = sizeof(options);
    options.version = 1;
    options.platform = 1;
    options.capabilities = 7;
    options.maxRequests = 32;
    options.maxChunk = 65536;
    options.handshakeTimeoutMs = 5000;
    options.tls.handshakeTimeoutMs = 5000;
    LockFreeQueuePoolConfig pool;
    pool.maximumCapacity = 256;
    return !m_name.empty() && m_name.size() <= 255 && LoadDevice(options.device) &&
        m_queue.configurePool(pool) == LockFreeQueueSuccess && m_queue.init();
}

void NetReceive::submit(const std::string& bytes)
{
    const uint64_t generation = m_registered.load();
    if (generation)
    {
        const LogSubmission entry = {generation, bytes};
        if (m_queue.tryPush(entry, true, false) != LockFreeQueueSuccess)
        {
            ++m_dropped;
        }
    }
}

void NetReceive::onSessionReady(uint64_t generation, uint32_t requests, uint32_t)
{
    m_requestLimit = requests;
    m_generation = generation;
}

void NetReceive::onSessionClosed(uint64_t, int32_t, int32_t)
{
    m_registered.store(0);
    m_generation = 0;
    m_pending = 0;
    m_requests.clear();
    m_next.m_generation = 0;
    m_next.m_bytes.clear();
}

void NetReceive::onSessionResult(uint64_t generation, uint64_t id, uint32_t product, uint32_t type,
    uint32_t status, const uint8_t*, uint32_t)
{
    if (generation != m_generation || product != PROJECT_LOGTEST || !m_requests.erase(id))
    {
        return;
    }
    if (m_pending == id)
    {
        m_pending = 0;
        m_next.m_generation = 0;
        m_next.m_bytes.clear();
    }
    if (type == LOGTEST_REGISTER && status == NI_RPC_SUCCESS)
    {
        m_registered.store(generation);
        std::printf("LogTest registered %s\n", m_name.c_str());
        std::fflush(stdout);
    }
    else if (status != NI_RPC_SUCCESS)
    {
        std::fprintf(stderr, "LogTest request %u ended with status %u\n", type, status);
        if (type == LOGTEST_REGISTER || status == NI_RPC_UNAUTHORIZED)
        {
            m_reset = true;
        }
    }
}

bool NetReceive::onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame)
{
    if (generation == m_generation && generation && frame.m_kind == NI_EVENT && frame.m_productId == PROJECT_LOGTEST &&
        frame.m_messageType == LOGTEST_SEND_MESSAGE && frame.m_payload && frame.m_payloadSize)
    {
        const LogRecord record = {std::string(reinterpret_cast<const char*>(frame.m_payload), frame.m_payloadSize), LogRemote};
        m_file.submit(record);
        m_screen.submit(record);
    }
    return true;
}

void NetReceive::advance()
{
    if (!m_generation || m_reset)
    {
        return;
    }
    const bool registered = m_registered.load() != 0;
    if (!m_pending && ((!registered && !m_requests.empty()) || m_requests.size() >= m_requestLimit))
    {
        return;
    }
    if (registered && !m_next.m_generation)
    {
        if (!m_queue.pop(&m_next))
        {
            return;
        }
        if (m_next.m_generation != m_generation)
        {
            m_next.m_generation = 0;
            m_next.m_bytes.clear();
            return;
        }
    }
    NetSender& sender = NetSender::instance();
    if (!m_pending)
    {
        const int32_t reserved = sender.beginRequest(m_client, PROJECT_LOGTEST,
            registered ? LOGTEST_SEND_MESSAGE : LOGTEST_REGISTER, 5000, m_pending);
        if (reserved != NI_OK)
        {
            m_reset = reserved != NI_LIMIT_EXCEEDED;
            return;
        }
        try
        {
            m_requests.insert(m_pending);
        }
        catch (const std::bad_alloc&)
        {
            sender.cancelRequest(m_client, m_pending);
            m_pending = 0;
            m_reset = true;
            return;
        }
    }
    const std::string& data = registered ? m_next.m_bytes : m_name;
    const int32_t result = sender.postRequest(m_client, m_pending,
        reinterpret_cast<const uint8_t*>(data.data()), static_cast<uint32_t>(data.size()));
    if (result == NI_OK)
    {
        m_pending = 0;
        m_next.m_generation = 0;
        m_next.m_bytes.clear();
    }
    else if (result != NI_LIMIT_EXCEEDED)
    {
        sender.cancelRequest(m_client, m_pending);
        m_reset = true;
    }
}

void NetReceive::poll()
{
    NetSender& sender = NetSender::instance();
    const int32_t control = PollGatewayControl(sender);
    const uint64_t now = NetInterface::monotonicMilliseconds();
    if (!m_connecting && control < NI_OK)
    {
        m_startResult = control;
        m_retryAt = now + 1000;
    }
    if (!m_connecting && control == NI_OK && now >= m_retryAt)
    {
        if (m_startResult != NI_OK)
        {
            const int32_t started = sender.controlGateway(NET_SENDER_GATEWAY_START);
            if (started != NI_OK && started != m_startResult)
            {
                std::fprintf(stderr, "LogTest gateway start failed (%d)\n", started);
                std::fflush(stderr);
            }
            m_startResult = started;
            if (started != NI_OK)
            {
                m_retryAt = now + 1000;
            }
            return;
        }
        int32_t result = m_client ? NI_OK : sender.createClient(m_client);
        if (result == NI_OK)
        {
            result = sender.prepareGateway(m_client);
        }
        if (result == NI_OK)
        {
            result = sender.connectServiceGateway(m_client, PROJECT_LOGTEST, m_options, this);
        }
        m_connecting = result == NI_OK;
        if (!m_connecting)
        {
            m_startResult = NI_READY;
        }
        m_retryAt = now + 1000;
    }
    if (m_connecting)
    {
        const int32_t state = sender.pollGateway(m_client);
        if (state == NI_READY && sender.gatewayReady(m_client))
        {
            advance();
        }
        if (m_reset)
        {
            sender.closeGateway(m_client);
            m_reset = false;
        }
        if (state != NI_READY)
        {
            onSessionClosed(0, state, 0);
            m_connecting = false;
            m_startResult = NI_READY;
            m_retryAt = now + 1000;
        }
    }
}

bool NetReceive::shutdown()
{
    NetSender& sender = NetSender::instance();
    const uint64_t deadline = NetInterface::monotonicMilliseconds() + 5000;
    const uint64_t generation = m_registered.load();
    while (generation && generation == m_registered.load() && NetInterface::monotonicMilliseconds() < deadline &&
        (m_next.m_generation || !m_queue.empty() || !m_requests.empty()))
    {
        poll();
        CSystem::Sleep(1);
    }
    m_registered.store(0);
    if (m_dropped.load())
    {
        std::fprintf(stderr, "LogTest network queue rejected %u records\n", m_dropped.load());
    }
    if (m_client)
    {
        sender.closeGateway(m_client);
        while (sender.pollGateway(m_client) != NI_OK || sender.destroyClient(m_client) != NI_OK)
        {
            CSystem::Sleep(1);
        }
    }
    int32_t detached = sender.controlGateway(NET_SENDER_GATEWAY_DETACH);
    while (detached == NI_LIMIT_EXCEEDED)
    {
        PollGatewayControl(sender);
        CSystem::Sleep(1);
        detached = sender.controlGateway(NET_SENDER_GATEWAY_DETACH);
    }
    if (detached != NI_OK)
    {
        std::fprintf(stderr, "LogTest gateway detach failed (%d)\n", detached);
    }
    while (PollGatewayControl(sender) != NI_OK)
    {
        CSystem::Sleep(1);
    }
    return detached == NI_OK;
}