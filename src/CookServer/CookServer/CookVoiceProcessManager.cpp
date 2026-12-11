#include "CookVoiceProcessManager.h"
#include "CookVoiceProcessTask.h"
#include "CookProcessMemory.h"
#include "CookVoiceApi.h"
#include "CookMediaDiagnostics.h"
#include "Config.h"
#include "NetSender/NetSenderAPI.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "RapidJsonCpp/RapidJsonCppAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <chrono>
#include <algorithm>

/** 控制通道使用固定单调毫秒，不接受客户端绝对时间
@return 当前单调毫秒
*/
static uint64_t VoiceProcessNow()
{
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

bool CookVoiceProcessManager::sendControl(const std::string& bytes, uint64_t deadline, const std::atomic<bool>* cancelled)
{
    if (bytes.empty() || bytes.size() > 131072) return false;
    while (VoiceProcessNow() < deadline && !m_stopping.load() && !(cancelled && cancelled->load()))
    {
        const int32_t result = m_senderOwner.run([&]() -> int32_t {
            int32_t result = NET_SENDER_IPC_UNAVAILABLE;
            if (m_stopping.load()) return result;
            if (!m_sender)
            {
                std::unique_ptr<NetSenderIpcChannel> sender(new NetSenderIpcChannel());
                result = sender->open(m_peerPid, static_cast<int32_t>(CSystem::currentProcessPid()), 131072);
                if (result == NET_SENDER_IPC_ACCEPTED) m_sender.swap(sender);
            }
            if (m_sender)
            {
                result = m_sender->trySend(reinterpret_cast<const uint8_t*>(bytes.data()),
                    static_cast<uint32_t>(bytes.size()), JSON_MESSAGE);
                if (result == NET_SENDER_IPC_UNAVAILABLE) m_sender.reset();
            }
            return result;
        });
        if (result == NET_SENDER_IPC_ACCEPTED) return true;
        if (result != NET_SENDER_IPC_UNAVAILABLE && !NetSenderIpcChannel::retryable(result))
        {
            LOGWARNING("Cook voice IPC send failed result=%d bytes=%u", result, static_cast<uint32_t>(bytes.size()));
            return false;
        }
        CSystem::sleepPrecise(2);
    }
    return false;
}

CookVoiceProcessPending::CookVoiceProcessPending() :
m_done(false),
m_result("{\"ok\":false,\"message\":\"voice process unavailable\"}")
{
}

CookVoiceProcessJob::CookVoiceProcessJob() : m_deadline(0)
{
}

CookVoiceProcessManager::CookVoiceProcessManager() :
m_parent(false), m_peerPid(0), m_enabled(false), m_stopping(true), m_incomingCount(0), m_incomingBytes(0),
m_replyCount(0), m_replyBytes(0), m_pendingCount(0), m_nextSweep(0), m_logicThread(0), m_replyThread(0), m_nextWorker(0), m_nextId(0)
{
}

CookVoiceProcessManager::~CookVoiceProcessManager()
{
}

CookVoiceProcessManager& CookVoiceProcessManager::instance()
{
    static CookVoiceProcessManager s_manager;
    return s_manager;
}

bool CookVoiceProcessManager::start(bool parent, int32_t peerPid, const std::string& channel)
{
    if (m_logicThread || peerPid <= 0 || channel.size() != 64 ||
        channel.find_first_not_of("0123456789abcdef") != std::string::npos) return false;
    m_parent = parent;
    m_peerPid = peerPid;
    m_channel = channel;
    m_stopping.store(false);
    try
    {
        if (!m_senderOwner.start()) return false;
        m_logicThread = CTaskThreadManager::instance().init();
        if (!m_logicThread)
        {
            shutdown(false);
            return false;
        }
        if (!parent)
        {
            m_workers.reserve(static_cast<size_t>(g_config.m_voiceProcessControlThreads));
            for (int32_t index = 0; index < g_config.m_voiceProcessControlThreads; ++index)
            {
                const uint32_t thread = CTaskThreadManager::instance().init();
                if (!thread)
                {
                    shutdown(false);
                    return false;
                }
                m_workers.push_back(thread);
            }
            m_replyThread = CTaskThreadManager::instance().init();
            if (!m_replyThread)
            {
                shutdown(false);
                return false;
            }
        }
        if (!NetSenderDesktopBackend::processWork().addProcessReceiveCallback(this)) { shutdown(false); return false; }
        m_enabled.store(true);
        return true;
    }
    catch (...)
    {
        LOGERROR("Cook voice process control startup failed");
        shutdown(false);
        return false;
    }
}

bool CookVoiceProcessManager::startParent(int32_t childPid, const std::string& channel)
{
    return start(true, childPid, channel);
}

bool CookVoiceProcessManager::startChild(int32_t parentPid, const std::string& channel, std::string& error)
{
    if (!start(false, parentPid, channel))
    {
        error = "cannot initialize voice control tasks or register receive callback";
        return false;
    }
    if (CookProcessMemory::startReceiver(error))
    {
        return true;
    }
    shutdown(true);
    return false;
}

bool CookVoiceProcessManager::remote() const
{
    return m_enabled.load() && m_parent;
}

std::string CookVoiceProcessManager::request(const std::string& uri, const std::string& body,
    const std::shared_ptr<std::atomic<bool>>& cancelled, const std::string& grant)
{
    const char* failure = "{\"ok\":false,\"message\":\"voice process unavailable or request cancelled\"}";
    const uint64_t began = VoiceProcessNow();
    if (!remote() || m_stopping.load() || body.size() > 120000 || grant.size() > 2048)
    {
        return failure;
    }
    std::shared_ptr<CookVoiceProcessPending> pending(new CookVoiceProcessPending());
    if (m_pendingCount.fetch_add(1) >= 32)
    {
        --m_pendingCount;
        return failure;
    }
    struct Credit { std::atomic<uint32_t>& count; ~Credit() { --count; } } credit = {m_pendingCount};
    const uint64_t serial = ++m_nextId;
    if (serial > INT64_MAX || m_stopping.load()) return failure;
    const std::string id = CStringManager::toStringInt64(static_cast<int64_t>(serial));
    if (!m_pending.tryInsert(id, pending, true, false).m_committed) return failure;
    struct PendingEntry {
        decltype(m_pending)& entries;
        const std::string& id;
        ~PendingEntry() { entries.erase(id); }
    } entry = {m_pending, id};
    RapidJsonDocument command;
    command.addString("channel", m_channel);
    command.addString("id", id);
    command.addString("kind", "request");
    command.addString("uri", uri);
    command.addString("payload", body);
    command.addString("grant", grant);
    command.addInt("timeoutMs", 60000);
    const std::string bytes = command.toString();
    const uint64_t deadline = began + 60000;
    const bool sent = sendControl(bytes, (std::min)(deadline, began + 3000), cancelled.get());
    if (sent)
    {
        while (!pending->m_done.load() && !m_stopping.load() && !(cancelled && cancelled->load()) && VoiceProcessNow() < deadline)
        {
            pending->m_changed.wait(20);
        }
    }
    const bool completed = pending->m_done.load();
    if (!completed && sent)
    {
        command.addString("kind", "cancel");
        command.addString("payload", "");
        sendControl(command.toString(), VoiceProcessNow() + 150, nullptr);
    }
    LOGINFO("Cook voice proxy uri=%s requestBytes=%d responseBytes=%d completed=%d costMs=%llu",
        uri.c_str(), static_cast<int32_t>(bytes.size()), static_cast<int32_t>(completed ? pending->m_result.size() : 0),
        completed ? 1 : 0, VoiceProcessNow() - began);
    return completed ? pending->m_result : failure;
}

static bool reserveVoiceQueue(std::atomic<uint32_t>& count, std::atomic<size_t>& bytes,
    uint32_t countLimit, size_t added)
{
    if (count.fetch_add(1) >= countLimit) { --count; return false; }
    if (bytes.fetch_add(added) <= 4194304 - added) return true;
    bytes.fetch_sub(added);
    --count;
    return false;
}

void CookVoiceProcessManager::receive(int32_t sendPid, const char* buffer, int32_t length, MessageType type)
{
    if (type != JSON_MESSAGE || sendPid != m_peerPid || !buffer || length <= 0 || length > 131072 ||
        !m_enabled.load() || m_stopping.load()) return;
    if (!reserveVoiceQueue(m_incomingCount, m_incomingBytes, 128, static_cast<size_t>(length))) return;
    bool constructed = false;
    try
    {
        std::shared_ptr<CookVoiceProcessTask> task(new CookVoiceProcessTask(0, std::string(buffer, length)));
        constructed = true;
        const auto thread = CTaskThreadManager::instance().getThreadInterface(m_logicThread);
        if (thread)
        {
            // The task destructor returns the admission budget if submission is rejected.
            (void)thread->tryPostTask(task, 1, true, false);
        }
    }
    catch (...)
    {
        if (!constructed)
        {
            release(false, static_cast<size_t>(length));
        }
    }
}

void CookVoiceProcessManager::incoming(const std::string& bytes)
{
    if (m_stopping.load())
    {
        return;
    }
    RapidJsonDocument command;
    if (!command.parse(bytes) || command.getStringOrDefault("channel", "") != m_channel)
    {
        return;
    }
    const std::string id = command.getStringOrDefault("id", "");
    if (id.empty() || id.size() > 20 || id.find_first_not_of("0123456789") != std::string::npos)
    {
        return;
    }
    const std::string kind = command.getStringOrDefault("kind", "");
    if (m_parent)
    {
        if (kind != "response")
        {
            return;
        }
        decltype(m_pending)::Snapshot pending;
        if (m_pending.find(id, pending).m_status == LockFreeHashMapOk && !(*pending.m_value)->m_done.load())
        {
            (*pending.m_value)->m_result = command.getStringOrDefault("payload", "{}");
            (*pending.m_value)->m_done.store(true);
            (*pending.m_value)->m_changed.signal();
        }
        return;
    }
    if (kind == "cancel")
    {
        decltype(m_jobs)::Snapshot job;
        if (m_jobs.find(id, job).m_status == LockFreeHashMapOk)
        {
            job.m_value->m_cancelled->store(true);
        }
        else if (m_cancelledBefore.size() < 128)
        {
            m_cancelledBefore.tryInsert(id, VoiceProcessNow() + 60000, true, false);
        }
        return;
    }
    const std::string uri = command.getStringOrDefault("uri", "");
    if (kind != "request" || (uri != "/api/voice/tts" && uri != "/api/voice/prepare" && uri != "/api/voice/fetch" && uri != "/api/voice/capabilities" && uri != "/api/diagnostics/network"))
    {
        return;
    }
    if (uri == "/api/diagnostics/network")
    {
        reply(id, CookMediaDiagnostics::instance().snapshot());
        return;
    }
    const std::string body = command.getStringOrDefault("payload", "");
    const std::string grant = command.getStringOrDefault("grant", "");
    if (grant.size() > 2048) return;
    CookVoiceProcessJob job;
    job.m_cancelled.reset(new std::atomic<bool>(false));
    job.m_deadline = VoiceProcessNow() + static_cast<uint64_t>((std::min)(60000, (std::max)(1, command.getIntOrDefault("timeoutMs", 1))));
    bool accepted = false;
    {
        if (m_cancelledBefore.contains(id))
        {
            return;
        }
        if (!m_stopping.load() && m_jobs.size() < 32 && !m_jobs.contains(id))
        {
            accepted = m_jobs.tryInsert(id, job, true, false).m_committed;
        }
    }
    if (!accepted)
    {
        reply(id, "{\"ok\":false,\"message\":\"voice process busy\"}");
        return;
    }
    const auto thread = CTaskThreadManager::instance().getThreadInterface(m_workers[m_nextWorker++ % m_workers.size()]);
    try
    {
        if (thread && thread->tryPostTask(std::make_shared<CookVoiceProcessTask>(1, body, id, uri, job.m_cancelled, grant), 1)) return;
    }
    catch (...)
    {
        LOGERROR("Cook voice process work submission failed");
    }
    {
        m_jobs.erase(id);
    }
    reply(id, "{\"ok\":false,\"message\":\"voice task submission failed\"}");
}

void CookVoiceProcessManager::execute(const std::string& id, const std::string& uri, const std::string& body,
    const std::shared_ptr<std::atomic<bool>>& cancelled, const std::string& grant)
{
    std::string result;
    try
    {
        if (!m_stopping.load() && !cancelled->load())
        {
            HttpRequest request;
            request.m_method = "POST";
            request.m_uri = uri;
            request.m_body = body;
            result = CookVoiceApi::handle(request, cancelled, "", grant);
        }
    }
    catch (...)
    {
        result = "{\"ok\":false,\"message\":\"voice task failed\"}";
        LOGERROR("Cook media process voice operation failed uri=%s", uri.c_str());
    }
    {
        m_jobs.erase(id);
    }
    if (!m_stopping.load() && !cancelled->load())
    {
        reply(id, result);
    }
}

void CookVoiceProcessManager::reply(const std::string& id, const std::string& result)
{
    RapidJsonDocument response;
    response.addString("channel", m_channel);
    response.addString("id", id);
    response.addString("kind", "response");
    response.addString("payload", result);
    std::string bytes = response.toString();
    if (bytes.size() > 131072)
    {
        response.addString("payload", "{\"ok\":false,\"message\":\"voice metadata too large\"}");
        bytes = response.toString();
    }
    if (m_stopping.load() || !reserveVoiceQueue(m_replyCount, m_replyBytes, 64, bytes.size())) return;
    bool constructed = false;
    try
    {
        const std::shared_ptr<CookVoiceProcessTask> task(new CookVoiceProcessTask(2, bytes));
        constructed = true;
        const auto thread = CTaskThreadManager::instance().getThreadInterface(m_replyThread);
        if (thread)
        {
            // The task destructor returns the admission budget if submission is rejected.
            (void)thread->tryPostTask(task, 1, true, false);
        }
    }
    catch (...)
    {
        if (!constructed)
        {
            release(true, bytes.size());
        }
    }
}

void CookVoiceProcessManager::sendReply(const std::string& bytes)
{
    if (!m_stopping.load() && !sendControl(bytes, VoiceProcessNow() + 2000, &m_stopping))
    {
        LOGWARNING("Cook voice process response not delivered bytes=%d", static_cast<int32_t>(bytes.size()));
    }
}

void CookVoiceProcessManager::poll()
{
    if (m_parent || !m_enabled.load())
    {
        return;
    }
    const uint64_t now = VoiceProcessNow();
    if (now < m_nextSweep) return;
    m_nextSweep = now + 50;
    m_jobs.forEach([&](const std::string&, const CookVoiceProcessJob& job) {
        if (now >= job.m_deadline) job.m_cancelled->store(true);
    });
    std::vector<std::string> expired;
    m_cancelledBefore.forEach([&](const std::string& id, uint64_t expires) {
        if (now >= expires) expired.push_back(id);
    });
    for (const auto& id : expired)
    {
        decltype(m_cancelledBefore)::Snapshot found;
        if (m_cancelledBefore.find(id, found).m_status == LockFreeHashMapOk && now >= *found.m_value)
            m_cancelledBefore.eraseIf(id, found.m_version);
    }
}

void CookVoiceProcessManager::release(bool replyQueue, size_t bytes)
{
    if (replyQueue)
    {
        m_replyBytes.fetch_sub(bytes);
        m_replyCount.fetch_sub(1);
    }
    else
    {
        m_incomingBytes.fetch_sub(bytes);
        m_incomingCount.fetch_sub(1);
    }
}

void CookVoiceProcessManager::shutdown(bool ownsReceive)
{
    m_stopping.store(true);
    m_enabled.store(false);
    // Both gateway and voice register before a shared receiver starts. The host
    // stops IPC producers before shutdown and each owner retires its own registration.
    (void)ownsReceive;
    while (!NetSenderDesktopBackend::processWork().uninitReceiveCallback(this)) CSystem::sleepPrecise(1);
    m_jobs.forEach([](const std::string&, const CookVoiceProcessJob& job) { job.m_cancelled->store(true); });
    m_pending.forEach([](const std::string&, const std::shared_ptr<CookVoiceProcessPending>& pending) {
        pending->m_changed.signal();
    });
    if (m_logicThread)
    {
        CTaskThreadManager::instance().uninit(m_logicThread);
    }
    m_logicThread = 0;
    for (uint32_t thread : m_workers)
    {
        CTaskThreadManager::instance().waitForEnd(thread);
    }
    m_workers.clear();
    if (m_replyThread)
    {
        CTaskThreadManager::instance().waitForEnd(m_replyThread);
    }
    m_replyThread = 0;
    m_jobs.clear();
    m_cancelledBefore.clear();
    m_senderOwner.stop();
    m_sender.reset();
}
