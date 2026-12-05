#include "NetClientTaskShutdownTest.h"
#include "NetClientTestHost.h"
#include "NetClientSupervisorTest.h"
#include "../../NetClientManager/NetClientManager/NetClientGatewayChild.h"
#include "CSystem/CSystemAPI.h"
#include <cstdio>
#include <thread>

ClientShutdownThreadTag::Type ClientShutdownThreadTag::m_member = nullptr;
ClientShutdownChildTag::Type ClientShutdownChildTag::m_member = nullptr;

template<class Tag, typename Tag::Type Member>
const typename Tag::Type ClientShutdownMember<Tag, Member>::m_value = (Tag::m_member = Member);

template struct ClientShutdownMember<ClientShutdownThreadTag, &NetClientManager::m_thread>;
template struct ClientShutdownMember<ClientShutdownChildTag, &NetClientManager::m_child>;

ClientShutdownTask::ClientShutdownTask(bool loop, bool blocked) :
m_entered(false),
m_completed(false),
m_finishAllowed(false),
m_rescue(false),
m_cleaning(false),
m_stops(0),
m_runs(0),
m_iterations(0),
m_loop(loop),
m_blocked(blocked)
{

}

void ClientShutdownTask::doTask()
{
    ++m_runs;
    m_entered.store(true);
    if (!m_blocked)
    {
        m_completed.store(true);
        return;
    }
    const uint64_t until = CSystem::monotonicMilliseconds() + 5000;
    if (m_loop)
    {
        while (m_stops.load() == 0 && !m_rescue.load() && CSystem::monotonicMilliseconds() < until)
        {
            ++m_iterations;
            CSystem::Sleep(1);
        }
    }
    m_cleaning.store(true);
    while (!m_finishAllowed.load() && !m_rescue.load() && CSystem::monotonicMilliseconds() < until)
    {
        CSystem::Sleep(1);
    }
    if (!m_finishAllowed.load())
    {
        m_rescue.store(true);
    }
    m_completed.store(true);
}

void ClientShutdownTask::stopTask()
{
    ++m_stops;
}

/** 有界等候真实线程的准备状态，不修改任务停止标记
@param [in] thread 实际工作线程强引用
@param [in] executed true等待首个网关任务返回，false等待它开始执行
@return 八秒内观察到所需状态时true
*/
static bool ClientShutdownWaitGateway(const std::shared_ptr<CTaskThread>& thread, bool executed)
{
    const uint64_t until = CSystem::monotonicMilliseconds() + 8000;
    do
    {
        const CTaskThreadStatistics statistics = thread->statistics();
        if (executed ? statistics.m_executed == 1 : statistics.m_currentLevel == 1)
        {
            return CSystem::monotonicMilliseconds() < until;
        }
        CSystem::Sleep(1);
    } while (CSystem::monotonicMilliseconds() < until);
    return false;
}

int RunNetClientOwnedTaskHost(bool loop, bool run, const std::string& cache)
{
    NetClientManager& manager = NetClientManager::instance();
    if (manager.init(ClientTestManagerArguments({"--protocol=3", "--address=127.0.0.1", "--port=1",
        "--seeds=127.0.0.1:1", "--cache-file=" + cache, "--run-for-ms=30000"})) != 0)
    {
        manager.uninit();
        return 1;
    }
    const uint32_t id = manager.*ClientShutdownThreadTag::m_member;
    const std::shared_ptr<CTaskThread> thread = CTaskThreadManager::instance().getThreadInterface(id);
    std::shared_ptr<ClientShutdownTask> current(new ClientShutdownTask(loop, true));
    std::shared_ptr<ClientShutdownTask> queued(new ClientShutdownTask(false, false));
    bool passed = thread && ClientShutdownWaitGateway(thread, false) &&
        thread->stopCurTask().m_status == CTaskThreadOk && ClientShutdownWaitGateway(thread, true);
    // 真实网关doTask已返回后才发布测试任务，准备阶段stopCurTask不会误通知current。
    if (passed)
    {
        passed = thread->tryPostTaskResult(current, 1, true, false).m_committed;
    }
    const uint64_t enteredDeadline = CSystem::monotonicMilliseconds() + 8000;
    while (passed && !current->m_entered.load() && CSystem::monotonicMilliseconds() < enteredDeadline)
    {
        CSystem::Sleep(1);
    }
    passed = passed && current->m_entered.load() && !current->m_completed.load() &&
        thread->tryPostTaskResult(queued, 1, true, false).m_committed;
    if (!passed)
    {
        current->m_rescue.store(true);
        manager.uninit();
        return 1;
    }
    std::atomic<bool> returned(false);
    std::atomic<bool> observed(false);
    /** 观察生产关闭行为，只解除测试工作/清理门，不代替生产stopTask
    */
    std::thread coordinator([&]()
    {
        const uint64_t deadline = CSystem::monotonicMilliseconds() + 2000;
        while (CSystem::monotonicMilliseconds() < deadline &&
            (thread->statistics().m_accepting || current->m_stops.load() == 0 || !current->m_cleaning.load()))
        {
            CSystem::Sleep(1);
        }
        bool valid = CSystem::monotonicMilliseconds() < deadline &&
            !thread->statistics().m_accepting && current->m_stops.load() != 0 &&
            current->m_cleaning.load() && !returned.load() && !current->m_completed.load() &&
            queued->m_runs.load() == 0;
        const uint32_t iterations = current->m_iterations.load();
        const uint64_t heldUntil = CSystem::monotonicMilliseconds() + 100;
        while (valid && CSystem::monotonicMilliseconds() < heldUntil)
        {
            valid = !returned.load() && !current->m_completed.load() &&
                queued->m_runs.load() == 0 && current->m_iterations.load() == iterations;
            CSystem::Sleep(1);
        }
        observed.store(valid);
        if (!valid)
        {
            current->m_rescue.store(true);
        }
        current->m_finishAllowed.store(true);
    });
    int result = 1;
    bool closed = false;
    try
    {
        manager.stop();
        result = run ? manager.run() : 0;
        if (!loop && !run)
        {
            // 单次本机停机时保持宿主进程存活，验证失败之后仍可撤销同一 READY。
            NetSenderGatewaySupervisor observer;
            NetSenderGatewayRuntime runtime = {};
            const auto& child = manager.*ClientShutdownChildTag::m_member;
            passed = child && observer.open(false) == NI_OK && child->publish(true, true) == NI_OK &&
                observer.query(runtime) == NI_OK && (runtime.m_flags & 8) != 0 && passed;
            NetClientSupervisorTestSystem::m_rejectSnapshotCommit = true;
            const bool first = manager.uninit();
            const bool second = manager.uninit();
            NetClientSupervisorTestSystem::m_rejectSnapshotCommit = false;
            passed = !first && !second && thread->statistics().m_exited && observer.query(runtime) == NI_OK &&
                (runtime.m_flags & 8) != 0 && passed;
            closed = manager.uninit();
            passed = observer.query(runtime) == NI_OK && (runtime.m_flags & 8) == 0 && passed;
        }
        else
        {
            closed = manager.uninit();
        }
    }
    catch (...)
    {
        passed = false;
        current->m_rescue.store(true);
    }
    returned.store(true);
    current->m_finishAllowed.store(true);
    coordinator.join();
    passed = passed && result == 0 && closed && observed.load() &&
        current->m_stops.load() != 0 && current->m_completed.load() && !current->m_rescue.load() &&
        queued->m_runs.load() == 0 && thread->statistics().m_exited &&
        !CTaskThreadManager::instance().getThreadInterface(id) && CTaskThreadManager::instance().count() == 0;
    std::printf("OWNED_TASK_STOP loop=%d run=%d stops=%u queued=%u observed=%d completed=%d result=%s\n",
        loop ? 1 : 0, run ? 1 : 0, current->m_stops.load(), queued->m_runs.load(),
        observed.load() ? 1 : 0, current->m_completed.load() ? 1 : 0, passed ? "PASS" : "FAIL");
    return passed ? 0 : 1;
}