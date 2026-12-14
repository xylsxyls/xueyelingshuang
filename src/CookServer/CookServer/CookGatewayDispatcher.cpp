#include "CookGatewayDispatcher.h"
#include "CookGatewayWorker.h"
#include "CookGatewayWire.h"
#include "Config.h"
#include "LogManager/LogManagerAPI.h"
#include <functional>

CookGatewayDispatcher::CookGatewayDispatcher(CookApiService& api, CookGatewayQueue& queue,
    const std::vector<uint32_t>& business, const std::vector<uint32_t>& voice, const std::vector<uint32_t>& media,
    const std::vector<uint32_t>& plan) :
m_api(api),
m_queue(queue),
m_business(business),
m_voice(voice),
m_media(media),
m_plan(plan),
m_nextVoice(0),
m_nextMedia(0),
m_nextPlayback(0),
m_nextPoster(0),
m_nextPlan(0),
m_exit(false)
{
}

uint32_t CookGatewayDispatcher::executor(const CookGatewayCall& call)
{
    if (call.m_type == COOK_GATEWAY_FILE_INFO || NetInterfaceFile::isControl(call.m_type))
    {
        return m_media[m_nextMedia++ % m_media.size()];
    }
    HttpRequest request;
    if (CookGatewayWire::request(call, request) != NI_OK)
    {
        return 0;
    }
    if (request.m_uri == "/api/voice/tts" || request.m_uri == "/api/voice/prepare" ||
        request.m_uri == "/api/voice/fetch" || request.m_uri == "/api/voice/capabilities")
    {
        return m_voice[m_nextVoice++ % m_voice.size()];
    }
    if (request.m_uri.compare(0, 10, "/api/plan/") == 0)
    {
        return m_plan[m_nextPlan++ % m_plan.size()];
    }
    if (m_media.size() > 1 && request.m_method == "GET")
    {
        // Keep cold poster extraction off the executors serving playback leases.
        const size_t playbackThreads = (m_media.size() + 1) / 2;
        if (request.m_uri == "/api/videos/playback")
            return m_media[m_nextPlayback++ % playbackThreads];
        if (request.m_uri == (g_config.m_videoPosterApiPath.empty() ? "/api/videos/poster" : g_config.m_videoPosterApiPath))
            return m_media[playbackThreads + m_nextPoster++ % (m_media.size() - playbackThreads)];
    }
    if (request.m_uri.compare(0, 12, "/api/videos/") == 0 || request.m_uri == "/api/voice/audio" ||
        request.m_uri == "/api/users/avatar/upload" || request.m_uri == "/api/users/avatar")
    {
        return m_media[m_nextMedia++ % m_media.size()];
    }
    return m_business[std::hash<std::string>()(call.m_identity.m_userId) % m_business.size()];
}

void CookGatewayDispatcher::doTask()
{
    try
    {
        for (;;)
        {
            // Consume one permit for every queued call; never accumulate wakeups while draining.
            m_queue.m_wake.wait(100);
            std::shared_ptr<CookGatewayCall> call;
            m_queue.m_input.pop(&call);
            if (!call)
            {
                if (m_exit.load() || m_queue.m_stop.load())
                {
                    break;
                }
                continue;
            }
            CookGatewayReply rejected;
            rejected.m_call = call;
            rejected.m_status = NI_RPC_CANCELLED;
            if (!m_exit.load() && !m_queue.m_stop.load() && !call->m_cancelled.load())
            {
                const uint32_t threadId = executor(*call);
                const std::shared_ptr<CTaskThread> thread = CTaskThreadManager::instance().getThreadInterface(threadId);
                if (thread)
                {
                    std::shared_ptr<CookGatewayWorker> task(new CookGatewayWorker(m_api, m_queue, call));
                    m_queue.m_activeTasks.fetch_add(1);
                    try
                    {
                        if (thread->tryPostTask(task, 1, true, false))
                        {
                            continue;
                        }
                        m_queue.m_activeTasks.fetch_sub(1);
                    }
                    catch (...)
                    {
                        m_queue.m_activeTasks.fetch_sub(1);
                        throw;
                    }
                }
                rejected.m_status = NI_RPC_BUSY;
            }
            m_queue.publish(rejected);
        }
    }
    catch (...)
    {
        LOGERROR("Cook gateway dispatcher failed");
        m_queue.m_stop.store(true);
    }
    m_queue.m_done.store(true);
}

void CookGatewayDispatcher::stopTask()
{
    m_exit.store(true);
    m_queue.m_stop.store(true);
    m_queue.m_wake.signal();
}
