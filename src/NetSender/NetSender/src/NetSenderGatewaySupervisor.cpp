#include "NetSenderMacro.h"
#include "NetSenderGatewaySupervisor.h"
#include "NetSenderGatewayCoordinator.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "NetInterface/NetInterfaceAPI.h"
#include <memory>
#include <new>

NetSenderGatewaySupervisor::NetSenderGatewaySupervisor() :
m_context(nullptr)
{

}

NetSenderGatewaySupervisor::~NetSenderGatewaySupervisor()
{
    delete static_cast<NetSenderGatewayCoordinator*>(m_context);
    m_context = nullptr;
}

int32_t NetSenderGatewaySupervisor::open(bool create)
try
{
    if (m_context)
    {
        return static_cast<NetSenderGatewayCoordinator*>(m_context)->open(create);
    }
    std::unique_ptr<NetSenderGatewayCoordinator> candidate(new NetSenderGatewayCoordinator);
    const int32_t result = candidate->open(create);
    if (result != NI_OK)
    {
        return result;
    }
    m_context = candidate.release();
    return NI_OK;
}
catch (const std::bad_alloc&)
{
    return NI_NO_MEMORY;
}
catch (...)
{
    return NI_INVALID_STATE;
}

int32_t NetSenderGatewaySupervisor::query(NetSenderGatewayRuntime& runtime)
try
{
    NetSenderGatewayCoordinator* context = static_cast<NetSenderGatewayCoordinator*>(m_context);
    if (!context)
    {
        return NI_INVALID_STATE;
    }
    const int32_t result = context->load();
    if (result != NI_OK)
    {
        return result;
    }
    copyRuntime(runtime);
    return NI_OK;
}
catch (const std::bad_alloc&)
{
    return NI_NO_MEMORY;
}
catch (...)
{
    return NI_INVALID_STATE;
}

void NetSenderGatewaySupervisor::copyRuntime(NetSenderGatewayRuntime& runtime) const
{
    const NetSenderGatewayCoordinator* context = static_cast<const NetSenderGatewayCoordinator*>(m_context);
    const NetSenderGatewayRegistryState& state = context->m_state;
    NetSenderGatewayRuntime current = {};
    current.m_epoch = state.m_epoch;
    current.m_revision = state.m_serial;
    current.m_launch = state.m_phase == NET_SENDER_GATEWAY_IDLE ? 0 : state.m_launch;
    current.m_guardBirth = state.m_guard.m_birth;
    current.m_managerBirth = state.m_manager.m_birth;
    current.m_replacerBirth = state.m_replacer.m_birth;
    current.m_guardPid = state.m_guard.m_pid;
    current.m_managerPid = state.m_manager.m_pid;
    current.m_replacerPid = state.m_replacer.m_pid;
    current.m_phase = static_cast<uint32_t>(state.m_phase);
    current.m_commandPid = state.m_command.m_pid;
    current.m_commandBirth = state.m_command.m_birth;
    current.m_flags = (state.m_pendingLaunch ? 1U : 0U) | (state.m_granted ? 2U : 0U) |
        (state.m_started ? 4U : 0U) | (state.m_ready ? 8U : 0U) | (state.m_revoked ? 16U : 0U);
    runtime = current;
}

/** 区分进程存活、已退出或暂时无法核验。同进程用已验证的出生身份，不访问操作系统。
@param [in] self,pid,birth 已打开协调器的本进程身份及目标进程身份
@param [in] absent 确认已退出或 PID 已复用时对应接口的返回码
@return NI_OK 仍存活，absent 已退出或 PID 已复用，NI_INVALID_STATE 表示无法核实
*/
static int32_t NetSenderProcessState(const NetSenderGatewayProcess& self, uint32_t pid, uint64_t birth,
    int32_t absent = NI_NOT_FOUND)
{
    if (pid == self.m_pid) { return birth == self.m_birth ? NI_OK : absent; }
    const int32_t alive = NetSenderGatewaySupervisor::alive(pid, birth);
    return alive == 1 ? NI_OK : (alive == 0 ? absent : NI_INVALID_STATE);
}

int32_t NetSenderGatewaySupervisor::queryBound(uint32_t pid, uint64_t birth, uint64_t epoch, uint64_t ticket,
    NetSenderGatewayRuntime& runtime)
try
{
    if (pid == 0 || birth == 0 || epoch == 0 || ticket == 0)
    {
        return NI_INVALID_ARGUMENT;
    }
    NetSenderGatewayCoordinator* context = static_cast<NetSenderGatewayCoordinator*>(m_context);
    if (!context)
    {
        return NI_INVALID_STATE;
    }
    const int32_t result = context->load();
    if (result != NI_OK)
    {
        return result;
    }
    if (context->m_state.m_epoch != epoch || context->m_state.m_revoked)
    {
        return NI_CANCELLED;
    }
    for (const NetSenderGatewayBinding& binding : context->m_state.m_bindings)
    {
        if (binding.m_process.m_pid == pid && binding.m_process.m_birth == birth &&
            binding.m_bound && binding.m_ticket == ticket)
        {
            const int32_t observed = NetSenderProcessState(context->m_self, pid, birth);
            if (observed != NI_OK) { return observed == NI_NOT_FOUND ? NI_CANCELLED : observed; }
            copyRuntime(runtime);
            return NI_OK;
        }
    }
    return NI_CANCELLED;
}
catch (const std::bad_alloc&)
{
    return NI_NO_MEMORY;
}
catch (...)
{
    return NI_INVALID_STATE;
}

int32_t NetSenderGatewaySupervisor::alive(uint32_t pid, uint64_t birth)
try
{
    return CSystem::processInstanceState(pid, birth);
}
catch (...)
{
    return -1;
}

int32_t NetSenderGatewaySupervisor::bind(uint32_t pid, uint64_t birth, const char* request,
    bool automatic, uint64_t epoch, uint64_t revision, uint64_t& ticket)
{
    return updateBinding(pid, birth, request, automatic, epoch, revision, false, ticket, nullptr);
}

int32_t NetSenderGatewaySupervisor::prepareStart(uint32_t pid, uint64_t birth, const char* request,
    bool automatic, uint64_t epoch, uint64_t revision, bool replace, uint64_t& ticket, NetSenderGatewayRuntime& runtime)
{
    return updateBinding(pid, birth, request, automatic, epoch, revision, replace, ticket, &runtime);
}

int32_t NetSenderGatewaySupervisor::updateBinding(uint32_t pid, uint64_t birth, const char* request,
    bool automatic, uint64_t epoch, uint64_t revision, bool replace, uint64_t& ticket, NetSenderGatewayRuntime* reuse)
try
{
    NetSenderGatewayCoordinator* context = static_cast<NetSenderGatewayCoordinator*>(m_context);
    const size_t length = request ? CStringManager::boundedLength(request, 129) : 0;
    if (!context || length == 0 || length > 128 || pid == 0 || birth == 0)
    {
        return NI_INVALID_ARGUMENT;
    }
    NetSenderGatewayProcess process;
    process.m_pid = pid;
    process.m_birth = birth;
    const std::string requestId(request, length);
    uint64_t candidate = 0;
    bool needsProcess = false;
    /** 每次竞争重新从完整候选计算；epoch固定，不能把旧请求变成destroy之后的新请求
    @param [in,out] state 当前完整候选
    @return 修改、幂等或取消码，不创建进程
    */
    const auto apply = [&](NetSenderGatewayRegistryState& state) -> int32_t {
        if (state.m_epoch != epoch) { return NI_CANCELLED; }
        const int32_t observed = NetSenderProcessState(context->m_self, pid, birth, NI_CANCELLED);
        if (observed != NI_OK) { return observed; }
        // 旧 Manager 尚在退出且没有覆盖者接管，常驻启动不能为这个停机代登记成功。
        if (reuse && !replace && state.m_phase == NET_SENDER_GATEWAY_STOPPING && state.m_replacer.m_pid == 0)
        {
            return NI_INVALID_STATE;
        }
        needsProcess = reuse && (replace || state.m_guard.m_pid == 0);
        const int32_t result = NetSenderGatewayRegistry::bind(state, process, requestId, automatic, epoch, revision, candidate);
        if (result < 0) { return NI_INVALID_STATE; }
        // 返回0丢弃候选修改；绝不在可重试的事务回调中创建OS进程。
        return needsProcess ? 0 : result;
    };
    const int32_t result = context->update(apply);
    if (result < 0)
    {
        return result;
    }
    if (needsProcess) { return NI_READY; }
    if (reuse) { copyRuntime(*reuse); }
    ticket = candidate;
    return NI_OK;
}
catch (const std::bad_alloc&)
{
    return NI_NO_MEMORY;
}
catch (...)
{
    return NI_INVALID_STATE;
}

int32_t NetSenderGatewaySupervisor::ticket(uint32_t pid, uint64_t birth, uint64_t& ticket)
try
{
    NetSenderGatewayCoordinator* context = static_cast<NetSenderGatewayCoordinator*>(m_context);
    if (!context)
    {
        return NI_INVALID_STATE;
    }
    const int32_t result = context->load();
    if (result != NI_OK)
    {
        return result;
    }
    for (const NetSenderGatewayBinding& binding : context->m_state.m_bindings)
    {
        if (binding.m_process.m_pid == pid && binding.m_process.m_birth == birth && binding.m_bound)
        {
            const int32_t observed = NetSenderProcessState(context->m_self, pid, birth);
            if (observed != NI_OK) { return observed; }
            ticket = binding.m_ticket;
            return NI_OK;
        }
    }
    return NI_NOT_FOUND;
}
catch (const std::bad_alloc&)
{
    return NI_NO_MEMORY;
}
catch (...)
{
    return NI_INVALID_STATE;
}

int32_t NetSenderGatewaySupervisor::release(uint32_t pid, uint64_t birth, uint64_t ticket, bool stop)
try
{
    NetSenderGatewayCoordinator* context = static_cast<NetSenderGatewayCoordinator*>(m_context);
    if (!context)
    {
        return NI_INVALID_STATE;
    }
    NetSenderGatewayProcess process;
    process.m_pid = pid;
    process.m_birth = birth;
    /** 在同一笔候选里撤销资格及决定关闭；不在提交成功后重新数人数
    @param [in,out] state 当前完整候选
    @return 修改、幂等或错误码
    */
    const auto apply = [&](NetSenderGatewayRegistryState& state) -> int32_t {
        const bool pruned = NetSenderGatewayCoordinator::pruneBusinesses(state);
        const int32_t result = NetSenderGatewayRegistry::release(state, process, ticket, stop);
        return result < 0 ? NI_INVALID_STATE : (result != 0 || pruned ? 1 : 0);
    };
    const int32_t result = context->update(apply);
    return result < 0 ? result : NI_OK;
}
catch (const std::bad_alloc&)
{
    return NI_NO_MEMORY;
}
catch (...)
{
    return NI_INVALID_STATE;
}

int32_t NetSenderGatewaySupervisor::destroy()
try
{
    NetSenderGatewayCoordinator* context = static_cast<NetSenderGatewayCoordinator*>(m_context);
    if (!context)
    {
        return NI_INVALID_STATE;
    }
    /** 撤销整个启动请求代次；STOPPING也必须区分覆盖交接和已经撤销
    @param [in,out] state 当前完整候选
    @return 修改、幂等或错误码
    */
    const auto apply = [](NetSenderGatewayRegistryState& state) -> int32_t {
        const int32_t result = NetSenderGatewayRegistry::destroy(state);
        return result < 0 ? NI_INVALID_STATE : result;
    };
    const int32_t result = context->update(apply);
    return result < 0 ? result : NI_OK;
}
catch (const std::bad_alloc&)
{
    return NI_NO_MEMORY;
}
catch (...)
{
    return NI_INVALID_STATE;
}

int32_t NetSenderGatewaySupervisor::claim(bool replace, uint64_t epoch)
{
    return claim(replace, epoch, 0, 0);
}

int32_t NetSenderGatewaySupervisor::claim(bool replace, uint64_t epoch, uint32_t commandPid, uint64_t commandBirth)
{
    return claim(replace, epoch, commandPid, commandBirth, UINT64_MAX);
}

int32_t NetSenderGatewaySupervisor::claim(bool replace, uint64_t epoch, uint32_t commandPid,
    uint64_t commandBirth, uint64_t startRevision)
try
{
    NetSenderGatewayCoordinator* context = static_cast<NetSenderGatewayCoordinator*>(m_context);
    if (!context)
    {
        return NI_INVALID_STATE;
    }
    uint64_t observedLaunch = 0;
    bool observed = false;
    /** 只提交启动资格，未提交者不能执行初始化或CreateProcess
    @param [in,out] state 当前完整候选
    @return 修改、竞争未取得或错误码
    */
    const auto apply = [&](NetSenderGatewayRegistryState& state) -> int32_t {
        if (state.m_epoch != epoch)
        {
            return NI_CANCELLED;
        }
        if ((commandPid == 0) != (commandBirth == 0)) { return NI_CANCELLED; }
        if (commandPid != 0)
        {
            const int32_t commandState = NetSenderProcessState(context->m_self, commandPid, commandBirth, NI_CANCELLED);
            if (commandState != NI_OK) { return commandState; }
        }
        // 原 Guard 可能尚未发布刚退出的 Manager 的恢复代。只对可交接且已确认存活的 Manager 申请覆盖。
        if (replace && state.m_phase == NET_SENDER_GATEWAY_RUNNING && state.m_command.m_pid == 0)
        {
            const int32_t managerAlive = alive(state.m_manager.m_pid, state.m_manager.m_birth);
            if (managerAlive != 1) { return managerAlive == 0 ? 0 : NI_INVALID_STATE; }
        }
        if (!replace && (state.m_launch > startRevision || (observed && observedLaunch != state.m_launch))) { return 0; }
        observedLaunch = state.m_launch;
        observed = true;
        NetSenderGatewayProcess command;
        command.m_pid = commandPid;
        command.m_birth = commandBirth;
        const int32_t result = NetSenderGatewayRegistry::claim(state, context->m_self, replace, epoch, command);
        return result < 0 ? NI_INVALID_STATE : result;
    };
    const int32_t result = context->update(apply);
    return result < 0 ? result : (result == 0 ? NI_READY : NI_OK);
}
catch (const std::bad_alloc&)
{
    return NI_NO_MEMORY;
}
catch (...)
{
    return NI_INVALID_STATE;
}

int32_t NetSenderGatewaySupervisor::acknowledge(uint64_t epoch, uint64_t launch)
try
{
    NetSenderGatewayCoordinator* context = static_cast<NetSenderGatewayCoordinator*>(m_context);
    if (!context) { return NI_INVALID_STATE; }
    /** 固定当前命令身份；CAS重试不能把旧回执确认到下一代
    @param [in,out] state 当前完整候选
    @return 修改1或取消码
    */
    const auto apply = [&](NetSenderGatewayRegistryState& state) -> int32_t {
        return NetSenderGatewayRegistry::acknowledge(state, context->m_self, epoch, launch) < 0 ?
            NI_CANCELLED : 1;
    };
    const int32_t result = context->update(apply);
    return result < 0 ? result : NI_OK;
}
catch (const std::bad_alloc&)
{
    return NI_NO_MEMORY;
}
catch (...)
{
    return NI_INVALID_STATE;
}

int32_t NetSenderGatewaySupervisor::grant(uint32_t pid, uint64_t birth, uint64_t launch)
try
{
    NetSenderGatewayCoordinator* context = static_cast<NetSenderGatewayCoordinator*>(m_context);
    if (!context || alive(pid, birth) != 1)
    {
        return NI_INVALID_STATE;
    }
    NetSenderGatewayProcess manager;
    manager.m_pid = pid;
    manager.m_birth = birth;
    /** 先提交真实子进程身份，再授予本代初始化许可
    @param [in,out] state 当前完整候选
    @return 修改、幂等或取消
    */
    const auto apply = [&](NetSenderGatewayRegistryState& state) -> int32_t {
        const int32_t result = NetSenderGatewayRegistry::grant(state, context->m_self, manager, launch);
        return result < 0 ? NI_CANCELLED : result;
    };
    const int32_t result = context->update(apply);
    return result < 0 ? result : NI_OK;
}
catch (const std::bad_alloc&)
{
    return NI_NO_MEMORY;
}
catch (...)
{
    return NI_INVALID_STATE;
}

int32_t NetSenderGatewaySupervisor::started(uint64_t launch)
try
{
    NetSenderGatewayCoordinator* context = static_cast<NetSenderGatewayCoordinator*>(m_context);
    if (!context)
    {
        return NI_INVALID_STATE;
    }
    /** 本地已初始化但发布前再次核对Guard仍是同一实际实例
    @param [in,out] state 当前完整候选
    @return 修改、幂等或取消
    */
    const auto apply = [&](NetSenderGatewayRegistryState& state) -> int32_t {
        const int32_t result = NetSenderGatewayRegistry::started(state, context->m_self, launch);
        if (result < 0) { return NI_CANCELLED; }
        const int32_t guard = NetSenderProcessState(context->m_self, state.m_guard.m_pid,
            state.m_guard.m_birth, NI_CANCELLED);
        return guard == NI_OK ? result : guard;
    };
    const int32_t result = context->update(apply);
    return result < 0 ? result : NI_OK;
}
catch (const std::bad_alloc&)
{
    return NI_NO_MEMORY;
}
catch (...)
{
    return NI_INVALID_STATE;
}

int32_t NetSenderGatewaySupervisor::ready(uint64_t launch, bool ready)
try
{
    NetSenderGatewayCoordinator* context = static_cast<NetSenderGatewayCoordinator*>(m_context);
    if (!context)
    {
        return NI_INVALID_STATE;
    }
    /** 只有真实本代Manager可发布上游ready，停止后不得重新置位
    @param [in,out] state 当前完整候选
    @return 修改、幂等或取消
    */
    const auto apply = [&](NetSenderGatewayRegistryState& state) -> int32_t {
        if (!state.m_manager.equals(context->m_self) || state.m_launch != launch ||
            !state.m_started || state.m_phase != NET_SENDER_GATEWAY_RUNNING || state.m_revoked)
        {
            return NI_CANCELLED;
        }
        if (state.m_ready == ready)
        {
            return 0;
        }
        state.m_ready = ready;
        return 1;
    };
    const int32_t result = context->update(apply);
    return result < 0 ? result : NI_OK;
}
catch (const std::bad_alloc&)
{
    return NI_NO_MEMORY;
}
catch (...)
{
    return NI_INVALID_STATE;
}

int32_t NetSenderGatewaySupervisor::shutdown()
{
    return shutdown(0);
}

int32_t NetSenderGatewaySupervisor::shutdown(uint64_t failedLaunch)
try
{
    NetSenderGatewayCoordinator* context = static_cast<NetSenderGatewayCoordinator*>(m_context);
    if (!context)
    {
        return NI_INVALID_STATE;
    }
    /** 关闭只作用于本对象完整Guard身份，查询后接管不能误停新代
    @param [in,out] state 当前原子提交候选
    @return 修改、幂等或取消
    */
    const auto apply = [&](NetSenderGatewayRegistryState& state) -> int32_t {
        if (!state.m_guard.equals(context->m_self) || (failedLaunch != 0 && state.m_launch != failedLaunch))
        {
            return NI_CANCELLED;
        }
        if (state.m_phase == NET_SENDER_GATEWAY_STOPPING)
        {
            return 0;
        }
        if (failedLaunch != 0)
        {
            state.m_phase = NET_SENDER_GATEWAY_STOPPING;
            state.m_ready = false;
            return 1;
        }
        const int32_t changed = NetSenderGatewayRegistry::destroy(state);
        return changed < 0 ? NI_INVALID_STATE : changed;
    };
    const int32_t result = context->update(apply);
    return result < 0 ? result : NI_OK;
}
catch (const std::bad_alloc&)
{
    return NI_NO_MEMORY;
}
catch (...)
{
    return NI_INVALID_STATE;
}

int32_t NetSenderGatewaySupervisor::finished()
try
{
    NetSenderGatewayCoordinator* context = static_cast<NetSenderGatewayCoordinator*>(m_context);
    if (!context)
    {
        return NI_INVALID_STATE;
    }
    /** 当前Manager已明确退出才释放记录，未知结果不按死亡处理
    @param [in,out] state 当前完整候选
    @return 修改、幂等或错误码
    */
    const auto apply = [&](NetSenderGatewayRegistryState& state) -> int32_t {
        if (state.m_guard.equals(context->m_self) && state.m_manager.m_pid != 0 &&
            alive(state.m_manager.m_pid, state.m_manager.m_birth) != 0)
        {
            return NI_INVALID_STATE;
        }
        return NetSenderGatewayRegistry::finished(state, context->m_self);
    };
    const int32_t result = context->update(apply);
    return result < 0 ? result : NI_OK;
}
catch (const std::bad_alloc&)
{
    return NI_NO_MEMORY;
}
catch (...)
{
    return NI_INVALID_STATE;
}

int32_t NetSenderGatewaySupervisor::restart(uint64_t launch)
try
{
    NetSenderGatewayCoordinator* context = static_cast<NetSenderGatewayCoordinator*>(m_context);
    if (!context)
    {
        return NI_INVALID_STATE;
    }
    /** 保留本代Guard及业务绑定，先提交新的PendingLaunch再创建恢复进程
    @param [in,out] state 当前完整候选
    @return 修改、取消或错误码
    */
    const auto apply = [&](NetSenderGatewayRegistryState& state) -> int32_t {
        if (!state.m_guard.equals(context->m_self) || state.m_launch != launch ||
            state.m_phase == NET_SENDER_GATEWAY_STOPPING || state.m_revoked)
        {
            return NI_CANCELLED;
        }
        if (state.m_serial == UINT64_MAX ||
            (state.m_manager.m_pid != 0 && alive(state.m_manager.m_pid, state.m_manager.m_birth) != 0))
        {
            return NI_INVALID_STATE;
        }
        state.m_manager = NetSenderGatewayProcess();
        state.m_launch = ++state.m_serial;
        state.m_pendingLaunch = true;
        state.m_granted = false;
        state.m_started = false;
        state.m_ready = false;
        state.m_phase = NET_SENDER_GATEWAY_STARTING;
        return 1;
    };
    const int32_t result = context->update(apply);
    return result < 0 ? result : NI_OK;
}
catch (const std::bad_alloc&)
{
    return NI_NO_MEMORY;
}
catch (...)
{
    return NI_INVALID_STATE;
}

int32_t NetSenderGatewaySupervisor::configure(const char* const* arguments, uint32_t count)
try
{
    NetSenderGatewayCoordinator* context = static_cast<NetSenderGatewayCoordinator*>(m_context);
    if (!context || count > 64 || (count != 0 && !arguments))
    {
        return NI_INVALID_ARGUMENT;
    }
    std::vector<std::string> values;
    values.reserve(count);
    for (uint32_t index = 0; index < count; ++index)
    {
        const size_t length = arguments[index] ? CStringManager::boundedLength(arguments[index], 4097) : 0;
        if (length == 0 || length > 4096)
        {
            return NI_INVALID_ARGUMENT;
        }
        values.push_back(std::string(arguments[index], length));
    }
    /** 配置只在本Guard尚未创建Manager时提交，失败不修改原配置
    @param [in,out] state 当前完整候选
    @return 修改、幂等或状态错误
    */
    const auto apply = [&](NetSenderGatewayRegistryState& state) -> int32_t {
        if (!state.m_guard.equals(context->m_self) || state.m_phase != NET_SENDER_GATEWAY_STARTING ||
            !state.m_pendingLaunch || state.m_granted || state.m_manager.m_pid != 0 || state.m_revoked)
        {
            return NI_INVALID_STATE;
        }
        if (state.m_arguments == values)
        {
            return 0;
        }
        state.m_arguments = values;
        return 1;
    };
    const int32_t result = context->update(apply);
    return result < 0 ? result : NI_OK;
}
catch (const std::bad_alloc&)
{
    return NI_NO_MEMORY;
}
catch (...)
{
    return NI_INVALID_STATE;
}

int32_t NetSenderGatewaySupervisor::arguments(bool (*receive)(void* context, const char* argument), void* context)
try
{
    NetSenderGatewayCoordinator* control = static_cast<NetSenderGatewayCoordinator*>(m_context);
    if (!control || !receive)
    {
        return NI_INVALID_ARGUMENT;
    }
    const int32_t loaded = control->load();
    if (loaded != NI_OK)
    {
        return loaded;
    }
    for (const std::string& argument : control->m_state.m_arguments)
    {
        if (!receive(context, argument.c_str()))
        {
            return NI_INVALID_STATE;
        }
    }
    return NI_OK;
}
catch (const std::bad_alloc&)
{
    return NI_NO_MEMORY;
}
catch (...)
{
    return NI_INVALID_STATE;
}
int32_t NetSenderGatewaySupervisor::reconcile()
try
{
    NetSenderGatewayCoordinator* context = static_cast<NetSenderGatewayCoordinator*>(m_context);
    if (!context)
    {
        return NI_INVALID_STATE;
    }
    /** 事务重试时重新确认实例死亡，保留未知身份，不根据空人数自动停止
    @param [in,out] state 当前完整候选
    @return 修改1，无变化0
    */
    const auto apply = [](NetSenderGatewayRegistryState& state) -> int32_t {
        bool changed = NetSenderGatewayCoordinator::pruneBusinesses(state);
        if (state.m_command.m_pid != 0 && alive(state.m_command.m_pid, state.m_command.m_birth) == 0)
        {
            // 命令已实际退出时不再等待回执，保留已经启动的网关及真实业务。
            state.m_command = NetSenderGatewayProcess();
            changed = true;
        }
        if (state.m_replacer.m_pid != 0 &&
            alive(state.m_replacer.m_pid, state.m_replacer.m_birth) == 0)
        {
            state.m_replacer = NetSenderGatewayProcess();
            changed = true;
        }
        if (state.m_guard.m_pid != 0 && alive(state.m_guard.m_pid, state.m_guard.m_birth) == 0)
        {
            // 未取得grant的未知子进程不允许初始化；已登记的Manager必须实际结束。
            if (state.m_manager.m_pid == 0 || alive(state.m_manager.m_pid, state.m_manager.m_birth) == 0)
            {
                const NetSenderGatewayProcess oldGuard = state.m_guard;
                NetSenderGatewayRegistry::finished(state, oldGuard);
                changed = true;
            }
            else if (state.m_phase != NET_SENDER_GATEWAY_STOPPING || state.m_ready)
            {
                state.m_phase = NET_SENDER_GATEWAY_STOPPING;
                state.m_ready = false;
                changed = true;
            }
        }
        return changed ? 1 : 0;
    };
    const int32_t result = context->update(apply);
    return result < 0 ? result : NI_OK;
}
catch (const std::bad_alloc&)
{
    return NI_NO_MEMORY;
}
catch (...)
{
    return NI_INVALID_STATE;
}