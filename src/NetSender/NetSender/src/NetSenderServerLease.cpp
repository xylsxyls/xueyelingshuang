#include "NetSenderServerLease.h"
#include "NetSenderServerLeaseContext.h"
#include "CSystem/CSystemAPI.h"
#include "NetInterface/NetInterfaceAPI.h"
#include <cstring>
#include <memory>
#include <new>

NetSenderServerLeaseRecord::NetSenderServerLeaseRecord() :
m_serial(0),
m_pid(0),
m_birth(0),
m_phase(0)
{

}

NetSenderServerLeaseContext::NetSenderServerLeaseContext() :
m_pid(0),
m_birth(0),
m_claim(0),
m_head(0),
m_target(0),
m_observed(false),
m_loaded(false)
{

}

/** 读取不要求对齐的完整大端64位字段
@param [in] bytes 至少可读8字节
@return 完整字段
*/
static uint64_t ServerLeaseReadNumber(const uint8_t* bytes)
{
    uint64_t value = 0;
    for (uint32_t index = 0; index < 8; ++index)
    {
        value = (value << 8) | bytes[index];
    }
    return value;
}

/** 编码完整64位字段，不使用本机结构体布局
@param [out] bytes 至少可写8字节
@param [in] value 完整字段
*/
static void ServerLeaseWriteNumber(uint8_t* bytes, uint64_t value)
{
    for (uint32_t index = 0; index < 8; ++index)
    {
        bytes[index] = static_cast<uint8_t>(value >> (56 - index * 8));
    }
}

int32_t NetSenderServerLeaseContext::open(bool create)
{
    std::string boot;
    const std::string base = CSystem::sharedApplicationDataDirectory();
    if (base.empty() || !CSystem::systemBootIdentity(boot))
    {
        return NI_INVALID_STATE;
    }
    const std::string directory = CSystem::joinPath(CSystem::joinPath(base,
        "xueyelingshuang/NetServerManager"), boot);
    if (!create)
    {
        const int32_t state = CSystem::pathEntryStateUtf8(CSystem::joinPath(directory, "coordinator.bin"));
        if (state != 1)
        {
            return state == 0 ? NI_NOT_FOUND : NI_INVALID_STATE;
        }
    }
    else if (!CSystem::createDirectoriesUtf8(directory))
    {
        return NI_INVALID_STATE;
    }
    const uint32_t pid = CSystem::currentProcessPid();
    uint64_t birth = 0;
    // 上层IPC与发现接口用正int32表示PID，不能占用其无法寻址的实例。
    if (pid == 0 || pid > INT32_MAX || !CSystem::processIdentity(pid, birth) || birth == 0 ||
        !m_snapshot.open(directory, create))
    {
        return NI_INVALID_STATE;
    }
    m_pid = pid;
    m_birth = birth;
    return NI_OK;
}

int32_t NetSenderServerLeaseContext::load(bool stable)
{
    uint64_t current = 0;
    if (!m_snapshot.head(current))
    {
        return -1;
    }
    if (m_loaded && current == m_head)
    {
        return 1;
    }
    std::vector<uint8_t> bytes;
    const int32_t read = stable ? (m_snapshot.read(current, bytes) ? 1 : -1) : m_snapshot.readOnce(current, bytes);
    if (read != 1)
    {
        return read;
    }
    NetSenderServerLeaseRecord record;
    if (current != 0)
    {
        if (bytes.size() != 40 || std::memcmp(bytes.data(), "NSL1\0\0\0\0", 8) != 0)
        {
            return -1;
        }
        record.m_serial = ServerLeaseReadNumber(bytes.data() + 8);
        const uint64_t pid = ServerLeaseReadNumber(bytes.data() + 16);
        record.m_birth = ServerLeaseReadNumber(bytes.data() + 24);
        const uint64_t phase = ServerLeaseReadNumber(bytes.data() + 32);
        if (pid > UINT32_MAX || phase > 3 || record.m_serial == 0 ||
            (phase == 0 ? (pid != 0 || record.m_birth != 0) : (pid == 0 || record.m_birth == 0)))
        {
            return -1;
        }
        record.m_pid = static_cast<uint32_t>(pid);
        record.m_phase = static_cast<uint32_t>(phase);
    }
    m_record = record;
    m_head = current;
    m_loaded = true;
    return 1;
}

int32_t NetSenderServerLeaseContext::publish(const NetSenderServerLeaseRecord& record)
{
    std::vector<uint8_t> bytes(40, 0);
    std::memcpy(bytes.data(), "NSL1", 4);
    ServerLeaseWriteNumber(bytes.data() + 8, record.m_serial);
    ServerLeaseWriteNumber(bytes.data() + 16, record.m_pid);
    ServerLeaseWriteNumber(bytes.data() + 24, record.m_birth);
    ServerLeaseWriteNumber(bytes.data() + 32, record.m_phase);
    uint64_t published = 0;
    const int32_t result = m_snapshot.publish(m_head, bytes, published);
    if (result == 1)
    {
        m_record = record;
        m_head = published;
        m_loaded = true;
    }
    return result;
}

bool NetSenderServerLeaseContext::owns() const
{
    return m_claim != 0 && m_pid == CSystem::currentProcessPid() &&
        m_record.m_serial == m_claim && m_record.m_pid == m_pid && m_record.m_birth == m_birth;
}

int32_t NetSenderServerLeaseContext::alive(uint32_t pid, uint64_t birth)
{
    return CSystem::processInstanceState(pid, birth);
}

NetSenderServerLease::NetSenderServerLease() :
m_context(nullptr)
{

}

NetSenderServerLease::~NetSenderServerLease()
{
    release();
    delete static_cast<NetSenderServerLeaseContext*>(m_context);
    m_context = nullptr;
}

int32_t NetSenderServerLease::acquire(bool replace, uint32_t timeoutMs)
{
    bool existing = false;
    return acquire(replace, timeoutMs, existing);
}

int32_t NetSenderServerLease::acquire(bool replace, uint32_t timeoutMs, bool& existing)
try
{
    existing = false;
    if (timeoutMs > 30000)
    {
        return NI_INVALID_ARGUMENT;
    }
    const uint64_t start = CSystem::monotonicMilliseconds();
    NetSenderServerLeaseContext* context = static_cast<NetSenderServerLeaseContext*>(m_context);
    if (!context)
    {
        std::unique_ptr<NetSenderServerLeaseContext> candidate(new NetSenderServerLeaseContext);
        const int32_t opened = candidate->open(true);
        if (opened != NI_OK)
        {
            return opened;
        }
        context = candidate.release();
        m_context = context;
    }
    if (context->m_claim != 0 || context->m_pid != CSystem::currentProcessPid())
    {
        return NI_INVALID_STATE;
    }
    bool first = true;
    for (;;)
    {
        const uint64_t now = CSystem::monotonicMilliseconds();
        if (!first && (now < start || now - start >= timeoutMs))
        {
            return 0;
        }
        first = false;
        const int32_t loaded = context->load();
        if (loaded < 0)
        {
            return NI_INVALID_STATE;
        }
        if (loaded == 1)
        {
            NetSenderServerLeaseRecord candidate(context->m_record);
            if (context->m_observed && candidate.m_serial != context->m_target)
            {
                // 迟到替换只针对首次观察的旧代，不能停止获胜者的新代。
                return 0;
            }
            // 空闲初始代次也可能为0，首次完整观察与代次值分开记录。
            context->m_target = candidate.m_serial;
            context->m_observed = true;
            const int32_t active = candidate.m_pid == 0 ? 0 :
                NetSenderServerLeaseContext::alive(candidate.m_pid, candidate.m_birth);
            if (active < 0)
            {
                return NI_INVALID_STATE;
            }
            if (active == 0)
            {
                if (candidate.m_serial == UINT64_MAX)
                {
                    return NI_LIMIT_EXCEEDED;
                }
                const uint64_t before = CSystem::monotonicMilliseconds();
                if (timeoutMs != 0 && (before < start || before - start >= timeoutMs))
                {
                    return 0;
                }
                ++candidate.m_serial;
                candidate.m_pid = context->m_pid;
                candidate.m_birth = context->m_birth;
                candidate.m_phase = 1;
                const int32_t committed = context->publish(candidate);
                if (committed < 0)
                {
                    return NI_INVALID_STATE;
                }
                if (committed == 1)
                {
                    context->m_claim = candidate.m_serial;
                    const uint64_t after = CSystem::monotonicMilliseconds();
                    if (timeoutMs != 0 && (after < start || after - start >= timeoutMs))
                    {
                        return context->relinquish() ? 0 : NI_INVALID_STATE;
                    }
                    return 1;
                }
                // 普通常驻命令只核验抢先发布的实例，不追赶新代或替它修改状态。
                if (!replace)
                {
                    for (;;)
                    {
                        const int32_t observed = context->load();
                        if (observed < 0) { return NI_INVALID_STATE; }
                        if (observed == 1 && context->m_record.m_serial != context->m_target)
                        {
                            if (context->m_record.m_pid == 0) { return 0; }
                            const int32_t alive = NetSenderServerLeaseContext::alive(
                                context->m_record.m_pid, context->m_record.m_birth);
                            if (alive < 0) { return NI_INVALID_STATE; }
                            existing = alive == 1;
                            return 0;
                        }
                        // 获胜者可能只分配了候选序号。只读等待其公布资格，不创建资源或追逐替换。
                        const uint64_t check = CSystem::monotonicMilliseconds();
                        if (check < start || check - start >= timeoutMs) { return 0; }
                        CSystem::Sleep(1);
                    }
                }
            }
            else
            {
                if (!replace)
                {
                    existing = true;
                    return 0;
                }
                if (candidate.m_phase != 3)
                {
                    // 身份查询可能跨过总期限，不能在过期后才向旧实例发出停止请求。
                    const uint64_t before = CSystem::monotonicMilliseconds();
                    if (timeoutMs != 0 && (before < start || before - start >= timeoutMs))
                    {
                        return 0;
                    }
                    candidate.m_phase = 3;
                    if (context->publish(candidate) < 0)
                    {
                        return NI_INVALID_STATE;
                    }
                }
            }
        }
        const uint64_t retry = CSystem::monotonicMilliseconds();
        if ((!replace && (loaded != 0 || context->m_observed)) || retry < start || retry - start >= timeoutMs)
        {
            return 0;
        }
        CSystem::Sleep(1);
    }
}
catch (const std::bad_alloc&)
{
    return NI_NO_MEMORY;
}
catch (...)
{
    return NI_INVALID_STATE;
}

bool NetSenderServerLease::setReady(bool ready)
try
{
    NetSenderServerLeaseContext* context = static_cast<NetSenderServerLeaseContext*>(m_context);
    if (!context) { return false; }
    for (;;)
    {
        const int32_t loaded = context->load();
        if (loaded < 0) { return false; }
        if (loaded == 1)
        {
            if (!context->owns()) { return false; }
            if (context->m_record.m_phase == 3) { return !ready; }
            NetSenderServerLeaseRecord candidate(context->m_record);
            candidate.m_phase = ready ? 2 : 1;
            if (candidate.m_phase == context->m_record.m_phase) { return true; }
            const int32_t result = context->publish(candidate);
            if (result != 0) { return result == 1; }
        }
        // 竞争者可能已经把相同租约置为STOPPING。重读完整身份，不能把竞争误报为清理失败。
        CSystem::Sleep(1);
    }
}
catch (...)
{
    return false;
}

bool NetSenderServerLease::stopRequested(bool& requested)
try
{
    NetSenderServerLeaseContext* context = static_cast<NetSenderServerLeaseContext*>(m_context);
    if (!context || context->load(true) != 1 || !context->owns())
    {
        return false;
    }
    requested = context->m_record.m_phase == 3;
    return true;
}
catch (...)
{
    return false;
}

bool NetSenderServerLeaseContext::relinquish()
{
    while (m_claim != 0)
    {
        const int32_t loaded = load();
        if (loaded < 0) { return false; }
        if (loaded == 1)
        {
            if (!owns()) { return false; }
            NetSenderServerLeaseRecord idle(m_record);
            idle.m_pid = 0;
            idle.m_birth = 0;
            idle.m_phase = 0;
            const int32_t committed = publish(idle);
            if (committed < 0) { return false; }
            if (committed == 1) { m_claim = 0; return true; }
        }
        // 同代替换者可同时发布STOPPING。重新核验身份后释放，存储错误直接返回。
        CSystem::Sleep(1);
    }
    return true;
}

bool NetSenderServerLease::release()
try
{
    NetSenderServerLeaseContext* context = static_cast<NetSenderServerLeaseContext*>(m_context);
    if (!context)
    {
        return true;
    }
    if (!context->relinquish()) { return false; }
    if (!context->m_snapshot.close())
    {
        return false;
    }
    delete context;
    m_context = nullptr;
    return true;
}
catch (...)
{
    return false;
}

bool NetSenderServerLease::isClosed() const
{
    return m_context == nullptr;
}

int32_t NetSenderServerLease::findReady(int32_t specified, int32_t& pid)
try
{
    pid = 0;
    if (specified < 0)
    {
        return NI_INVALID_ARGUMENT;
    }
    NetSenderServerLeaseContext context;
    const int32_t opened = context.open(false);
    if (opened != NI_OK)
    {
        return opened;
    }
    if (context.load(true) != 1)
    {
        return NI_INVALID_STATE;
    }
    const NetSenderServerLeaseRecord& record = context.m_record;
    if (record.m_phase != 2 || record.m_pid > INT32_MAX ||
        (specified != 0 && record.m_pid != static_cast<uint32_t>(specified)))
    {
        return NI_NOT_FOUND;
    }
    const int32_t alive = NetSenderServerLeaseContext::alive(record.m_pid, record.m_birth);
    if (alive != 1)
    {
        return alive == 0 ? NI_NOT_FOUND : NI_INVALID_STATE;
    }
    pid = static_cast<int32_t>(record.m_pid);
    return NI_OK;
}
catch (const std::bad_alloc&)
{
    pid = 0;
    return NI_NO_MEMORY;
}
catch (...)
{
    pid = 0;
    return NI_INVALID_STATE;
}