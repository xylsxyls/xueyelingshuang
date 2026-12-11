#include "SplitViewerAccountTask.h"
#include "SplitViewerDeviceHelper.h"
#include "CSystem/CSystemAPI.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include "LogManager/LogManagerAPI.h"
#include "NetSender/NetSenderAPI.h"
#include <algorithm>
#include <limits>
#include <stdexcept>

SplitViewerAccountTask::SplitViewerAccountTask(const SplitViewerCoreAccountConfig& config, uint32_t pollMs,
    const QString& deviceFile) :
m_deviceFile(deviceFile),
m_config(config),
m_pollMs(pollMs),
m_commands(false),
m_states(false),
m_snapshotCommand(0),
m_submitted(0),
m_revision(0),
m_seenExit(false),
m_exit(false)
{
    initMailboxes();
}

void SplitViewerAccountTask::stopTask()
{
    m_exit.store(true);
    // 仅作提前唤醒；系统提示失败仍由有限wait观察停止，不在StopTask抛异常。
    m_wake.trySignal();
}

void SplitViewerAccountTask::initMailboxes()
{
    LockFreeQueuePoolConfig queue;
    queue.initialCapacity = (static_cast<size_t>(m_config.m_maxEvents) + 1) * 2;
    queue.maximumCapacity = static_cast<int64_t>(queue.initialCapacity);
    queue.maximumProducers = m_config.m_eventProducers;
    LockFreeMapConfig snapshots;
    snapshots.nodes.initialCapacity = 1;
    snapshots.nodes.maximumCapacity = 1;
    snapshots.nodes.blockRecordLimit = 1;
    snapshots.values.initialCapacity = m_config.m_maxEvents;
    snapshots.values.maximumCapacity = m_config.m_maxEvents;
    snapshots.values.blockRecordLimit = 1;
    snapshots.operationRecordLimit = m_config.m_eventProducers;
    snapshots.maintenanceBudget = m_config.m_maxEvents;
    if (m_commands.configurePool(queue) != LockFreeQueueSuccess || m_commands.tryInit() != LockFreeQueueSuccess ||
        m_states.lockFreeMapConfigure(snapshots) != LOCK_FREE_MAP_OK)
    {
        throw std::runtime_error("Account mailbox initialization failed");
    }
}

bool SplitViewerAccountTask::submit(const SplitViewerCoreAccountCommand& command)
{
    const SplitViewerCoreAccountState state = snapshot();
    if (m_exit.load() || !state.m_connected || state.m_busy ||
        m_submitted == (std::numeric_limits<uint64_t>::max)())
    {
        return false;
    }
    try
    {
        const auto input = std::make_shared<SplitViewerCoreAccountCommand>(command);
        if (m_commands.tryPush(std::make_pair(m_submitted + 1, input)) != LockFreeQueueSuccess)
        {
            return false;
        }
    }
    catch (...)
    {
        return false;
    }
    ++m_submitted;
    ++m_revision;
    // 命令已发布；通知失败也不能伪报未接纳，有限wait保证继续消费。
    m_wake.trySignal();
    return true;
}

SplitViewerCoreAccountState SplitViewerAccountTask::snapshot()
{
    std::pair<uint64_t, std::shared_ptr<const SplitViewerCoreAccountState> > current;
    LockFreeMapToken token;
    if (m_states.lockFreeMapGet(0, current, token) == LOCK_FREE_MAP_OK && current.second != m_snapshot)
    {
        m_snapshot = current.second;
        m_snapshotCommand = current.first;
        ++m_revision;
    }
    SplitViewerCoreAccountState result = m_snapshot ? *m_snapshot : SplitViewerCoreAccountState();
    // 旧快照不能撤销GUI刚接纳的忙状态；必须等包含本命令序号的新快照。
    result.m_busy = result.m_busy || m_snapshotCommand < m_submitted;
    if (m_exit.load())
    {
        result = SplitViewerCoreAccountState();
        if (!m_seenExit)
        {
            m_seenExit = true;
            ++m_revision;
        }
    }
    result.m_revision = m_revision;
    return result;
}

bool SplitViewerAccountTask::publish(const SplitViewerCoreAccountState& state, uint64_t commandSequence)
{
    bool committed = false;
    try
    {
        const std::shared_ptr<const SplitViewerCoreAccountState> copy =
            std::make_shared<SplitViewerCoreAccountState>(state);
        committed = m_states.lockFreeMapSet(0, std::make_pair(commandSequence, copy)) == LOCK_FREE_MAP_COMMITTED;
    }
    catch (...)
    {
        // 当前显示输入由后台局部变量保留；稍后重试发布，不重新执行命令。
    }
    size_t released = 0;
    m_states.lockFreeMapMaintain(m_config.m_maxEvents, released);
    return committed;
}

void SplitViewerAccountTask::doTask()
{
    try
    {
        if (m_exit.load())
        {
            return;
        }
        if (m_config.m_deviceHex.empty())
        {
            QString error;
            const bool ready = SplitViewerDeviceHelper::loadOrCreate(m_deviceFile, m_config.m_deviceHex, error);
            if (!ready || m_exit.load())
            {
                if (!m_exit.load())
                {
                    LOGERROR("Device initialization failed: %s", error.toUtf8().constData());
                }
                m_exit.store(true);
                return;
            }
        }
        NetExecution execution;
        NetExecutionScope networkScope(execution);
#ifndef SPLITVIEWER_IN_PROCESS_GATEWAY
        NetSenderExecutionScope senderScope(execution);
#endif
        SplitViewerCoreAccountClient client;
        if (client.init(m_config))
        {
            uint64_t revision = UINT64_MAX;
            uint64_t completedCommand = 0;
            SplitViewerCoreAccountState pending;
            bool publishPending = false;
            while (!m_exit.load())
            {
                execution.begin();
                SplitViewerCoreAccountCommand command;
                if (!client.busy())
                {
                    std::pair<uint64_t, std::shared_ptr<SplitViewerCoreAccountCommand> > input;
                    if (m_commands.pop(&input))
                    {
                        command = *input.second;
                        completedCommand = input.first;
                        pending = client.state();
                        publishPending = true;
                    }
                }
                if (command.m_action != SPLITVIEWER_ACCOUNT_NONE && !m_exit.load())
                {
                    if (!client.submit(command))
                    {
                        SplitViewerCoreAccountState rejected = client.state();
                        rejected.m_result = rejected.m_result == ACCOUNT_OK ? ACCOUNT_INVALID : rejected.m_result;
                        rejected.m_completedAction = command.m_action;
                        pending = rejected;
                        publishPending = true;
                    }
                }
                client.poll();
                const uint64_t currentRevision = client.revision();
                if (currentRevision != revision)
                {
                    pending = client.state();
                    publishPending = true;
                    revision = currentRevision;
                }
                if (publishPending && publish(pending, completedCommand))
                {
                    publishPending = false;
                }
                m_wake.wait(execution.remainingWaitMs(m_pollMs));
            }
            // 原owner继续推进关闭；GUI只观察生命周期协调者，不等待此循环
            client.close();
            const uint32_t closingAt = CSystem::GetTickCount();
            while (!client.stopped() &&
                static_cast<uint32_t>(CSystem::GetTickCount() - closingAt) < m_config.m_closeTimeoutMs)
            {
                execution.begin();
                client.poll();
                m_wake.wait(execution.remainingWaitMs(m_pollMs));
            }
            if (!client.stopped())
            {
                LOGERROR("Account transport shutdown exceeded the owner budget");
            }
        }
        else
        {
            LOGERROR("Account SDK initialization failed");
        }
    }
    catch (...)
    {
        LOGERROR("Account task stopped after an exception");
    }
    // SDK已在所属执行者释放；唯一消费者清理未执行密码，GUI停止后容器才析构。
    m_exit.store(true);
    m_commands.clear();
}