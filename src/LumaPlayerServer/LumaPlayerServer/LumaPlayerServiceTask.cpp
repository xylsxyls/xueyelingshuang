#include "LumaPlayerServer.h"
#include "NetServerEnrollment.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include "CSystem/CSystemAPI.h"
#include <chrono>
#include <cstdio>

#include "Semaphore/SemaphoreAPI.h"
#include <new>

namespace
{
/** 播放器服务的本地事件等待宿主；只做唤醒，不创建线程或网络连接
    由NetExecution持有，网关通知及协议执行者停止后才释放
*/
class LumaServerExecution
{
public:
    /** 在线程启动前安装完整事件表；不得与其他执行者创建或配置并发
    @return NI_OK或配置错误
    */
    static int32_t configure();

private:
    /** 初始化空通知和事件代次，不创建业务线程
    */
    LumaServerExecution();

    /** 创建一个独立等待上下文
    @param [out] instance 成功交付所有权，失败为空
    @return 0或NI错误
    */
    static int32_t create(void** instance);

    /** 保存本线程宿主绑定，退出执行作用域时恢复
    @param [in] instance 当前借用上下文或空
    @return 先前借用上下文
    */
    static void* exchange(void* instance);

    /** 在检查业务队列之前取得事件代次
    @param [in] instance 有效等待上下文
    @return 当前通知代次
    */
    static uint64_t begin(void* instance);

    /** 只在检查工作期间没有新事件时等待；通知早到也能消费
    @param [in] instance 有效等待上下文
    @param [in] observed begin取得的代次
    @param [in] timeoutMs 协议及业务共同限定的最长毫秒数
    @return 0或NI错误，超时只要求重新检查工作
    */
    static int32_t wait(void* instance, uint64_t observed, uint32_t timeoutMs);

    /** 在工作发布后推进代次并合并通知；允许多生产者
    @param [in] instance 有效等待上下文，必须存活到本次调用返回
    */
    static void wake(void* instance);

    /** 全部借用者退出后释放上下文
    @param [in] instance 待释放上下文或空
    @return 0
    */
    static int32_t destroy(void* instance);

private:
    // 计数通知保存早到唤醒，不依赖事件登记时机。
    Semaphore m_wake;
    // 业务发布和等待之间的观察代次，64位无符号自然回绕。
    std::atomic<uint64_t> m_generation;
    // 至多一项待发布或已发布提示；消费者取得许可后清除。
    std::atomic<bool> m_notified;
    // 系统通知失败保留为可观察故障，不伪装成普通超时。
    std::atomic<bool> m_failed;
};
// 宿主只在协议执行者线程切换；不拥有指向的对象。
#ifdef _MSC_VER
static __declspec(thread) void* s_lumaExecution = nullptr;
#else
static thread_local void* s_lumaExecution = nullptr;
#endif

LumaServerExecution::LumaServerExecution() :
m_generation(0), m_notified(false), m_failed(false)
{

}

int32_t LumaServerExecution::configure()
{
    NetHostExecutionFunctions functions = {};
    functions.create = &LumaServerExecution::create;
    functions.exchange = &LumaServerExecution::exchange;
    functions.begin = &LumaServerExecution::begin;
    functions.wait = &LumaServerExecution::wait;
    functions.wake = &LumaServerExecution::wake;
    functions.destroy = &LumaServerExecution::destroy;
    return NetExecution::configure(functions);
}

int32_t LumaServerExecution::create(void** instance)
{
    *instance = nullptr;
    LumaServerExecution* execution = new (std::nothrow) LumaServerExecution;
    if (execution == nullptr)
    {
        return NI_NO_MEMORY;
    }
    if (execution->m_wake.initializationResult().status != SEMAPHORE_OK)
    {
        delete execution;
        return NI_INVALID_STATE;
    }
    *instance = execution;
    return NI_OK;
}

void* LumaServerExecution::exchange(void* instance)
{
    void* previous = s_lumaExecution;
    s_lumaExecution = instance;
    return previous;
}

uint64_t LumaServerExecution::begin(void* instance)
{
    LumaServerExecution& execution = *static_cast<LumaServerExecution*>(instance);
    const SemaphoreResult drained = execution.m_wake.waitResult(0);
    if (drained.committed)
    {
        execution.m_notified.store(false);
    }
    else if (drained.status != SEMAPHORE_TIMEOUT)
    {
        execution.m_failed.store(true);
    }
    return execution.m_generation.load();
}

int32_t LumaServerExecution::wait(void* instance, uint64_t observed, uint32_t timeoutMs)
{
    LumaServerExecution& execution = *static_cast<LumaServerExecution*>(instance);
    if (execution.m_failed.load())
    {
        return NI_INVALID_STATE;
    }
    if (timeoutMs == 0 || execution.m_generation.load() != observed)
    {
        return NI_OK;
    }
    const SemaphoreResult result = execution.m_wake.waitResult(timeoutMs);
    if (result.committed)
    {
        // 下一轮仍先begin再查队列；与清标记重叠的通知已由代次和队列状态保留。
        execution.m_notified.store(false);
    }
    return result.status == SEMAPHORE_OK || result.status == SEMAPHORE_TIMEOUT ? NI_OK : NI_INVALID_STATE;
}

void LumaServerExecution::wake(void* instance)
{
    LumaServerExecution& execution = *static_cast<LumaServerExecution*>(instance);
    execution.m_generation.fetch_add(1);
    if (!execution.m_notified.exchange(true))
    {
        const SemaphoreResult result = execution.m_wake.trySignal(true, false);
        if (!result.committed || result.status != SEMAPHORE_OK)
        {
            execution.m_failed.store(true);
        }
    }
}

int32_t LumaServerExecution::destroy(void* instance)
{
    delete static_cast<LumaServerExecution*>(instance);
    return NI_OK;
}
}

int32_t LumaPlayerServiceTask::configureExecution()
{
    return LumaServerExecution::configure();
}

LumaPlayerServiceTask::LumaPlayerServiceTask(int32_t pid, bool lowMemory) :
m_gatewayPid(pid),
m_lowMemory(lowMemory),
m_stop(false),
m_done(false),
m_error(NI_OK),
m_generationClosed(false)
{

}

void LumaPlayerServiceTask::stopTask()
{
    m_stop.store(true);
}

bool LumaPlayerServiceTask::done() const
{
    return m_done.load();
}

int32_t LumaPlayerServiceTask::error() const
{
    return m_error.load();
}

bool LumaPlayerServiceTask::isAccountRequest(uint32_t operation)
{
    return (operation >= ACCOUNT_REGISTER_PASSWORD && operation <= ACCOUNT_QUERY_CHANNELS) ||
        operation == ACCOUNT_VERIFY_PASSWORD_SMS || operation == ACCOUNT_RESET_PASSWORD;
}

void LumaPlayerServiceTask::onServiceReady(uint64_t endpoint)
{
    std::printf("LUMA_SERVICE_READY endpoint=%llu product=101 pid=%u\n", static_cast<unsigned long long>(endpoint), CSystem::currentProcessPid());
    std::fflush(stdout);
}

bool LumaPlayerServiceTask::onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin)
{
    if (frame.m_kind == NI_REQUEST && !isAccountRequest(frame.m_messageType))
    {
        NetInterfaceFrame reply = frame;
        reply.m_kind = NI_RESPONSE;
        uint8_t bytes[16];
        uint32_t required = 0;
        if (NetInterfaceRpc::encode(NI_RESPONSE, NI_RPC_FAILED, 0, nullptr, 0, bytes, sizeof(bytes), required) != NI_OK)
        {
            m_generationClosed = true;
            return true;
        }
        reply.m_payload = bytes;
        reply.m_payloadSize = required;
        const int32_t sent = m_service->send(reply);
        if (sent != NI_OK && sent != NI_LIMIT_EXCEEDED)
        {
            m_generationClosed = true;
        }
        return sent != NI_LIMIT_EXCEEDED;
    }
    return m_proxy->accept(frame, origin);
}

void LumaPlayerServiceTask::onServiceClosed(int32_t reason)
{
    std::fprintf(stderr, "LUMA_SERVICE_CLOSED reason=%d\n", reason);
    m_generationClosed = true;
}

void LumaPlayerServiceTask::doTask()
{
    NetExecution execution;
    NetExecutionScope hostScope(execution);
    NetSenderExecutionScope executionScope(execution);
    if (execution.status() != NI_OK)
    {
        m_error.store(execution.status());
        m_done.store(true);
        return;
    }
    bool receiving = false;
    bool callbackRegistered = false;
    try
    {
        // 生命周期由本Task独占；登记失败不能关闭其他模块已有的接收器。
        ProcessWork& work = ProcessWork::instance();
        ProcessWorkConfig ipc;
        bool prepared = work.canStartExclusiveReceive();
        const char* phase = "ipc_owner";
        if (prepared && m_lowMemory)
        {
            phase = "ipc_config";
            // 保留库的物理内存比例保护，收包、发送映射使用相同的最低余量。
            ipc.m_receiveMemory.m_reserveBytes = 128ULL * 1024 * 1024;
            ipc.m_postMemory.m_reserveBytes = ipc.m_receiveMemory.m_reserveBytes;
            prepared = ipc.m_receiveMemory.setLocalQueueLimitMB(4) &&
                ipc.m_receiveMemory.setReceiveBatchPool(ipc.m_receiveMemory.m_receiveBatchBytes, 4 * 1024 * 1024, 2) &&
                ipc.setSendMappingReserve(ipc.m_receiveMemory.m_reserveBytes, ipc.m_receiveMemory.m_reservePercent) &&
                work.configure(ipc);
        }
        if (prepared)
        {
            phase = "ipc_register";
            callbackRegistered = work.addProcessReceiveCallback(&m_inbox);
        }
        if (callbackRegistered)
        {
            phase = "ipc_init_receive";
            // 16452含IPC头，缩小块数时仍须容纳完整网关帧。
            receiving = m_lowMemory ? work.initReceive(16452, 16, 0, 16, 60, 7) : work.initReceive(16452, 64);
        }
        if (!receiving)
        {
            uint64_t physical = 0, available = 0, addressSpace = 0;
            const bool measured = CSystem::queryMemoryAvailability(physical, available, addressSpace);
            std::fprintf(stderr, "LUMA_SERVICE_INIT_FAILED phase=%s low_memory=%u memory_known=%u physical_bytes=%llu available_bytes=%llu\n",
                phase, m_lowMemory ? 1u : 0u, measured ? 1u : 0u,
                static_cast<unsigned long long>(physical), static_cast<unsigned long long>(available));
            m_error.store(NI_INVALID_STATE);
        }
        else
        {
            std::printf("LUMA_SERVICE_IPC low_memory=%u initial_blocks=%d payload_limit=%d\n",
                m_lowMemory ? 1u : 0u, work.receiveBufferCount(), work.receivePayloadLimit());
            std::fflush(stdout);
        }
        auto retryAt = std::chrono::steady_clock::now();
        while (receiving && !m_stop.load())
        {
            execution.begin();
            if (!m_service && std::chrono::steady_clock::now() >= retryAt)
            {
                int32_t selectedPid = 0;
                const int32_t selected = NetSenderService::findGateway(m_gatewayPid, selectedPid);
                if (selected != NI_OK && selected != NI_NOT_FOUND)
                {
                    std::fprintf(stderr, "Gateway lease lookup failed; reason=%d\n", selected);
                    m_error.store(selected);
                    break;
                }
                if (selected == NI_OK)
                {
                    m_generationClosed = false;
                    m_service.reset(new NetSenderService(m_inbox));
                    m_proxy.reset(new NetSenderServiceProxy(*m_service));
                    const int32_t connected = m_service->connectManaged(selectedPid, LUMA_PLAYER_PRODUCT,
                        NetServerEnrollment::proof, nullptr, this, 32, 1, 256);
                    if (connected != NI_OK)
                    {
                        std::fprintf(stderr, "LUMA_SERVICE_CONNECT_FAILED reason=%d\n", connected);
                        m_service->shutdown();
                        m_proxy.reset();
                        m_service.reset();
                    }
                }
                retryAt = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
            }
            if (m_service)
            {
                const bool running = m_service->poll();
                if (running && !m_generationClosed)
                {
                    m_proxy->poll();
                }
                if (!running || m_generationClosed || !m_proxy->valid())
                {
                    m_service->shutdown();
                    m_proxy.reset();
                    m_service.reset();
                }
            }
            const int32_t waited = execution.wait(20);
            if (waited == NI_NEED_MORE)
            {
                CSystem::sleepPrecise(execution.remainingWaitMs(2));
            }
            else if (waited != NI_OK)
            {
                m_error.store(waited);
                break;
            }
        }
    }
    catch (...)
    {
        m_error.store(NI_NO_MEMORY);
    }
    if (m_service)
    {
        m_service->shutdown();
    }
    m_proxy.reset();
    m_service.reset();
    if (callbackRegistered)
    {
        // 初始化失败也移除已登记的借用回调，防止任务析构后仍留下悬空收件箱。
        while (!ProcessWork::instance().uninitReceiveCallback(&m_inbox))
        {
            // 回调借用尚未归还时保留收件箱；不能带悬空指针退出Task。
            CSystem::sleepPrecise(1);
        }
    }
    m_done.store(true);
}