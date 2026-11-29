#include "NetWorkClientState.h"
#include "NetWorkWorker.h"
#include "NetWork.h"
#ifdef __EMSCRIPTEN__
#include <chrono>
#include <thread>
#endif

NetWorkClientOpaque::NetWorkClientOpaque(const NetWorkClientCallbacks& callbacks) :
m_parallel(true),
m_releaseFailedWorker(false),
m_cleanupOnly(false),
m_notified(false),
m_running(false),
m_owner(0),
m_callbacks(callbacks),
m_peer(nullptr)
{
}

int32_t NetWorkClientOpaque::configurePeer(void* context, NetClientSession& session, NetSenderDispatch& dispatch)
{
    NetWorkClientPreparation& preparation = *static_cast<NetWorkClientPreparation*>(context);
    int32_t result = dispatch.bindSubmission(&preparation.m_client.m_submission);
    if (result != NI_OK)
    {
        return result;
    }
    NetSenderSubmissionGate gate = {};
    gate.m_context = &preparation.m_client;
#ifdef __EMSCRIPTEN__
    gate.m_pause = pause;
#endif
    gate.m_wake = wake;
    result = preparation.m_client.m_submission.configureGate(gate);
    if (result == NI_OK && preparation.m_config.m_configure != nullptr)
    {
        result = preparation.m_config.m_configure(preparation.m_config.m_context, session, dispatch);
    }
    if (result != NI_OK)
    {
        return result;
    }
    if (&dispatch.submission() != &preparation.m_client.m_submission)
    {
        return NI_INVALID_STATE;
    }
    return NI_OK;
}

NetWorkClientOpaque::~NetWorkClientOpaque()
{

}

#ifdef __EMSCRIPTEN__
void NetWorkClientOpaque::pause(void* context)
{
    (void)context;
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
}
#endif

void NetWorkClientOpaque::wake(void* context)
{
    NetWorkClientOpaque* client = static_cast<NetWorkClientOpaque*>(context);
    // 一个未消费通知已保证owner再检查队列；只在false→true时唤醒宿主。
    // 入口发布屏障与owner清通知后的SC屏障配对：要么本次重新唤醒，要么本轮看见入口。
    if (!client->m_notified.load(std::memory_order_acquire) &&
        !client->m_notified.exchange(true, std::memory_order_acq_rel) && client->m_worker)
    {
        client->m_worker->wake();
    }
}

uintptr_t NetWorkClientOpaque::currentThreadId()
{
    // 活线程拥有独立的非零地址；Apple 的 64 位线程标识无需截断。
#if defined(_MSC_VER) && _MSC_VER < 1900
    static __declspec(thread) unsigned char identity;
#else
    static thread_local unsigned char identity;
#endif
    return reinterpret_cast<uintptr_t>(&identity);
}

bool NetWorkClientOpaque::onOwner() const
{
    return m_owner.load() == NetWorkClientOpaque::currentThreadId();
}

int32_t NetWorkClientOpaque::reap()
{
    if (m_running.load() || onOwner())
    {
        return NI_INVALID_STATE;
    }
    if (m_releaseFailedWorker)
    {
        const int32_t released = NetWorkWorker::release(m_worker);
        if (released != NI_OK)
        {
            return released;
        }
        m_releaseFailedWorker = false;
    }
    return NI_OK;
}

void NetWorkClientOpaque::ready(void* context, uint64_t generation, uint32_t requests, uint32_t chunk)
{
    NetWorkClientOpaque* client = static_cast<NetWorkClientOpaque*>(context);
    if (!client->m_running.load() || client->m_cleanupOnly)
    {
        return;
    }
    client->m_callbacks.ready(client->m_callbacks.context, generation, requests, chunk);
}

void NetWorkClientOpaque::result(void* context, uint64_t generation, uint64_t id, uint32_t product, uint32_t type, uint32_t status, const uint8_t* bytes, uint32_t size)
{
    NetWorkClientOpaque* client = static_cast<NetWorkClientOpaque*>(context);
    if (!client->m_running.load() || client->m_cleanupOnly)
    {
        return;
    }
    client->m_callbacks.result(client->m_callbacks.context, generation, id, product, type, status, bytes, size);
}

int32_t NetWorkClientOpaque::frame(void* context, uint64_t generation, const NetInterfaceFrame* value)
{
    NetWorkClientOpaque* client = static_cast<NetWorkClientOpaque*>(context);
    if (!client->m_running.load() || client->m_cleanupOnly)
    {
        return 1;
    }
    return client->m_callbacks.frame(client->m_callbacks.context, generation, value);
}

void NetWorkClientOpaque::closed(void* context, uint64_t generation, int32_t reason, int32_t detail)
{
    NetWorkClientOpaque* client = static_cast<NetWorkClientOpaque*>(context);
    if (!client->m_running.load() || client->m_cleanupOnly)
    {
        return;
    }
    client->m_callbacks.closed(client->m_callbacks.context, generation, reason, detail);
}