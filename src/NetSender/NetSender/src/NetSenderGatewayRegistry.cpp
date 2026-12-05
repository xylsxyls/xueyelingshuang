#include "NetSenderGatewayRegistry.h"
#include <algorithm>
#include <unordered_set>
#include <utility>

NetSenderGatewayProcess::NetSenderGatewayProcess() :
m_pid(0),
m_birth(0)
{

}

bool NetSenderGatewayProcess::equals(const NetSenderGatewayProcess& other) const
{
    return m_pid == other.m_pid && m_birth == other.m_birth;
}

NetSenderGatewayBinding::NetSenderGatewayBinding() :
m_ticket(0),
m_releaseRevision(0),
m_bound(false)
{

}

NetSenderGatewayRegistryState::NetSenderGatewayRegistryState() :
m_phase(NET_SENDER_GATEWAY_IDLE),
m_epoch(1),
m_serial(0),
m_launch(0),
m_pendingLaunch(false),
m_granted(false),
m_started(false),
m_ready(false),
m_revoked(false)
{

}

void NetSenderGatewayRegistryState::swap(NetSenderGatewayRegistryState& other)
{
    std::swap(m_phase, other.m_phase);
    std::swap(m_epoch, other.m_epoch);
    std::swap(m_serial, other.m_serial);
    std::swap(m_guard, other.m_guard);
    std::swap(m_manager, other.m_manager);
    std::swap(m_replacer, other.m_replacer);
    std::swap(m_command, other.m_command);
    m_arguments.swap(other.m_arguments);
    std::swap(m_launch, other.m_launch);
    std::swap(m_pendingLaunch, other.m_pendingLaunch);
    std::swap(m_granted, other.m_granted);
    std::swap(m_started, other.m_started);
    std::swap(m_ready, other.m_ready);
    std::swap(m_revoked, other.m_revoked);
    m_bindings.swap(other.m_bindings);
}

bool NetSenderGatewayRegistry::open(const std::string& directory, bool create)
{
    return m_snapshot.open(directory, create);
}

bool NetSenderGatewayRegistry::close()
{
    return m_snapshot.close();
}

bool NetSenderGatewayRegistry::valid(const NetSenderGatewayRegistryState& state)
{
    if (state.m_phase > NET_SENDER_GATEWAY_STOPPING || state.m_epoch == 0 ||
        state.m_guard.m_pid > INT32_MAX || state.m_manager.m_pid > INT32_MAX || state.m_replacer.m_pid > INT32_MAX ||
        state.m_command.m_pid > INT32_MAX ||
        ((state.m_command.m_pid == 0) != (state.m_command.m_birth == 0)) ||
        (state.m_command.m_pid != 0 && (state.m_guard.m_pid == 0 ||
            state.m_command.m_pid == state.m_guard.m_pid || state.m_command.m_pid == state.m_manager.m_pid ||
            state.m_command.m_pid == state.m_replacer.m_pid)) ||
        ((state.m_replacer.m_pid == 0) != (state.m_replacer.m_birth == 0)) ||
        (state.m_replacer.m_pid != 0 && (state.m_phase == NET_SENDER_GATEWAY_STARTING ||
            state.m_phase == NET_SENDER_GATEWAY_RUNNING || state.m_replacer.m_pid == state.m_guard.m_pid ||
            state.m_replacer.m_pid == state.m_manager.m_pid)) ||
        ((state.m_guard.m_pid == 0) != (state.m_guard.m_birth == 0)) ||
        ((state.m_manager.m_pid == 0) != (state.m_manager.m_birth == 0)) ||
        (state.m_guard.m_pid != 0 && state.m_guard.m_pid == state.m_manager.m_pid) ||
        state.m_launch > state.m_serial ||
        (state.m_revoked && state.m_phase != NET_SENDER_GATEWAY_IDLE && state.m_phase != NET_SENDER_GATEWAY_STOPPING))
    {
        return false;
    }
    if ((state.m_ready && !state.m_started) || (state.m_started && !state.m_granted) ||
        (state.m_granted && (state.m_guard.m_pid == 0 || state.m_manager.m_pid == 0 || state.m_launch == 0)) ||
        (state.m_pendingLaunch && (state.m_guard.m_pid == 0 || state.m_launch == 0 || state.m_started)) ||
        (state.m_phase == NET_SENDER_GATEWAY_RUNNING && (!state.m_started || state.m_pendingLaunch)) ||
        (state.m_phase == NET_SENDER_GATEWAY_STARTING && (state.m_guard.m_pid == 0 ||
            !state.m_pendingLaunch || state.m_started)) ||
        (state.m_phase == NET_SENDER_GATEWAY_IDLE && (state.m_guard.m_pid != 0 ||
            state.m_manager.m_pid != 0 || state.m_pendingLaunch || state.m_granted ||
            state.m_started || state.m_ready)))
    {
        return false;
    }
    for (const std::string& argument : state.m_arguments)
    {
        if (argument.empty() || argument.size() > 4096 || argument.find('\0') != std::string::npos)
        {
            return false;
        }
    }
    std::unordered_set<uint32_t> identities;
    identities.reserve(state.m_bindings.size());
    for (const NetSenderGatewayBinding& binding : state.m_bindings)
    {
        if (binding.m_process.m_pid == 0 || binding.m_process.m_pid > INT32_MAX || binding.m_process.m_birth == 0 ||
            binding.m_releaseRevision > state.m_serial ||
            binding.m_ticket == 0 || binding.m_ticket > state.m_serial || (state.m_revoked && binding.m_bound) || binding.m_request.empty() ||
            binding.m_request.size() > 128 || !identities.insert(binding.m_process.m_pid).second)
        {
            return false;
        }
        for (char byte : binding.m_request)
        {
            if (!((byte >= '0' && byte <= '9') || (byte >= 'a' && byte <= 'z') ||
                (byte >= 'A' && byte <= 'Z') || byte == '-' || byte == '_'))
            {
                return false;
            }
        }
    }
    return true;
}

void NetSenderGatewayRegistry::append(std::vector<uint8_t>& bytes, uint64_t value)
{
    for (uint32_t index = 0; index < 8; ++index)
    {
        bytes.push_back(static_cast<uint8_t>(value >> ((7 - index) * 8)));
    }
}

bool NetSenderGatewayRegistry::take(const std::vector<uint8_t>& bytes, size_t& position, uint64_t& value)
{
    if (position > bytes.size() || bytes.size() - position < 8)
    {
        return false;
    }
    uint64_t result = 0;
    for (uint32_t index = 0; index < 8; ++index)
    {
        result = (result << 8) | bytes[position + index];
    }
    position += 8;
    value = result;
    return true;
}

bool NetSenderGatewayRegistry::encode(const NetSenderGatewayRegistryState& state, std::vector<uint8_t>& bytes)
{
    if (!valid(state))
    {
        return false;
    }
    std::vector<uint8_t> result;
    append(result, UINT64_C(0x4e47523100000004));
    append(result, state.m_phase);
    append(result, state.m_epoch);
    append(result, state.m_serial);
    append(result, state.m_guard.m_pid);
    append(result, state.m_guard.m_birth);
    append(result, state.m_manager.m_pid);
    append(result, state.m_manager.m_birth);
    append(result, state.m_launch);
    append(result, state.m_granted ? 1 : 0);
    append(result, state.m_pendingLaunch ? 1 : 0);
    append(result, (state.m_started ? 1 : 0) | (state.m_ready ? 2 : 0));
    append(result, state.m_revoked ? 1 : 0);
    append(result, state.m_replacer.m_pid);
    append(result, state.m_replacer.m_birth);
    append(result, state.m_arguments.size());
    append(result, 0);
    append(result, state.m_bindings.size());
    append(result, state.m_command.m_pid);
    append(result, state.m_command.m_birth);
    for (const std::string& argument : state.m_arguments)
    {
        if (result.size() > UINT32_MAX - 8 - argument.size())
        {
            return false;
        }
        append(result, argument.size());
        result.insert(result.end(), argument.begin(), argument.end());
    }
    for (const NetSenderGatewayBinding& binding : state.m_bindings)
    {
        if (result.size() > UINT32_MAX - 48 - binding.m_request.size())
        {
            return false;
        }
        append(result, binding.m_process.m_pid);
        append(result, binding.m_process.m_birth);
        append(result, binding.m_ticket);
        append(result, binding.m_bound ? 1 : 0);
        append(result, binding.m_request.size());
        append(result, binding.m_releaseRevision);
        result.insert(result.end(), binding.m_request.begin(), binding.m_request.end());
    }
    bytes.swap(result);
    return true;
}

bool NetSenderGatewayRegistry::decode(const std::vector<uint8_t>& bytes, NetSenderGatewayRegistryState& state)
{
    if (bytes.empty())
    {
        NetSenderGatewayRegistryState empty;
        state.swap(empty);
        return true;
    }
    size_t position = 0;
    uint64_t fields[20] = {};
    for (size_t index = 0; index < 20; ++index)
    {
        if (!take(bytes, position, fields[index]))
        {
            return false;
        }
    }
    // 旧格式在空闲时清零子代号；新格式保留最后一次启动编号，用于识别真实资格竞争。
    const bool previousFormat = fields[0] == UINT64_C(0x4e47523100000003);
    if ((!previousFormat && fields[0] != UINT64_C(0x4e47523100000004)) ||
        (previousFormat && fields[1] == NET_SENDER_GATEWAY_IDLE && fields[8] != 0) ||
        fields[1] > NET_SENDER_GATEWAY_STOPPING ||
        fields[4] > INT32_MAX || fields[6] > INT32_MAX || fields[9] > 1 || fields[10] > 1 ||
        fields[11] > 3 || fields[12] > 1 || fields[13] > INT32_MAX || fields[16] != 0 || fields[18] > INT32_MAX ||
        fields[15] > (bytes.size() - position) / 9)
    {
        return false;
    }
    NetSenderGatewayRegistryState result;
    result.m_phase = static_cast<NetSenderGatewayPhase>(fields[1]);
    result.m_epoch = fields[2];
    result.m_serial = fields[3];
    result.m_guard.m_pid = static_cast<uint32_t>(fields[4]);
    result.m_guard.m_birth = fields[5];
    result.m_manager.m_pid = static_cast<uint32_t>(fields[6]);
    result.m_manager.m_birth = fields[7];
    result.m_launch = fields[8];
    result.m_granted = fields[9] != 0;
    result.m_pendingLaunch = fields[10] != 0;
    result.m_started = (fields[11] & 1) != 0;
    result.m_ready = (fields[11] & 2) != 0;
    result.m_revoked = fields[12] != 0;
    result.m_replacer.m_pid = static_cast<uint32_t>(fields[13]);
    result.m_replacer.m_birth = fields[14];
    result.m_command.m_pid = static_cast<uint32_t>(fields[18]);
    result.m_command.m_birth = fields[19];
    result.m_arguments.reserve(static_cast<size_t>(fields[15]));
    for (uint64_t index = 0; index < fields[15]; ++index)
    {
        uint64_t length = 0;
        if (!take(bytes, position, length) || length == 0 || length > 4096 || length > bytes.size() - position)
        {
            return false;
        }
        result.m_arguments.push_back(std::string(reinterpret_cast<const char*>(bytes.data() + position),
            static_cast<size_t>(length)));
        position += static_cast<size_t>(length);
    }
    if (fields[17] > (bytes.size() - position) / 49)
    {
        return false;
    }
    result.m_bindings.reserve(static_cast<size_t>(fields[17]));
    for (uint64_t index = 0; index < fields[17]; ++index)
    {
        uint64_t entry[6] = {};
        for (size_t item = 0; item < 6; ++item)
        {
            if (!take(bytes, position, entry[item]))
            {
                return false;
            }
        }
        if (entry[0] > INT32_MAX || entry[3] > 1 || entry[4] == 0 || entry[4] > 128 ||
            entry[4] > bytes.size() - position)
        {
            return false;
        }
        NetSenderGatewayBinding binding;
        binding.m_process.m_pid = static_cast<uint32_t>(entry[0]);
        binding.m_process.m_birth = entry[1];
        binding.m_ticket = entry[2];
        binding.m_releaseRevision = entry[5];
        binding.m_bound = entry[3] != 0;
        binding.m_request.assign(reinterpret_cast<const char*>(bytes.data() + position), static_cast<size_t>(entry[4]));
        position += static_cast<size_t>(entry[4]);
        result.m_bindings.push_back(std::move(binding));
    }
    if (position != bytes.size() || !valid(result))
    {
        return false;
    }
    state.swap(result);
    return true;
}

bool NetSenderGatewayRegistry::head(uint64_t& head) const
{
    return m_snapshot.head(head);
}

bool NetSenderGatewayRegistry::read(uint64_t& head, NetSenderGatewayRegistryState& state) const
try
{
    uint64_t current = 0;
    std::vector<uint8_t> bytes;
    NetSenderGatewayRegistryState result;
    if (!m_snapshot.read(current, bytes) || (current != 0 && bytes.empty()) || !decode(bytes, result))
    {
        return false;
    }
    state.swap(result);
    head = current;
    return true;
}
catch (...)
{
    return false;
}

int32_t NetSenderGatewayRegistry::publish(uint64_t head, const NetSenderGatewayRegistryState& state,
    uint64_t& published)
try
{
    std::vector<uint8_t> bytes;
    return encode(state, bytes) ? m_snapshot.publish(head, bytes, published) : -1;
}
catch (...)
{
    return -1;
}

int32_t NetSenderGatewayRegistry::claim(NetSenderGatewayRegistryState& state,
    const NetSenderGatewayProcess& owner, bool replace, uint64_t epoch, const NetSenderGatewayProcess& command)
{
    if (owner.m_pid == 0 || owner.m_pid > INT32_MAX || owner.m_birth == 0 || epoch != state.m_epoch ||
        command.m_pid > INT32_MAX || ((command.m_pid == 0) != (command.m_birth == 0)) ||
        (command.m_pid != 0 && command.m_pid == owner.m_pid))
    {
        return -1;
    }
    if (state.m_phase == NET_SENDER_GATEWAY_IDLE)
    {
        if ((state.m_replacer.m_pid != 0 && !state.m_replacer.equals(owner)) ||
            state.m_guard.m_pid != 0 || state.m_manager.m_pid != 0 || state.m_pendingLaunch)
        {
            return 0;
        }
        if (state.m_serial == UINT64_MAX)
        {
            return -1;
        }
        state.m_guard = owner;
        state.m_command = command;
        state.m_replacer = NetSenderGatewayProcess();
        state.m_phase = NET_SENDER_GATEWAY_STARTING;
        state.m_launch = ++state.m_serial;
        state.m_pendingLaunch = true;
        state.m_revoked = false;
        return 1;
    }
    if (!replace || state.m_phase != NET_SENDER_GATEWAY_RUNNING || state.m_replacer.m_pid != 0 ||
        state.m_command.m_pid != 0 ||
        state.m_guard.equals(owner) || state.m_manager.equals(owner))
    {
        return 0;
    }
    state.m_replacer = owner;
    state.m_phase = NET_SENDER_GATEWAY_STOPPING;
    state.m_ready = false;
    return 1;
}

int32_t NetSenderGatewayRegistry::acknowledge(NetSenderGatewayRegistryState& state,
    const NetSenderGatewayProcess& command, uint64_t epoch, uint64_t launch)
{
    if (command.m_pid == 0 || !state.m_command.equals(command) || state.m_epoch != epoch ||
        state.m_launch != launch || launch == 0 || !state.m_started ||
        state.m_phase != NET_SENDER_GATEWAY_RUNNING || state.m_revoked)
    {
        return -1;
    }
    state.m_command = NetSenderGatewayProcess();
    return 1;
}

int32_t NetSenderGatewayRegistry::grant(NetSenderGatewayRegistryState& state,
    const NetSenderGatewayProcess& owner, const NetSenderGatewayProcess& manager, uint64_t launch)
{
    if (manager.m_pid == 0 || manager.m_pid > INT32_MAX || manager.m_birth == 0 || owner.m_pid == manager.m_pid ||
        launch == 0 || launch != state.m_launch || !state.m_guard.equals(owner) ||
        state.m_revoked || (state.m_phase != NET_SENDER_GATEWAY_STARTING && state.m_phase != NET_SENDER_GATEWAY_RUNNING))
    {
        return -1;
    }
    if (state.m_manager.m_pid != 0)
    {
        return state.m_manager.equals(manager) && state.m_granted ? 0 : -1;
    }
    if (!state.m_pendingLaunch || state.m_phase != NET_SENDER_GATEWAY_STARTING)
    {
        return -1;
    }
    state.m_manager = manager;
    state.m_granted = true;
    return 1;
}

int32_t NetSenderGatewayRegistry::started(NetSenderGatewayRegistryState& state,
    const NetSenderGatewayProcess& manager, uint64_t launch)
{
    if (!state.m_manager.equals(manager) || manager.m_pid == 0 || launch == 0 || launch != state.m_launch ||
        !state.m_granted || state.m_revoked ||
        (state.m_phase != NET_SENDER_GATEWAY_STARTING && state.m_phase != NET_SENDER_GATEWAY_RUNNING))
    {
        return -1;
    }
    if (state.m_started)
    {
        return 0;
    }
    state.m_started = true;
    state.m_pendingLaunch = false;
    state.m_phase = NET_SENDER_GATEWAY_RUNNING;
    return 1;
}

int32_t NetSenderGatewayRegistry::finished(NetSenderGatewayRegistryState& state,
    const NetSenderGatewayProcess& owner)
{
    if (owner.m_pid == 0)
    {
        return 0;
    }
    if (!state.m_guard.equals(owner))
    {
        // 放弃覆盖只撤回自己的候选，旧Guard仍负责旧Manager的实际退出。
        if (!state.m_replacer.equals(owner))
        {
            return 0;
        }
        state.m_replacer = NetSenderGatewayProcess();
        return 1;
    }
    state.m_guard = NetSenderGatewayProcess();
    state.m_command = NetSenderGatewayProcess();
    state.m_manager = NetSenderGatewayProcess();
    state.m_pendingLaunch = false;
    state.m_granted = false;
    state.m_started = false;
    state.m_ready = false;
    state.m_phase = NET_SENDER_GATEWAY_IDLE;
    if (state.m_revoked)
    {
        state.m_replacer = NetSenderGatewayProcess();
    }
    return 1;
}

int32_t NetSenderGatewayRegistry::bind(NetSenderGatewayRegistryState& state,
    const NetSenderGatewayProcess& process, const std::string& request, bool automatic,
    uint64_t epoch, uint64_t revision, uint64_t& ticket)
{
    if (process.m_pid == 0 || process.m_pid > INT32_MAX || process.m_birth == 0 || request.empty() ||
        request.size() > 128 || revision > state.m_serial || epoch != state.m_epoch ||
        (state.m_phase == NET_SENDER_GATEWAY_STOPPING && state.m_revoked))
    {
        return -1;
    }
    for (char byte : request)
    {
        if (!((byte >= '0' && byte <= '9') || (byte >= 'a' && byte <= 'z') ||
            (byte >= 'A' && byte <= 'Z') || byte == '-' || byte == '_'))
        {
            return -1;
        }
    }
    NetSenderGatewayBinding* found = nullptr;
    for (NetSenderGatewayBinding& binding : state.m_bindings)
    {
        if (binding.m_process.m_pid != process.m_pid)
        {
            continue;
        }
        if (binding.m_process.equals(process))
        {
            if (binding.m_releaseRevision > revision)
            {
                return -1;
            }
            if (binding.m_bound)
            {
                ticket = binding.m_ticket;
                return 0;
            }
            if (automatic || binding.m_request == request)
            {
                return -1;
            }
        }
        // 调用方已核实新的完整身份；同PID旧创建身份不可能仍是当前实例。
        found = &binding;
        break;
    }
    if (state.m_serial == UINT64_MAX)
    {
        return -1;
    }
    NetSenderGatewayBinding candidate;
    candidate.m_process = process;
    candidate.m_ticket = state.m_serial + 1;
    candidate.m_request = request;
    candidate.m_bound = true;
    if (found)
    {
        found->m_request.swap(candidate.m_request);
        // 相同实例保留历史解绑栅栏；PID已复用时旧身份的栅栏不限制新实例。
        if (!found->m_process.equals(process))
        {
            found->m_releaseRevision = 0;
        }
        found->m_process = process;
        found->m_ticket = candidate.m_ticket;
        found->m_bound = true;
    }
    else
    {
        state.m_bindings.push_back(std::move(candidate));
    }
    ++state.m_serial;
    state.m_revoked = false;
    ticket = state.m_serial;
    return 1;
}

int32_t NetSenderGatewayRegistry::release(NetSenderGatewayRegistryState& state,
    const NetSenderGatewayProcess& process, uint64_t ticket, bool stop)
{
    NetSenderGatewayBinding* found = nullptr;
    size_t users = 0;
    for (NetSenderGatewayBinding& binding : state.m_bindings)
    {
        if (binding.m_bound)
        {
            ++users;
            if (binding.m_process.equals(process) && binding.m_ticket == ticket)
            {
                found = &binding;
            }
        }
    }
    if (!found)
    {
        return 0;
    }
    if (state.m_serial == UINT64_MAX ||
        (stop && users == 1 && !state.m_revoked && state.m_epoch == UINT64_MAX))
    {
        return -1;
    }
    found->m_bound = false;
    found->m_releaseRevision = ++state.m_serial;
    if (stop && users == 1 && !state.m_revoked)
    {
        ++state.m_epoch;
        // 没有已取得资格的Guard时不存在待收尾资源，保留IDLE供新显式请求进入。
        state.m_phase = state.m_phase == NET_SENDER_GATEWAY_IDLE ?
            NET_SENDER_GATEWAY_IDLE : NET_SENDER_GATEWAY_STOPPING;
        state.m_replacer = NetSenderGatewayProcess();
        state.m_revoked = true;
        state.m_ready = false;
    }
    return 1;
}

int32_t NetSenderGatewayRegistry::destroy(NetSenderGatewayRegistryState& state)
{
    // 旧体系已停止时仍可能有手工命令读走当前epoch、尚未claim。每次显式销毁都设置新的栅栏。
    if (state.m_epoch == UINT64_MAX)
    {
        return -1;
    }
    for (NetSenderGatewayBinding& binding : state.m_bindings)
    {
        binding.m_bound = false;
    }
    ++state.m_epoch;
    // IDLE上的撤销直接完成；有Guard/待创建子代时必须保留STOPPING等待实际收尾。
    state.m_phase = state.m_phase == NET_SENDER_GATEWAY_IDLE ?
        NET_SENDER_GATEWAY_IDLE : NET_SENDER_GATEWAY_STOPPING;
    state.m_replacer = NetSenderGatewayProcess();
    state.m_revoked = true;
    state.m_ready = false;
    return 1;
}