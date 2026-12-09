#include "AccountServerState.h"
#include "AccountServerExecution.h"
#include <chrono>
#include <cstdio>
#include <cstring>

AccountServerConfiguration::AccountServerConfiguration() :
m_hostname("localhost"),
#ifdef _WIN32
m_gatewayProcess("NetServerManager1.2.exe"),
#else
m_gatewayProcess("NetServerManager1.2"),
#endif
m_gatewayPid(0),
m_runForMs(0),
m_protocol(3),
m_mathEnabled(true),
m_workers(4)
{
    std::memset(m_secret, 0, sizeof(m_secret));
    std::memset(&m_providers, 0, sizeof(m_providers));
    m_providers.structSize = sizeof(m_providers);
    m_providers.version = 1;
}

AccountServerConfiguration::~AccountServerConfiguration()
{
    NetInterface::wipe(m_secret, sizeof(m_secret));
}

AccountServerRequest::AccountServerRequest() :
m_frame(),
m_origin(),
m_deadline(0),
m_serviceEpoch(0),
m_workerIndex(0),
m_effectDone(false),
m_effectRevokeQueued(false),
m_validation(NI_PROTOCOL_ERROR),
m_cancelled(false),
m_stop(nullptr)
{
    std::memset(&m_frame, 0, sizeof(m_frame));
    std::memset(&m_origin, 0, sizeof(m_origin));
    std::memset(&m_effect, 0, sizeof(m_effect));
}

AccountServerRequest::~AccountServerRequest()
{
    NetInterface::wipe(m_input.empty() ? nullptr : m_input.data(), static_cast<uint32_t>(m_input.size()));
    NetInterface::wipe(m_response.empty() ? nullptr : m_response.data(), static_cast<uint32_t>(m_response.size()));
}

int32_t AccountServerRequest::cancelled(void* context)
{
    const AccountServerRequest* request = static_cast<const AccountServerRequest*>(context);
    const uint64_t now = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    return request->m_cancelled.load() || (request->m_stop != nullptr && request->m_stop->load()) || now >= request->m_deadline ? 1 : 0;
}

AccountServerState::AccountServerState() :
m_stop(false),
m_databaseReady(false),
m_databaseDone(false),
m_networkDone(false),
m_error(0),
m_endpoint(0),
m_ingressThread(0),
m_workers(1),
m_workersReady(0),
m_workersDone(0),
m_frames(false),
m_results(false)
{
}

void AccountServerState::fail(int32_t result, const char* phase, int32_t detail, int32_t nativeError)
{
    int32_t previous = 0;
    if (m_error.compare_exchange_strong(previous, result) && phase != nullptr)
    {
        std::fprintf(stderr, "ACCOUNT_FAILURE phase=%s code=%d detail=%d native=%d\n", phase, result, detail, nativeError);
    }
    stop();
}

void AccountServerState::stop()
{
    if (!m_stop.exchange(true))
    {
        for (uint32_t index = 0; index < m_workers; ++index)
        {
            if (m_mailboxes[index])
            {
                // 终止许可无对应消息；worker醒后先检查停止标记。
                m_mailboxes[index]->m_started.trySignal(true, false);
                m_mailboxes[index]->m_ready.trySignal(true, false);
            }
        }
        wakeNetwork();
    }
}

void AccountServerState::wakeNetwork()
{
    if (m_execution)
    {
        m_execution->wake();
    }
}

AccountWorkerMailbox::AccountWorkerMailbox() : m_requests(false)
{
}

bool AccountServerState::initialize(uint32_t workers)
{
    if (workers == 0 || workers > 8 || m_mailboxes[0])
    {
        return false;
    }
    m_execution.reset(new NetExecution);
    if (m_execution->status() != NI_OK)
    {
        return false;
    }
    m_workers = workers;
    LockFreeQueuePoolConfig config;
    config.initialCapacity = 128;
    config.maximumCapacity = 128;
    config.maximumProducers = 8;
    if (m_frames.configurePool(config) != LockFreeQueueSuccess || m_frames.tryInit() != LockFreeQueueSuccess ||
        m_results.configurePool(config) != LockFreeQueueSuccess || m_results.tryInit() != LockFreeQueueSuccess)
    {
        return false;
    }
    config.initialCapacity = 16;
    config.maximumCapacity = 16;
    config.maximumProducers = 2;
    for (uint32_t index = 0; index < workers; ++index)
    {
        m_mailboxes[index].reset(new AccountWorkerMailbox);
        if (m_mailboxes[index]->m_started.initializationResult().status != SEMAPHORE_OK ||
            m_mailboxes[index]->m_ready.initializationResult().status != SEMAPHORE_OK ||
            m_mailboxes[index]->m_requests.configurePool(config) != LockFreeQueueSuccess ||
            m_mailboxes[index]->m_requests.tryInit() != LockFreeQueueSuccess)
        {
            return false;
        }
    }
    return true;
}

size_t AccountServerState::pendingCount() const
{
    size_t count = m_requests.size() + m_completed.size();
    for (uint32_t index = 0; index < m_workers; ++index)
    {
        count += m_running[index] ? 1 : 0;
    }
    return count;
}

void AccountServerState::dispatch()
{
    std::shared_ptr<AccountServerRequest> completed;
    while (m_results.pop(&completed))
    {
        const uint32_t index = completed->m_workerIndex;
        if (index >= m_workers || m_running[index] != completed)
        {
            fail(NI_PROTOCOL_ERROR);
            return;
        }
        // 先保有结果再退还执行额度，分配失败由宿主统一停止，不能丢失已提交结果。
        m_completed.push_back(completed);
        m_activeEndpoints.erase(completed->m_origin.endpoint);
        m_running[index].reset();
        completed.reset();
        NetExecution::progress();
    }
    if (m_stop.load() || !m_databaseReady.load() || m_requests.empty())
    {
        return;
    }
    uint32_t freeWorkers = 0;
    for (uint32_t index = 0; index < m_workers; ++index)
    {
        freeWorkers += m_running[index] ? 0 : 1;
    }
    if (freeWorkers == 0)
    {
        return;
    }
    uint64_t earlier[64];
    size_t earlierCount = 0;
    for (auto item = m_requests.begin(); item != m_requests.end() && freeWorkers != 0;)
    {
        const std::shared_ptr<AccountServerRequest> request = *item;
        const uint64_t endpoint = request->m_origin.endpoint;
        bool first = true;
        for (size_t index = 0; index < earlierCount; ++index)
        {
            if (earlier[index] == endpoint)
            {
                first = false;
                break;
            }
        }
        if (first)
        {
            if (earlierCount == sizeof(earlier) / sizeof(earlier[0]))
            {
                fail(NI_LIMIT_EXCEEDED);
                return;
            }
            earlier[earlierCount++] = endpoint;
        }
        if (!first || m_activeEndpoints.count(endpoint) != 0)
        {
            ++item;
            continue;
        }
        const uint32_t operation = request->m_frame.m_messageType;
        const bool shortQuery = operation == ACCOUNT_QUERY_CHANNELS || operation == ACCOUNT_QUERY_STATE ||
            operation == ACCOUNT_REQUIRE_VIP || operation == ACCOUNT_QUERY_ORDER || request->m_cancelled.load();
        uint32_t selected = m_workers;
        // 短查询先使用保留执行者，普通执行者仍可承担短查询。
        if (shortQuery && !m_running[m_workers - 1])
        {
            selected = m_workers - 1;
        }
        else
        {
            for (uint32_t index = 0; index < m_workers; ++index)
            {
                if (!m_running[index] && (m_workers == 1 || index + 1 != m_workers))
                {
                    selected = index;
                    break;
                }
            }
        }
        if (selected == m_workers)
        {
            ++item;
            continue;
        }
        m_activeEndpoints.insert(endpoint);
        request->m_workerIndex = selected;
        m_running[selected] = request;
        const LockFreeQueueResult queued = m_mailboxes[selected]->m_requests.tryPush(request, true, false);
        if (queued != LockFreeQueueSuccess)
        {
            m_running[selected].reset();
            m_activeEndpoints.erase(endpoint);
            if (queued != LockFreeQueueBusy && queued != LockFreeQueueCapacityLimit && queued != LockFreeQueueResourceUnavailable)
            {
                fail(NI_NO_MEMORY);
            }
            NetExecution::deadline(1, 0);
            return;
        }
        item = m_requests.erase(item);
        --freeWorkers;
        NetExecution::progress();
        // committed为true时即使唤醒报错也不能重复signal；worker有限等待补查。
        const SemaphoreResult notified = m_mailboxes[selected]->m_ready.trySignal(true, false);
        if (!notified.committed)
        {
            fail(NI_INVALID_STATE, "mailbox_signal", notified.status, notified.nativeError);
            return;
        }
    }
}