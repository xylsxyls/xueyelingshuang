#include "NetWorkWorker.h"
#include "NetWorkClientState.h"
#include <thread>
#ifdef __EMSCRIPTEN__
#include <chrono>
#else
#include "CSystem/CSystemAPI.h"
#endif
#include <algorithm>

std::map<uint32_t, std::weak_ptr<NetWorkWorker>> NetWorkWorker::s_workers;
std::unique_ptr<NetWorkWorkerConfig[]> NetWorkWorker::s_configs;
uint32_t NetWorkWorker::s_count = 4;
uint32_t NetWorkWorker::s_next = 0;
std::atomic<NetWorkThreadRegistration*> NetWorkThreadRegistration::s_pending(nullptr);

NetWorkThreadRegistration::NetWorkThreadRegistration() :
m_id(0),
m_next(nullptr)
{

}

NetWorkWorkerCall::NetWorkWorkerCall(const std::function<int32_t()>& action) :
m_action(&action),
m_done(false),
m_result(NI_INVALID_STATE)
{

}

NetWorkWorker::NetWorkWorker(const NetWorkWorkerConfig& config) :
m_config(config),
m_execution(nullptr),
m_waking(0),
m_fallbackSignal(config.m_fallbackSignal),
m_fallbackNotified(false),
m_waitError(NI_OK),
m_commands(false),
m_thread(new NetWorkThreadRegistration()),
m_owner(0),
m_invoking(0),
m_stopping(false),
m_slot(UINT32_MAX)
{

}

NetWorkWorker::~NetWorkWorker()
{

}

int32_t NetWorkThreadRegistration::start(const std::shared_ptr<const CTaskThreadConfig>& config)
{
    collect();
    CTaskThreadManager& manager = CTaskThreadManager::instance();
    const CTaskThreadResult created = config ? manager.initialize(*config, m_id) : manager.initialize(m_id);
    if (created.m_status != CTaskThreadOk)
    {
        return NetWorkTaskStatus(created.m_status);
    }
    m_executor = manager.getThreadInterface(m_id);
    return m_executor ? NI_OK : NI_LIMIT_EXCEEDED;
}

int32_t NetWorkThreadRegistration::finish()
{
    if (m_id == 0)
    {
        return NI_OK;
    }
    if (m_executor)
    {
        // 独占任务已被通知停止，直接排空线程，无需首先借用共享登记表的保护记录。
        const CTaskThreadResult joined = m_executor->waitForEnd();
        if (joined.m_status != CTaskThreadOk)
        {
            return NetWorkTaskStatus(joined.m_status);
        }
        m_executor.reset();
    }
    const CTaskThreadResult removed = CTaskThreadManager::instance().waitForEnd(m_id);
    if (removed.m_status != CTaskThreadOk && removed.m_status != CTaskThreadNotFound)
    {
        return NetWorkTaskStatus(removed.m_status);
    }
    m_id = 0;
    return NI_OK;
}

void NetWorkThreadRegistration::defer(std::unique_ptr<NetWorkThreadRegistration>& registration)
{
    if (!registration || registration->m_id == 0)
    {
        return;
    }
    NetWorkThreadRegistration* entry = registration.release();
    entry->m_next = s_pending.load();
    while (!s_pending.compare_exchange_weak(entry->m_next, entry))
    {
    }
}

void NetWorkThreadRegistration::collect()
{
    // 无调用方句柄的启动失败和兜底析构交回预留记录；每次取走自己的批次，每个编号只试一次。
    NetWorkThreadRegistration* next = s_pending.exchange(nullptr);
    while (next)
    {
        std::unique_ptr<NetWorkThreadRegistration> entry(next);
        next = entry->m_next;
        if (entry->finish() != NI_OK)
        {
            defer(entry);
        }
    }
}

int32_t NetWorkWorker::configure(uint32_t count)
{
    if (count == 0 || count == UINT32_MAX)
    {
        return NI_INVALID_ARGUMENT;
    }
    if (!s_workers.empty())
    {
        return NI_INVALID_STATE;
    }
    s_count = count;
    s_next = 0;
    return NI_OK;
}

int32_t NetWorkWorker::configure(uint32_t count, const NetWorkWorkerConfig& parallel, const NetWorkWorkerConfig& serial)
{
    try
    {
        std::unique_ptr<NetWorkWorkerConfig[]> next(new NetWorkWorkerConfig[2]{parallel, serial});
        for (size_t i = 0; i < 2; ++i)
        {
            if (next[i].m_thread)
            {
                next[i].m_thread = std::make_shared<CTaskThreadConfig>(*next[i].m_thread);
            }
            const NetWorkWorkerConfig& config = next[i];
            if (config.m_maximumClients < -1 || !config.m_commandBudget || !config.m_idleWaitMs || config.m_idleWaitMs > INT32_MAX ||
                !config.m_fallbackWaitMs || config.m_fallbackWaitMs > INT32_MAX)
            {
                return NI_INVALID_ARGUMENT;
            }
            LockFreeQueue<NetWorkWorkerCall*> probe(false);
            const LockFreeQueueResult configured = config.m_commands.apply(probe);
            const int32_t checked = NetResourceStatus::queue(configured == LockFreeQueueSuccess ? probe.tryInit() : configured);
            if (checked != NI_OK)
            {
                return checked;
            }
            Semaphore signal(config.m_fallbackSignal);
            const int32_t wakeStatus = NetWorkWakeStatus(signal.initializationResult().status);
            if (wakeStatus != NI_OK)
            {
                return wakeStatus;
            }
        }
        const int32_t result = configure(count);
        if (result == NI_OK)
        {
            s_configs.swap(next);
        }
        return result;
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

std::shared_ptr<NetWorkWorker> NetWorkWorker::acquire(bool parallel, int32_t& status)
{
    try
    {
        status = NI_OK;
        const uint32_t index = parallel ? s_next : s_count;
        if (parallel)
        {
            s_next = index + 1 == s_count ? 0 : index + 1;
        }
        // 先登记空槽；宿主 create 或资源策略在构造期间重入时，不能替换正在应用的配置。
        auto slot = s_workers.lower_bound(index);
        if (slot != s_workers.end() && slot->first == index)
        {
            std::shared_ptr<NetWorkWorker> existing = slot->second.lock();
            if (existing && !existing->m_stopping.load())
            {
                return existing;
            }
            status = NI_INVALID_STATE;
            return std::shared_ptr<NetWorkWorker>();
        }
        slot = s_workers.emplace_hint(slot, index, std::weak_ptr<NetWorkWorker>());
        std::shared_ptr<NetWorkWorker> worker;
        try
        {
            worker = std::make_shared<NetWorkWorker>(s_configs ? s_configs[parallel ? 0 : 1] : NetWorkWorkerConfig());
        }
        catch (...)
        {
            s_workers.erase(slot);
            throw;
        }
        worker->m_slot = index;
        // 客户端持有一份独立的共享租约。任务另持 worker 的强引用，最后一个客户端负责合作停止。
        /** 最后一个客户端租约释放时合作停止捕获的执行者并撤销槽位
        @param [in] 未命名指针 租约传入的借用地址；使用捕获的强引用定位实际执行者
        @return 无返回值，未完成的线程登记转交延迟回收
        */
        std::shared_ptr<NetWorkWorker> lease(worker.get(), [worker](NetWorkWorker*) {
            worker->stopTask();
            if (worker->m_thread->finish() != NI_OK)
            {
                NetWorkThreadRegistration::defer(worker->m_thread);
            }
            s_workers.erase(worker->m_slot);
        });
        status = worker->start(worker);
        if (status != NI_OK)
        {
            return std::shared_ptr<NetWorkWorker>();
        }
        slot->second = lease;
        return lease;
    }
    catch (...)
    {
        status = NI_NO_MEMORY;
        return std::shared_ptr<NetWorkWorker>();
    }
}

int32_t NetWorkWorker::release(std::shared_ptr<NetWorkWorker>& worker)
{
    if (worker && worker.unique())
    {
        worker->stopTask();
        const int32_t status = worker->m_thread->finish();
        if (status != NI_OK)
        {
            return status;
        }
    }
    worker.reset();
    return NI_OK;
}

int32_t NetWorkWorker::start(const std::shared_ptr<NetWorkWorker>& task)
{
    const int32_t wakeStatus = NetWorkWakeStatus(m_fallbackSignal.initializationResult().status);
    if (wakeStatus != NI_OK)
    {
        return wakeStatus;
    }
    const LockFreeQueueResult configured = m_config.m_commands.apply(m_commands);
    const int32_t initialized = NetResourceStatus::queue(configured == LockFreeQueueSuccess ? m_commands.tryInit() : configured);
    if (initialized != NI_OK)
    {
        return initialized;
    }
    const int32_t created = m_thread->start(m_config.m_thread);
    if (created != NI_OK)
    {
        return created;
    }
    const CTaskThreadResult posted = m_thread->m_executor->tryPostTaskResult(task, 1, true, false);
    return posted.m_committed ? NI_OK : NetWorkTaskStatus(posted.m_status);
}

bool NetWorkWorker::onOwner() const
{
    return m_owner.load(std::memory_order_acquire) == NetWorkClientOpaque::currentThreadId();
}

int32_t NetWorkWorker::invoke(const std::function<int32_t()>& action)
{
    if (onOwner())
    {
        return NI_INVALID_STATE;
    }
    m_invoking.fetch_add(1);
    if (m_stopping.load())
    {
        m_invoking.fetch_sub(1);
        wake();
        return NI_INVALID_STATE;
    }
    NetWorkWorkerCall call(action);
    const LockFreeQueueResult queued = m_commands.tryPushAndFence(&call, true, false);
    if (queued != LockFreeQueueSuccess)
    {
        m_invoking.fetch_sub(1);
        wake();
        return NetResourceStatus::queue(queued);
    }
    wake();
    // 仅创建/连接/销毁走此等待；正常send/post没有等待对象和完成票据。
    while (!call.m_done.load(std::memory_order_acquire))
    {
        std::this_thread::yield();
    }
    m_invoking.fetch_sub(1);
    wake();
    return call.m_result;
}

int32_t NetWorkWorker::prepareClient()
{
    if (m_waitError != NI_OK)
    {
        return m_waitError;
    }
    const int32_t status = m_execution.load()->status();
    if (status != NI_OK)
    {
        return status;
    }
    try
    {
        if (m_config.m_maximumClients >= 0 && m_clients.size() >= static_cast<uint64_t>(m_config.m_maximumClients))
        {
            return NI_LIMIT_EXCEEDED;
        }
        if (m_clients.size() == m_clients.capacity())
        {
            size_t available = m_clients.max_size() - m_clients.size();
            if (m_config.m_maximumClients >= 0)
            {
                const uint64_t remaining = static_cast<uint64_t>(m_config.m_maximumClients) - m_clients.size();
                if (remaining < available)
                {
                    available = static_cast<size_t>(remaining);
                }
            }
            if (available == 0)
            {
                return NI_NO_MEMORY;
            }
            const size_t grow = m_clients.empty() ? 1 : (std::min)(m_clients.size(), available);
            m_clients.reserve(m_clients.size() + grow);
        }
        return NI_OK;
    }
    catch (...)
    {
        return NI_NO_MEMORY;
    }
}

void NetWorkWorker::add(NetWorkClientOpaque* client, bool cleanupOnly)
{
    m_clients.push_back(client);
    client->m_cleanupOnly = cleanupOnly;
    client->m_owner = m_owner.load(std::memory_order_relaxed);
    client->m_running = true;
}

void NetWorkWorker::wake()
{
    if (!m_fallbackNotified.exchange(true))
    {
        const SemaphoreResult signalled = m_fallbackSignal.trySignal(true, false);
        if (!signalled.committed)
        {
            m_fallbackNotified.store(false);
        }
    }
    // 顺序一致的计数和指针保证 owner 观察到借用，或本次调用观察到空指针。
    m_waking.fetch_add(1);
    NetExecution* execution = m_execution.load();
    if (execution)
    {
        execution->wake();
    }
    m_waking.fetch_sub(1);
}

void NetWorkWorker::stopTask()
{
    m_stopping.store(true);
    wake();
}

void NetWorkWorker::failWait(int32_t error)
{
    if (m_waitError == NI_OK)
    {
        m_waitError = error;
        // 后续通知只使用本地信号量，已借出的 wake 在执行者析构前收敛。
        m_execution.store(nullptr);
        for (auto client : m_clients)
        {
            client->m_submission.close(error);
        }
    }
}

void NetWorkWorker::doTask()
{
    NetExecution execution;
    NetExecutionScope scope(execution);
    m_execution.store(&execution);
    m_owner.store(NetWorkClientOpaque::currentThreadId(), std::memory_order_release);
    for (;;)
    {
        if (m_waitError == NI_OK)
        {
            execution.begin();
            const int32_t status = execution.status();
            if (status < 0)
            {
                failWait(status);
            }
        }
        else
        {
            execution.beginLocal();
        }
        NetWorkWorkerCall* call = nullptr;
        // 有限轮次是调度量子，不是接纳上限，避免生命周期命令饿死收发。
        for (uint32_t turn = 0; turn < m_config.m_commandBudget && m_commands.popReady(&call); ++turn)
        {
            try { call->m_result = (*call->m_action)(); }
            catch (...)
            {
                call->m_result = NI_INVALID_STATE;
            }
            call->m_done.store(true, std::memory_order_release);
        }
        bool notified = m_commands.possiblyReady();
        for (size_t index = 0; index < m_clients.size();)
        {
            NetWorkClientOpaque* client = m_clients[index];
            notified = client->m_notified.exchange(false, std::memory_order_acq_rel) || notified;
            // 与生产者发布后再检查通知的屏障配对，禁止双方都观察不到对方的更新。
            std::atomic_thread_fence(std::memory_order_seq_cst);
            if (m_stopping.load(std::memory_order_acquire))
            {
                client->m_submission.close(NI_CANCELLED);
            }
            const int32_t result = NetPeer::instance().clientPoll(client->m_peer);
            if (result < 0)
            {
                client->m_submission.close(result);
            }
            if (result == NI_OK)
            {
                // 活动表只由本线程轮询，无跨会话顺序约定；移除时无需平移其余指针。
                m_clients[index] = m_clients.back();
                m_clients.pop_back();
                client->m_owner = 0;
                // 移出容器后最后一次访问，生命周期owner可随后投递销毁命令。
                client->m_running.store(false, std::memory_order_release);
            }
            else
            {
                ++index;
            }
        }
        if (m_stopping.load() && m_invoking.load() == 0 && m_clients.empty() && !m_commands.possiblyReady())
        {
            break;
        }
        if (!notified)
        {
            const int32_t waited = m_waitError == NI_OK ? execution.wait(m_config.m_idleWaitMs) : NI_NEED_MORE;
            if (waited != NI_OK)
            {
                if (waited < 0)
                {
                    failWait(waited);
                    continue;
                }
                const uint32_t timeout = execution.remainingWaitMs(m_config.m_fallbackWaitMs);
                const SemaphoreResult local = m_fallbackSignal.waitResult(timeout);
                // 与生产者的 exchange 配对，清除合并标志后下一轮重新检查命令、会话及停止状态。
                m_fallbackNotified.exchange(false);
                if (local.status != SEMAPHORE_OK && local.status != SEMAPHORE_TIMEOUT)
                {
                    failWait(NetWorkWakeStatus(local.status));
                    // 本地等待本身失败时短暂退避，保留处理已接纳命令和有序关闭的机会。
#ifdef __EMSCRIPTEN__
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
#else
                    CSystem::Sleep(1);
#endif
                }
            }
        }
    }
    m_owner.store(0, std::memory_order_release);
    m_execution.store(nullptr);
    while (m_waking.load() != 0)
    {
        std::this_thread::yield();
    }
}

int32_t NetWorkTaskStatus(CTaskThreadStatus status)
{
    switch (status)
    {
    case CTaskThreadOk:
    {
        return NI_OK;
    }
    case CTaskThreadInvalid:
    {
        return NI_INVALID_ARGUMENT;
    }
    case CTaskThreadNoMemory:
    {
        return NI_NO_MEMORY;
    }
    case CTaskThreadCapacity:
    case CTaskThreadSequenceExhausted:
    case CTaskThreadResourceUnavailable:
    {
        return NI_LIMIT_EXCEEDED;
    }
    case CTaskThreadUnsupported:
    {
        return NI_NOT_SUPPORTED;
    }
    default:
    {
        return NI_INVALID_STATE;
    }
    }
}

int32_t NetWorkWakeStatus(SemaphoreStatus status)
{
    switch (status)
    {
    case SEMAPHORE_OK:
    {
        return NI_OK;
    }
    case SEMAPHORE_INVALID:
    {
        return NI_INVALID_ARGUMENT;
    }
    case SEMAPHORE_NO_MEMORY:
    {
        return NI_NO_MEMORY;
    }
    case SEMAPHORE_CAPACITY:
    {
        return NI_LIMIT_EXCEEDED;
    }
    case SEMAPHORE_UNSUPPORTED:
    {
        return NI_NOT_SUPPORTED;
    }
    default:
    {
        return NI_INVALID_STATE;
    }
    }
}