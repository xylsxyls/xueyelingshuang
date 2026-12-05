#include "NetFacadeTestOwner.h"
#include "NetIpcAdapterTest.h"
#include "NetSenderLocalHubTest.h"
#include "NetInterfaceIpcTestCases.h"
#include "NetInterfaceIpcAuditOwner.h"
#include "NetSenderTestClient.h"
#include "NetSenderTestAccess.h"
#include <cstdio>
#include "NetGatewaySuiteCases.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "NetLocalTestCases.h"
#include "NetInterfaceTlsTestCases.h"
#include "NetRawLocalTestCases.h"
#include "SharedMemory/SharedMemoryAPI.h"
#include "ProcessWork/ProcessWorkAtomic.h"
#include "ProcessWork/ProcessWorkStorage.h"
#include "ProcessWork/ProcessWorkSharedQueue.h"
#include "CSystem/CSystemAPI.h"
#include "NetInterfaceTestAccess.h"
#include <chrono>
#include <cstring>
#include <sstream>
#include <stdexcept>
#include <vector>
#include <memory>
#ifdef _WIN32
#include <windows.h>
#else
#include "NetTestProcess.h"
#include <cstdlib>
#include <unistd.h>
#endif

/** 在栈上接收回调销毁前停止并回收本测试的ProcessWork任务
@param [in,out] work 借用的隔离测试实例；收尾后清空借用
@return NI_OK
*/
static int32_t StopIpcAuditReceiver(ProcessWork*& work)
{
    work->uninitReceive();
    work = nullptr;
    return NI_OK;
}

/** 带统一取消/时限的独立断言
@param [in] expected 预期条件
@param [in] detail 失败说明
*/
static void CheckIpc(bool expected, const char* detail)
{
    netTestCheckpoint();
    if (!expected)
    {
        throw std::runtime_error(detail);
    }
}

#ifdef _WIN32
NetInterfaceIpcAuditOwner::NetInterfaceIpcAuditOwner() : m_information(), m_job(nullptr)
{
}

NetInterfaceIpcAuditOwner::~NetInterfaceIpcAuditOwner()
{
    while (!close())
    {
        // 外层批次监督总时限；未确定退出时保留原句柄，不再按 PID 查找。
        Sleep(1);
    }
}

bool NetInterfaceIpcAuditOwner::start(const wchar_t* executable, std::wstring& command, bool suspended)
{
    if (m_job != nullptr || m_information.hProcess != nullptr || command.empty()) { return false; }
    m_job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (m_job == nullptr || !SetInformationJobObject(m_job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
    {
        return false;
    }
    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    if (!CreateProcessW(executable, &command[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW | CREATE_SUSPENDED,
        nullptr, nullptr, &startup, &m_information) || !AssignProcessToJobObject(m_job, m_information.hProcess))
    {
        return false;
    }
    return suspended || ResumeThread(m_information.hThread) != static_cast<DWORD>(-1);
}

const PROCESS_INFORMATION& NetInterfaceIpcAuditOwner::information() const
{
    return m_information;
}

/** 关闭本对象的一个内核句柄，失败时保留所有权供重试。
@param [in,out] handle 为空或由调用者独占的有效句柄
@return 句柄为空或成功关闭时为 true
*/
static bool CloseIpcAuditHandle(HANDLE& handle)
{
    if (handle != nullptr && !CloseHandle(handle)) { return false; }
    handle = nullptr;
    return true;
}

bool NetInterfaceIpcAuditOwner::close(DWORD (WINAPI *waitForExit)(HANDLE, DWORD))
{
    if (m_information.hProcess != nullptr)
    {
        DWORD waited = waitForExit(m_information.hProcess, 0);
        if (waited == WAIT_TIMEOUT)
        {
            // 即使子进程未能绑定作业，它仍保持挂起并由本对象负责回收。
            TerminateProcess(m_information.hProcess, 98);
            waited = waitForExit(m_information.hProcess, 2000);
        }
        if (waited != WAIT_OBJECT_0) { return false; }
    }
    if (m_job != nullptr)
    {
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION counts = {};
        if (!QueryInformationJobObject(m_job, JobObjectBasicAccountingInformation, &counts, sizeof(counts), nullptr))
        {
            return false;
        }
        if (counts.ActiveProcesses != 0)
        {
            if (!TerminateJobObject(m_job, 98)) { return false; }
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            do
            {
                if (!QueryInformationJobObject(m_job, JobObjectBasicAccountingInformation, &counts, sizeof(counts), nullptr))
                {
                    return false;
                }
                if (counts.ActiveProcesses == 0) { break; }
                if (std::chrono::steady_clock::now() >= deadline) { return false; }
                Sleep(1);
            } while (true);
        }
    }
    return CloseIpcAuditHandle(m_information.hThread) && CloseIpcAuditHandle(m_information.hProcess) &&
        CloseIpcAuditHandle(m_job);
}

/** 首次关闭注入系统等待失败，不修改调用者拥有的实际句柄。 */
static DWORD WINAPI IpcAuditWaitFailed(HANDLE, DWORD) { return WAIT_FAILED; }

/** 模拟已发出终止请求，退出通知仍未在该次等待区间送达。 */
static DWORD WINAPI IpcAuditWaitPending(HANDLE, DWORD) { return WAIT_TIMEOUT; }

/** 在独立审计进程中验证成功创建后的异常展开，观察句柄仅用于验证和负例回收
*/
static void IpcAuditOwnerExceptionCheck()
{
    wchar_t path[32768] = {};
    const DWORD length = GetModuleFileNameW(nullptr, path, 32768);
    CheckIpc(length > 0 && length < 32768, "owner regression executable path");
    // 首次CreateProcess/CRT异常可建立进程级惰性句柄；先完成并核对预热，再记录严格基线。
    {
        NetInterfaceIpcAuditOwner warmup;
        std::wstring command = L"\"" + std::wstring(path) + L"\" --ipc-audit=callback";
        CheckIpc(warmup.start(path, command, true), "owner regression warmup create");
        CheckIpc(warmup.close(), "owner regression warmup resources");
    }
    try
    {
        CheckIpc(false, "controlled checkpoint exception warmup");
    }
    catch (const std::runtime_error&)
    {
        // 只预热异常机制；下一条真实checkpoint仍会报告取消或超时。
    }
    DWORD before = 0;
    CheckIpc(GetProcessHandleCount(GetCurrentProcess(), &before) != FALSE, "owner regression handle baseline");
    {
        NetInterfaceIpcAuditOwner owner;
        std::wstring command = L"\"" + std::wstring(path) + L"\" --ipc-audit=callback";
        CheckIpc(owner.start(path, command, true), "start owned process for cleanup retry");
        const HANDLE original = owner.information().hProcess;
        CheckIpc(!owner.close(IpcAuditWaitFailed) && owner.information().hProcess == original,
            "failed wait dropped process ownership");
        CheckIpc(!owner.close(IpcAuditWaitPending) && owner.information().hProcess == original,
            "pending termination dropped process ownership");
        CheckIpc(owner.close() && !owner.information().hProcess && owner.close(), "retry failed to reap owned process");
    }
    std::unique_ptr<void, decltype(&CloseHandle)> observation(nullptr, CloseHandle);
    bool created = false;
    bool threw = false;
    DWORD createError = 0;
    DWORD duplicateError = 0;
    try
    {
        NetInterfaceIpcAuditOwner owner;
        std::wstring command = L"\"" + std::wstring(path) + L"\" --ipc-audit=callback";
        // 真实子进程保持挂起，异常必须由与正常审计相同的拥有者收敛。
        created = owner.start(path, command, true);
        createError = created ? 0 : GetLastError();
        CheckIpc(created, "owner regression create suspended child");
        HANDLE duplicate = nullptr;
        const BOOL duplicated = DuplicateHandle(GetCurrentProcess(), owner.information().hProcess,
            GetCurrentProcess(), &duplicate, SYNCHRONIZE | PROCESS_TERMINATE, FALSE, 0);
        duplicateError = duplicated ? 0 : GetLastError();
        observation.reset(duplicate);
        CheckIpc(duplicated != FALSE, "owner regression observation handle");
        CheckIpc(false, "controlled post-create checkpoint failure");
    }
    catch (const std::runtime_error&)
    {
        threw = true;
    }
    const bool exited = observation && WaitForSingleObject(observation.get(), 0) == WAIT_OBJECT_0;
    // 保留旧实现的负例可安全失败，不能让回归本身遗留挂起进程。
    if (observation && !exited)
    {
        TerminateProcess(observation.get(), 98);
        WaitForSingleObject(observation.get(), 2000);
    }
    observation.reset();
    DWORD after = 0;
    const bool counted = GetProcessHandleCount(GetCurrentProcess(), &after) != FALSE;
    if (!created || !threw || !exited || !counted || after != before)
    {
        std::fprintf(stderr, "IPC_AUDIT_OWNER_FAILED created=%u threw=%u exited=%u counted=%u handles=%lu/%lu create_error=%lu duplicate_error=%lu\n",
            created ? 1U : 0U, threw ? 1U : 0U, exited ? 1U : 0U, counted ? 1U : 0U,
            before, after, createError, duplicateError);
    }
    CheckIpc(created && threw && exited && counted && after == before,
        "post-create exception left a process, thread, job or observation handle");
    std::puts("IPC_AUDIT_OWNER_EXCEPTION process_exited=1 handles_restored=1 PASS");
}
#endif

void NetInterfaceIpcTestCases::localPackets()
{
    const uint8_t body[] = { 0, 0xff, 0x80 };
    NetSenderLocalPacketView packet = {};
    packet.m_kind = NET_LOCAL_OPEN;
    packet.m_packet = UINT64_C(0xfedcba9876543210);
    packet.m_source[0] = 1;
    packet.m_data = body;
    packet.m_size = sizeof(body);
    uint8_t encoded[60] = {};
    uint32_t required = 0;
    CheckIpc(NetSenderLocalPacket::encode(packet, encoded + 1, 59, required) == NI_OK && required == 59,
        "local TLS packet encode");
    const uint8_t prefix[] = { 'N', 'I', 'P', '2', 0, 0, 0, 1,
        0xfe, 0xdc, 0xba, 0x98, 0x76, 0x54, 0x32, 0x10, 1 };
    CheckIpc(std::memcmp(encoded + 1, prefix, sizeof(prefix)) == 0 && encoded[52] == 3 &&
        encoded[57] == 0 && encoded[58] == 0xff && encoded[59] == 0x80,
        "independent local header/body vector");
    NetSenderLocalPacketView view = {};
    CheckIpc(NetSenderLocalPacket::parse(encoded + 1, 59, view) == NI_OK &&
        view.m_packet == packet.m_packet && view.m_size == sizeof(body) &&
        std::memcmp(view.m_data, body, sizeof(body)) == 0 &&
        NetSenderLocalPacket::sameGeneration(view.m_source, packet.m_source), "unaligned local packet parse");
    for (uint32_t length = 0; length < 59; ++length)
    {
        CheckIpc(NetSenderLocalPacket::parse(encoded + 1, length, view) == NI_PROTOCOL_ERROR &&
            view.m_packet == 0 && view.m_data == nullptr, "truncated local packet accepted");
    }
    encoded[56] = 1;
    CheckIpc(NetSenderLocalPacket::parse(encoded + 1, 59, view) == NI_PROTOCOL_ERROR, "local reserved bit accepted");
    encoded[56] = 0;
    encoded[33] = 1;
    CheckIpc(NetSenderLocalPacket::parse(encoded + 1, 59, view) == NI_PROTOCOL_ERROR, "OPEN named an old target");
    encoded[33] = 0;
    packet.m_kind = NET_LOCAL_DATA;
    CheckIpc(NetSenderLocalPacket::encode(packet, encoded, sizeof(encoded), required) == NI_INVALID_ARGUMENT,
        "DATA missing destination generation");
    packet.m_target[0] = 2;
    packet.m_size = 16385;
    CheckIpc(NetSenderLocalPacket::encode(packet, encoded, sizeof(encoded), required) == NI_INVALID_ARGUMENT &&
        required == 0, "oversized IPC ciphertext");
    packet.m_size = 3;
    encoded[0] = 0x55;
    CheckIpc(NetSenderLocalPacket::encode(packet, encoded, 58, required) == NI_BUFFER_TOO_SMALL &&
        required == 59 && encoded[0] == 0x55, "short local output mutated");
    packet.m_kind = NET_LOCAL_ACK;
    packet.m_size = 0;
    packet.m_data = nullptr;
    CheckIpc(NetSenderLocalPacket::encode(packet, encoded, sizeof(encoded), required) == NI_OK &&
        required == 56 && NetSenderLocalPacket::parse(encoded, required, view) == NI_OK,
        "local ACK frame");
    packet.m_kind = NET_LOCAL_END;
    CheckIpc(NetSenderLocalPacket::encode(packet, encoded, sizeof(encoded), required) == NI_INVALID_ARGUMENT,
        "END with packet number");
    packet.m_packet = 0;
    CheckIpc(NetSenderLocalPacket::encode(packet, encoded, sizeof(encoded), required) == NI_OK,
        "local transport EOF frame");
    NetSenderLocalWindow window;
    for (uint64_t number = 1; number <= 8192; ++number)
    {
        CheckIpc(window.next() == number && window.published(number) == NI_OK, "unacknowledged local sequence admission");
    }
    CheckIpc(window.outstanding() == 8192 && window.next() == 8193 &&
        window.published(8194) == NI_INVALID_STATE && window.acknowledge(8193) == NI_PROTOCOL_ERROR,
        "local sequence gap or future acknowledgement");
    CheckIpc(window.acknowledge(2) == NI_OK && window.published(8193) == NI_OK &&
        window.acknowledge(2) == NI_OK && window.outstanding() == 8191 && window.acknowledge(8193) == NI_OK &&
        window.outstanding() == 0 && window.next() == 8194, "cumulative/duplicate ACK changed sequence accounting");
    CheckIpc(window.received(0) == NI_PROTOCOL_ERROR && window.received(1) == NI_OK &&
        window.received(1) == NI_NOT_FOUND && window.received(3) == NI_PROTOCOL_ERROR &&
        window.received(2) == NI_OK && window.receipt() == 2, "local receive sequence replay/gap");
}

/** 构造当前测试拥有的对象名
@param [in] prefix 固定前缀
@param [in] pid 对应进程号
@param [in] block 可选缓存号
@return 对象名
*/
static std::string TestIpcName(const char* prefix, int32_t pid, int32_t block = 0)
{
    std::ostringstream result;
    result << prefix << pid;
    if (block != 0)
    {
        result << '_' << block;
    }
    return result.str();
}

void NetInterfaceIpcTestCases::notifications()
{
    const std::string name = TestIpcName("NetGatewayTest_notify_", CSystem::currentProcessPid());
    Semaphore owner;
    Semaphore peer;
    CheckIpc(!peer.tryOpenProcessSemaphore(name) && peer.tryProcessSignal() < 0,
        "missing semaphore must not be created");
    owner.createProcessSemaphore(name, 1);
    CheckIpc(peer.tryOpenProcessSemaphore(name), "open existing semaphore");
    CheckIpc(peer.tryProcessSignal() == 0, "publish notification");
#ifdef _WIN32
    const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    for (int index = 0; index < 256; ++index)
    {
        CheckIpc(peer.tryProcessSignal() == 1, "full count must return busy without duplicate");
    }
    CheckIpc(std::chrono::steady_clock::now() - start < std::chrono::seconds(1), "full semaphore blocked");
#endif
    CheckIpc(owner.processWait(0) && !owner.processWait(0), "exactly one notification");
    peer.processSignal();
    CheckIpc(owner.processWait(0), "legacy signal compatibility");
    CheckIpc(peer.tryProcessSignal() == 0 && owner.processWait(0), "notification after draining");
    peer.closeProcessSemaphore();
    CheckIpc(peer.tryProcessSignal() < 0, "signal on closed object");
}

void NetInterfaceIpcTestCases::stalledReceiver()
{
    NetIpcAdapterTest::capacity();
}

void NetInterfaceIpcTestCases::publication()
{
    NetIpcAdapterTest::publication();
}

/** 可独立重建的测试长度，覆盖空消息和128KiB跨页消息
@param [in] index 消息序号0至39
@return 消息字节数
*/
static int32_t IpcPayloadSize(int32_t index)
{
    return index == 0 ? 0 : (index == 39 ? 131072 : index * 97 + 1);
}

NetInterfaceIpcReceiver::NetInterfaceIpcReceiver(int32_t parentPid) :
m_count(0), m_failed(false), m_parentPid(parentPid)
{

}

void NetInterfaceIpcReceiver::receive(int32_t sendPid, const char* buffer, int32_t length, MessageType type)
{
    const int32_t index = m_count.load();
    if (sendPid != m_parentPid || index >= 40 || length != IpcPayloadSize(index) ||
        static_cast<int32_t>(type) != 42 || (length != 0 && buffer == nullptr))
    {
        m_failed.store(true);
    }
    else
    {
        for (int32_t offset = 0; offset < length; ++offset)
        {
            if (static_cast<uint8_t>(buffer[offset]) != static_cast<uint8_t>(index + offset * 13))
            {
                m_failed.store(true);
                break;
            }
        }
    }
    if (m_count.fetch_add(1) + 1 >= 40 || m_failed.load())
    {
        m_done.signal();
    }
}

#ifdef __APPLE__
void NetInterfaceIpcTestCases::appleResources()
{
    const int32_t pid = CSystem::currentProcessPid();
    const std::string name = TestIpcName("PTA", pid);
    CheckIpc(!CSystem::processName(pid).empty(), "macOS live PID lookup");
    {
        SharedMemory owner(name, 8192, false);
        CheckIpc(!owner.isFailed() && owner.realSize() == 8192, "Apple create exact capacity");
        SharedMemory exclusive(name, 8192, false);
        SharedMemory oversized(name, 16384, true);
        CheckIpc(exclusive.isFailed() && oversized.isFailed(), "active mapping replaced or resized");
        uint8_t* writer = static_cast<uint8_t*>(owner.writeWithoutLock());
        CheckIpc(writer != nullptr, "map Apple writer");
        writer[8191] = 193;
        SharedMemory peer(name);
        uint8_t* reader = static_cast<uint8_t*>(peer.readWithoutLock());
        CheckIpc(reader && reader[8191] == 193 && peer.realSize() == 8192, "shared mapping contents");
        peer.close();
        reader = static_cast<uint8_t*>(peer.writeWithoutLock());
        CheckIpc(reader && reader[8191] == 193, "unmap/remap retained native shared object");
        reader[0] = 91;
        CheckIpc(writer[0] == 91, "bidirectional shared visibility");
    }
    SharedMemory absent(name);
    CheckIpc(absent.writeWithoutLock() == nullptr, "last mapping left an attachable stale object");
    SharedMemory replacement(name, 4096, false);
    CheckIpc(!replacement.isFailed() && replacement.realSize() == 4096, "new mapping generation");
    SharedMemory bad("../outside", 4096, false);
    CheckIpc(bad.isFailed(), "mapping escaped scope");
    SharedMemory anonymous("", 4096, false);
    CheckIpc(!anonymous.isFailed() && anonymous.writeWithoutLock(), "anonymous mapping");
    std::atomic<int32_t> value(3);
    std::atomic<int64_t> wide(INT64_C(0x100000001));
    CheckIpc(value.fetch_add(1) == 3 && value.fetch_sub(1) == 4 &&
        value.fetch_add(7) == 3 && value.fetch_sub(2) == 10 && value.load() == 8, "Apple int32 atomics");
    int32_t expected = 7;
    CheckIpc(!value.compare_exchange_strong(expected, 20) && expected == 8 &&
        value.compare_exchange_strong(expected, 20) && value.load() == 20, "Apple int32 compare exchange");
    CheckIpc(wide.fetch_add(1) == INT64_C(0x100000001) &&
        wide.fetch_sub(1) == INT64_C(0x100000002) &&
        wide.fetch_add(9) == INT64_C(0x100000001) &&
        wide.fetch_sub(2) == INT64_C(0x10000000A), "Apple int64 atomics");
    int64_t expectedWide = INT64_C(0x100000008);
    CheckIpc(wide.compare_exchange_strong(expectedWide, INT64_C(0x200000000)) &&
        wide.load() == INT64_C(0x200000000), "Apple int64 compare exchange");
}

#endif

#ifdef _WIN32
int NetInterfaceIpcTestCases::childMain(int32_t parentPid)
{
    NetInterfaceIpcReceiver receiver(parentPid);
    ProcessWork& work = ProcessWork::instance();
    ProcessWork* receiving = &work;
    NetFacadeTestOwner<ProcessWork*> receiveOwner(receiving, StopIpcAuditReceiver);
    work.addProcessReceiveCallback(&receiver);
    if (!work.initReceive(131072 + 12, 4))
    {
        work.uninitReceive();
        return 10;
    }
    Semaphore ready;
    const bool opened = ready.tryOpenProcessSemaphore(TestIpcName("NetGatewayTest_child_ready_", parentPid));
    const bool announced = opened && ready.tryProcessSignal() == 0;
    const bool done = announced && receiver.m_done.wait(10000);
    work.uninitReceive();
    return done && receiver.m_count.load() == 40 && !receiver.m_failed.load() ? 0 : 11;
}

void NetInterfaceIpcTestCases::childTransfer()
{
    const int32_t pid = CSystem::currentProcessPid();
    Semaphore ready;
    ready.createProcessSemaphore(TestIpcName("NetGatewayTest_child_ready_", pid), 1);
    wchar_t path[32768] = {};
    const DWORD length = GetModuleFileNameW(nullptr, path, 32768);
    CheckIpc(length > 0 && length < 32768, "test executable path");
    std::wostringstream arguments;
    arguments << L'"' << path << L"\" --ipc-child=" << pid;
    std::wstring command = arguments.str();
    netTestCheckpoint();
    NetInterfaceIpcAuditOwner owner;
    CheckIpc(owner.start(path, command), "start owned IPC child");
    const PROCESS_INFORMATION& child = owner.information();
    while (!ready.processWait(10))
    {
        CheckIpc(WaitForSingleObject(child.hProcess, 0) == WAIT_TIMEOUT, "IPC child exited during startup");
    }
    NetSenderIpcChannel sender;
    CheckIpc(sender.open(static_cast<int32_t>(child.dwProcessId), pid, 131072) == NET_SENDER_IPC_ACCEPTED,
        "open real child ProcessWork");
    for (int32_t index = 0; index < 40; ++index)
    {
        std::vector<uint8_t> payload(IpcPayloadSize(index));
        for (size_t offset = 0; offset < payload.size(); ++offset)
        {
            payload[offset] = static_cast<uint8_t>(index + offset * 13);
        }
        int32_t result;
        do
        {
            netTestCheckpoint();
            result = sender.trySend(payload.empty() ? nullptr : &payload[0],
                static_cast<uint32_t>(payload.size()), 42);
            if (NetSenderIpcChannel::retryable(result))
            {
                Sleep(1);
            }
        }
        while (NetSenderIpcChannel::retryable(result));
        CheckIpc(result == NET_SENDER_IPC_ACCEPTED, "real child send failed");
    }
    while (WaitForSingleObject(child.hProcess, 10) == WAIT_TIMEOUT)
    {
        netTestCheckpoint();
        // 接收者收到40包后可以先撤销共享入口再退出；不把正常收尾当作通知失败。
        sender.flushNotifications();
    }
    DWORD exitCode = 0;
    CheckIpc(GetExitCodeProcess(child.hProcess, &exitCode) && exitCode == 0, "real ProcessWork child rejected transfer");
    CheckIpc(owner.close(), "reap real ProcessWork child");
}

#endif

NetInterfaceIpcAuditReceiver::NetInterfaceIpcAuditReceiver(bool fail) :
m_throw(fail), m_count(0), m_bad(false)
{

}

void NetInterfaceIpcAuditReceiver::receive(int32_t sendPid, const char* buffer, int32_t length, MessageType type)
{
    if (sendPid != static_cast<int32_t>(CSystem::currentProcessPid()) || length != 4 || buffer == nullptr ||
        std::memcmp(buffer, "TEST", 4) != 0 || static_cast<int32_t>(type) != 42)
    {
        m_bad = true;
    }
    ++m_count;
    if (m_throw)
    {
        throw std::runtime_error("controlled IPC callback failure");
    }
}

void NetInterfaceIpcTestCases::runAuditChild(const std::wstring& mode)
{
#ifdef _WIN32
    wchar_t path[32768] = {};
    const DWORD size = GetModuleFileNameW(nullptr, path, 32768);
    CheckIpc(size > 0 && size < 32768, "audit executable path");
    std::wstring command = L"\"" + std::wstring(path) + L"\" --ipc-audit=" + mode;
    netTestCheckpoint();
    NetInterfaceIpcAuditOwner owner;
    CheckIpc(owner.start(path, command), "start owned IPC audit child");
    const PROCESS_INFORMATION& child = owner.information();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(mode == L"read" ? 10000 : 5000);
    DWORD waited = WAIT_TIMEOUT;
    while ((waited = WaitForSingleObject(child.hProcess, 10)) == WAIT_TIMEOUT && std::chrono::steady_clock::now() < deadline)
    {
        netTestCheckpoint();
    }
    DWORD code = 0;
    const bool exited = waited == WAIT_OBJECT_0 && GetExitCodeProcess(child.hProcess, &code) != FALSE &&
        std::chrono::steady_clock::now() < deadline;
    const bool cleaned = owner.close();
    std::printf("IPC_AUDIT mode=%ls exited=%u code=%u\n", mode.c_str(), exited ? 1 : 0, static_cast<uint32_t>(code));
    CheckIpc(exited && code == 0 && cleaned, "owned ProcessWork audit child failed or timed out");
#else
    char directory[] = "/tmp/NetGatewayTest-ipc-XXXXXX";
    CheckIpc(mkdtemp(directory) != nullptr, "create private IPC test directory");
    const std::string log = std::string(directory) + "/child.log";
    const std::string argument = "--ipc-audit=" + std::string(mode.begin(), mode.end());
    NetTestProcess child;
    int32_t code = -1;
    const bool started = child.start(CSystem::currentExecutablePathUtf8(), {argument}, log);
    const bool passed = started && child.wait(10000, code) == 1 && code == 0;
    if (started && !passed)
    {
        child.terminate();
        std::string output;
        if (child.output(output)) { std::fputs(output.c_str(), stderr); }
    }
    const bool logRemoved = std::remove(log.c_str()) == 0 || errno == ENOENT;
    const bool directoryRemoved = rmdir(directory) == 0;
    CheckIpc(passed && logRemoved && directoryRemoved, "owned POSIX IPC audit child or cleanup failed");
#endif
}

void NetInterfaceIpcTestCases::callbackIsolation()
{
    runAuditChild(L"receive-unwind");
#ifdef _WIN32
    runAuditChild(L"owner-unwind");
#endif
    runAuditChild(L"callback");
}

void NetInterfaceIpcTestCases::readSlotIsolation()
{
    runAuditChild(L"read");
    runAuditChild(L"read-crash");
}

void NetInterfaceIpcTestCases::initializationBounds()
{
    runAuditChild(L"init");
}

void NetInterfaceIpcTestCases::notificationCreationFailure()
{
    runAuditChild(L"semaphore");
}

void NetInterfaceIpcTestCases::invalidSendBounds()
{
    runAuditChild(L"send-bounds");
}

void NetInterfaceIpcTestCases::ipcCapacity()
{
    runAuditChild(L"gateway-capacity-open");
}

void NetInterfaceIpcTestCases::receiverOwnership()
{
    runAuditChild(L"gateway-receiver-owner");
}

void NetInterfaceIpcTestCases::externalReceiverCapacity()
{
    runAuditChild(L"gateway-external-capacity");
}

void NetInterfaceIpcTestCases::localReceiverCapacity()
{
    runAuditChild(L"gateway-local-capacity");
}

void NetInterfaceIpcTestCases::managedReceiverRollback()
{
    runAuditChild(L"gateway-managed-rollback");
}

int NetInterfaceIpcTestCases::auditChild(const std::string& mode)
{
    if (mode == "receive-unwind")
    {
        ProcessWork& work = ProcessWork::instance();
        const int32_t before = CTaskThreadManager::instance().count();
        for (uint32_t stage = 0; stage < 2; ++stage)
        {
            NetInterfaceIpcAuditReceiver receiver(false);
            ProcessWork* receiving = &work;
            bool injected = false;
            try
            {
                NetFacadeTestOwner<ProcessWork*> receiveOwner(receiving, StopIpcAuditReceiver);
                work.addProcessReceiveCallback(&receiver);
                CheckIpc(work.initReceive(64, 4), "unwind receiver initialized");
                if (stage != 0)
                {
                    CheckIpc(work.post(CSystem::currentProcessPid(), "TEST", 4, static_cast<MessageType>(42)),
                        "unwind receiver accepted real work");
                }
                injected = true;
                throw std::runtime_error("intentional IPC receiver interruption");
            }
            catch (const std::runtime_error&)
            {
            }
            CheckIpc(injected && receiving == nullptr && work.receiveBufferCount() == 0 &&
                CTaskThreadManager::instance().count() == before && !receiver.m_bad.load(),
                "unwind receiver callbacks and tasks reclaimed before stack destruction");
        }
        std::puts("IPC_RECEIVE_UNWIND_PASS stages=2");
        return 0;
    }

#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    if (mode == "exited-writer") { return 17; }
    if (mode == "owner-unwind")
    {
        IpcAuditOwnerExceptionCheck();
        return 0;
    }
#endif
    const int32_t pid = static_cast<int32_t>(CSystem::currentProcessPid());
#ifdef _WIN32
    if (mode == "gateway-managed-rollback")
    {
        ProcessWork& work = ProcessWork::instance();
        NetInterfaceIpcAuditReceiver receiver(false);
        ProcessWork* receiving = &work;
        NetFacadeTestOwner<ProcessWork*> receiveOwner(receiving, StopIpcAuditReceiver);
        work.initPostThread();
        work.addProcessReceiveCallback(&receiver);
        const int32_t threads = CTaskThreadManager::instance().count();
        uint64_t identity = 0;
        CheckIpc(CSystem::processIdentity(pid, identity), "managed rollback process identity");
        SharedMemory directoryMemory("P3D" + std::to_string(pid), sizeof(ProcessWorkSharedDirectory), true);
        ProcessWorkSharedDirectory* directory = static_cast<ProcessWorkSharedDirectory*>(directoryMemory.writeWithoutLock());
        CheckIpc(directory != nullptr, "managed rollback owns discovery reference");
        const uint32_t next = static_cast<uint32_t>(ProcessWorkAtomic::load(&directory->m_nextSession) + 1);
        const std::string name = ProcessWorkChannel::objectName('R', pid, identity, next);
        HANDLE incompatible = CreateEventA(nullptr, TRUE, FALSE, name.c_str());
        CheckIpc(incompatible != nullptr, "managed rollback controlled notification collision");
        bool valid = true;
        {
            NetSenderTestClient<NetSender, NetSenderClient> sender;
            valid = sender.prepareGateway() == NI_INVALID_STATE;
            CloseHandle(incompatible);
            valid = work.receiveBufferCount() == 0 && CTaskThreadManager::instance().count() == threads && valid;
            const int32_t retried = sender.prepareGateway();
            valid = retried == NI_OK && valid;
            if (retried == NI_OK)
            {
                work.post(pid, "TEST", 4, static_cast<MessageType>(42));
                work.post(pid, "TEST", 4, static_cast<MessageType>(42));
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
                while (receiver.m_count.load() < 2 && std::chrono::steady_clock::now() < deadline)
                {
                    CSystem::sleepPrecise(1);
                }
                valid = receiver.m_count.load() == 2 && !receiver.m_bad.load() &&
                    std::chrono::steady_clock::now() < deadline && valid;
            }
            sender.releaseGateway();
        }
        work.uninitReceive();
        CheckIpc(valid, "failed Hub init preserved the existing Post task and callback for a real retry");
        return 0;
    }
#endif
    if (mode == "gateway-capacity-open")
    {
        const int32_t sizes[] = { 16384, 16451, 16452, 65548 };
        for (size_t index = 0; index < sizeof(sizes) / sizeof(sizes[0]); ++index)
        {
            ProcessWorkChannel receiver;
            CheckIpc(receiver.openReceiver(sizes[index], 2, 0, 0, 0, 0), "capacity receiver initialized");
            receiver.publish();
            NetSenderIpcChannel sender;
            const int32_t opened = sender.open(pid, pid, 16440);
            if (sizes[index] < 16452)
            {
                CheckIpc(opened == NET_SENDER_IPC_TOO_LARGE, "undersized declared receiver rejected at open");
                CheckIpc(sender.trySend(nullptr, 0, 0) == NET_SENDER_IPC_UNAVAILABLE,
                    "failed open did not keep a usable half-channel");
                CheckIpc(sender.open(pid, pid, static_cast<uint32_t>(sizes[index] - 12)) == NET_SENDER_IPC_ACCEPTED,
                    "low-level sender can explicitly use a smaller declared payload limit");
            }
            else
            {
                CheckIpc(opened == NET_SENDER_IPC_ACCEPTED, "exact or larger gateway receiver accepted");
            }
            LockFreeQueue<char*> packets;
            Semaphore delivered;
            std::atomic<int32_t> full(0);
            receiver.pump(packets, delivered, full);
            const uint32_t limit = static_cast<uint32_t>(sizes[index] < 16452 ? sizes[index] - 12 : 16440);
            std::vector<uint8_t> bytes(limit + 1, 0);
            for (uint32_t at = 0; at < bytes.size(); ++at)
            {
                bytes[at] = static_cast<uint8_t>(at * 29 + 7);
            }
            CheckIpc(sender.trySend(bytes.data(), limit + 1, 42) == NET_SENDER_IPC_TOO_LARGE,
                "one byte above configured body rejected without consuming quota");
            CheckIpc(sender.trySend(bytes.data(), limit, 42) == NET_SENDER_IPC_ACCEPTED,
                "exact configured body committed");
            CheckIpc(receiver.pump(packets, delivered, full) == 1, "exact body copied once");
            char* packet = nullptr;
            CheckIpc(packets.pop(&packet) && packet != nullptr, "complete body observable");
            std::unique_ptr<char[]> owned(packet);
            int32_t fields[3] = {};
            std::memcpy(fields, packet, sizeof(fields));
            CheckIpc(fields[0] == pid && fields[1] == 42 && static_cast<uint32_t>(fields[2]) == limit &&
                std::memcmp(packet + 12, bytes.data(), limit) == 0 && packets.empty(), "all body bytes and metadata exact");
            receiver.stop();
            CheckIpc(sender.trySend(bytes.data(), limit, 42) == NET_SENDER_IPC_UNAVAILABLE, "stopped generation rejected");
        }
        return 0;
    }
    if (mode == "gateway-receiver-owner")
    {
        ProcessWork& work = ProcessWork::instance();
        NetInterfaceIpcAuditReceiver receiver(false);
        ProcessWork* receiving = &work;
        NetFacadeTestOwner<ProcessWork*> receiveOwner(receiving, StopIpcAuditReceiver);
        work.addProcessReceiveCallback(&receiver);
        CheckIpc(work.initReceive(256, 4), "foreign receiver initialized");
        const int32_t threads = CTaskThreadManager::instance().count();
        bool valid = true;
        {
            NetSenderTestClient<NetSender, NetSenderClient> sender;
            valid = sender.prepareGateway() == NI_INVALID_STATE;
            sender.releaseGateway();
        }
        valid = valid && work.receiveBufferCount() == 4 && CTaskThreadManager::instance().count() == threads;
        const int32_t external = NetSenderDesktopBackend::prepareExternalReceiver();
        valid = external == NI_INVALID_STATE && valid;
        int32_t sent = PROCESS_WORK_UNAVAILABLE;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        if (work.receiveBufferCount() == 4)
        {
            do
            {
                sent = work.trySend(pid, "TEST", 4, static_cast<MessageType>(42));
                if (sent != PROCESS_WORK_BUSY && sent != PROCESS_WORK_CAPACITY && sent != PROCESS_WORK_RESOURCE)
                {
                    break;
                }
                CSystem::sleepPrecise(1);
            } while (std::chrono::steady_clock::now() < deadline);
            while (receiver.m_count.load() == 0 && std::chrono::steady_clock::now() < deadline)
            {
                CSystem::sleepPrecise(1);
            }
        }
        valid = sent == PROCESS_WORK_SENT && receiver.m_count.load() == 1 && !receiver.m_bad.load() &&
            std::chrono::steady_clock::now() < deadline && valid;
        work.uninitReceive();
        if (external == NI_OK)
        {
            NetSenderDesktopBackend::externalReceiverStopped();
        }
        CheckIpc(valid, "gateway refusal preserved the foreign receiver, callbacks and actual self delivery");
        return 0;
    }
    if (mode == "gateway-external-capacity")
    {
        ProcessWork& work = ProcessWork::instance();
        const int32_t threads = CTaskThreadManager::instance().count();
        bool valid = NetSenderDesktopBackend::prepareExternalReceiver() == NI_OK;
        {
            NetSenderTestClient<NetSender, NetSenderClient> sender;
            valid = sender.prepareGateway() == NI_INVALID_STATE && valid;
            sender.releaseGateway();
        }
        const int32_t sizes[] = { 16384, 16451, 16452, 65548 };
        for (size_t index = 0; index < sizeof(sizes) / sizeof(sizes[0]); ++index)
        {
            valid = NetSenderDesktopBackend::prepareExternalReceiver() == NI_OK && valid;
            CheckIpc(work.initReceive(sizes[index], 4), "external receiver started");
            const int32_t expected = sizes[index] < 16452 ? NI_BUFFER_TOO_SMALL : NI_OK;
            {
                NetSenderTestClient<NetSender, NetSenderClient> sender;
                valid = sender.prepareGateway() == expected && valid;
                NetSenderClient* handle = nullptr;
                const int32_t created = NetSender::instance().createClient(handle);
                valid = created == NI_OK && handle != nullptr && valid;
                if (handle != nullptr)
                {
                    valid = NetSender::instance().prepareGateway(handle) == expected && valid;
                }
                sender.releaseGateway();
                if (handle != nullptr)
                {
                    valid = NetSender::instance().destroyClient(handle) == NI_OK && valid;
                }
            }
            valid = work.receiveBufferCount() == 4 && NetSenderDesktopBackend::externalReceiverStopped() == NI_INVALID_STATE && valid;
            work.uninitReceive();
            valid = NetSenderDesktopBackend::externalReceiverStopped() == NI_OK && valid;
            valid = CTaskThreadManager::instance().count() == threads && valid;
        }
        CheckIpc(valid, "external C++ facade setup rejects small capacity, preserves ownership and supports retry");
        return 0;
    }
    if (mode == "gateway-local-capacity")
    {
        ProcessWork& work = ProcessWork::instance();
        bool valid = true;
        const int32_t sizes[] = { 0, 16384, 16451, 16452 };
        for (size_t index = 0; index < sizeof(sizes) / sizeof(sizes[0]); ++index)
        {
            NetSenderLocalInbox inbox;
            work.addProcessReceiveCallback(&inbox);
            if (sizes[index] != 0)
            {
                CheckIpc(work.initReceive(sizes[index], 4), "local receiver initialized");
            }
            NetLocalTestProbe secureListener(true);
            NetRawLocalTestProbe rawListener(true);
            {
                NetSenderLocal secure(inbox), raw(inbox);
                const int32_t expected = sizes[index] == 0 ? NI_INVALID_STATE :
                    (sizes[index] < 16452 ? NI_BUFFER_TOO_SMALL : NI_OK);
                valid = secure.listen(NetInterfaceTlsTestPair::options(true, "localhost"), &secureListener) == expected && valid;
                if (expected == NI_OK)
                {
                    valid = raw.listenRaw(NetInterfaceTlsTestPair::strongRandom, nullptr, &rawListener) == NI_INVALID_STATE && valid;
                }
                secure.shutdown();
                valid = raw.listenRaw(NetInterfaceTlsTestPair::strongRandom, nullptr, &rawListener) == expected && valid;
                raw.shutdown();
            }
            work.uninitReceive();
        }
        CheckIpc(valid, "TLS and opaque local entry points reject missing or undersized receivers before ready");
        return 0;
    }
#ifdef _WIN32
    if (mode == "read" || mode == "read-crash")
    {
        // 保留已退出子进程的原始句柄，检查创建标识仍可查的回收分支。
        NetInterfaceIpcAuditOwner owner;
        const PROCESS_INFORMATION& child = owner.information();
        uint64_t childIdentity = 0;
        if (mode == "read-crash")
        {
            wchar_t executable[32768] = {};
            const DWORD length = GetModuleFileNameW(nullptr, executable, 32768);
            if (length == 0 || length >= 32768) { return 32; }
            std::wstring command = L"\"" + std::wstring(executable) + L"\" --ipc-audit=exited-writer";
            if (!owner.start(executable, command)) { return 32; }
            FILETIME created = {}, exited = {}, kernel = {}, user = {};
            if (WaitForSingleObject(child.hProcess, 2000) != WAIT_OBJECT_0 ||
                !GetProcessTimes(child.hProcess, &created, &exited, &kernel, &user))
            {
                return 33;
            }
            childIdentity = (static_cast<uint64_t>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
        }
        const int32_t phases = mode == "read" ? 1 : 4;
        for (int32_t phase = 0; phase < phases; ++phase)
        {
            ProcessWorkChannel receiver;
            if (!receiver.openReceiver(64, 3, 0, 0, 0, 0)) { return 34; }
            receiver.publish();
            SharedMemory directoryMemory("P3D" + std::to_string(pid));
            ProcessWorkSharedDirectory* directory = static_cast<ProcessWorkSharedDirectory*>(directoryMemory.writeWithoutLock());
            if (directory == nullptr) { return 34; }
            SharedMemory controlMemory(ProcessWorkChannel::objectName('C', pid, directory->m_identity, static_cast<uint32_t>(directory->m_session)));
            ProcessWorkSharedControl* control = static_cast<ProcessWorkSharedControl*>(controlMemory.writeWithoutLock());
            if (control == nullptr) { return 34; }
            ProcessWorkStorage storage(pid, directory->m_identity, static_cast<uint32_t>(directory->m_session),
                64, 3, false, ProcessWorkMemoryConfig());
            ProcessWorkSharedBlock* first = storage.block(1);
            ProcessWorkSharedBlock* second = storage.block(2);
            if (first == nullptr || second == nullptr) { return 34; }
            LockFreeQueue<char*> packets;
            Semaphore delivered;
            std::atomic<int32_t> full(0);
            if (mode == "read")
            {
                NetSenderIpcChannel sender;
                if (sender.open(pid, pid, 52) != NET_SENDER_IPC_ACCEPTED) { return 35; }
                receiver.pump(packets, delivered, full);
                const int64_t token = control->m_peers[0].m_token;
                if (token <= 0 || !ProcessWorkAtomic::replace(&first->m_owner, static_cast<int64_t>(0), token))
                {
                    return 35;
                }
                // 未提交写者没有占读取环；其他线程已提交正文可以交付，自己的占用仍须保留。
                if (sender.trySend(reinterpret_cast<const uint8_t*>("TEST"), 4, 11) != NET_SENDER_IPC_ACCEPTED ||
                    receiver.pump(packets, delivered, full) != 1 || first->m_owner != token) { return 36; }
                char* packet = nullptr;
                if (!packets.pop(&packet) || packet == nullptr) { return 36; }
                std::unique_ptr<char[]> owned(packet);
                int32_t header[3] = {};
                std::memcpy(header, packet, sizeof(header));
                if (header[1] != 11 || header[2] != 4 || std::memcmp(packet + 12, "TEST", 4) != 0)
                {
                    return 36;
                }
                ProcessWorkAtomic::replace(&first->m_owner, token, static_cast<int64_t>(0));
                const int32_t expected[] = { 17, 19 };
                for (int32_t i = 0; i < 2; ++i)
                {
                    if (sender.trySend(reinterpret_cast<const uint8_t*>("TEST"), 4, expected[i]) != NET_SENDER_IPC_ACCEPTED) { return 36; }
                }
                if (receiver.pump(packets, delivered, full) != 2) { return 36; }
                for (int32_t i = 0; i < 2; ++i)
                {
                    packet = nullptr;
                    if (!packets.pop(&packet) || packet == nullptr) { return 36; }
                    owned.reset(packet);
                    std::memcpy(header, packet, sizeof(header));
                    if (header[1] != expected[i] || header[2] != 4 || std::memcmp(packet + 12, "TEST", 4) != 0)
                    {
                        return 36;
                    }
                }
                if (!packets.empty()) { return 36; }
            }
            else
            {
                const int32_t dead = static_cast<int32_t>(child.dwProcessId);
                control->m_peers[0].m_pid = dead;
                control->m_peers[0].m_identity = childIdentity;
                control->m_peers[0].m_token = control->m_nextToken = 7;
                first->m_owner = 7;
                SharedMemory memory(ProcessWorkChannel::objectName('B', pid, directory->m_identity,
                    static_cast<uint32_t>(directory->m_session), 1, static_cast<uint32_t>(first->m_generation)));
                char* data = static_cast<char*>(memory.writeWithoutLock());
                if (data == nullptr) { return 34; }
                const int32_t header[] = { dead, 42, 4 };
                if (phase >= 1) { std::memcpy(data, header, 12); std::memcpy(data + 12, "TEST", 4); }
                ProcessWorkSharedQueue queue(storage, *control);
                uint32_t hint = 1;
                if (phase >= 2 && !queue.enqueue(7, 1, false, 3, hint)) { return 35; }
                if (phase == 3)
                {
                    uint64_t identity = 0;
                    if (!CSystem::processIdentity(pid, identity))
                    {
                        return 35;
                    }
                    control->m_peers[1].m_pid = pid;
                    control->m_peers[1].m_identity = identity;
                    control->m_peers[1].m_token = control->m_nextToken = 8;
                    second->m_owner = 8;
                }
                int32_t copied = 0;
                const uint64_t reclaimDeadline = NetSenderSubmission::now() + 3000;
                do
                {
                    copied += receiver.pump(packets, delivered, full);
                    if (first->m_owner == 0) { break; }
                    CSystem::sleepPrecise(1);
                }
                while (NetSenderSubmission::now() < reclaimDeadline);
                if (NetSenderSubmission::now() >= reclaimDeadline || copied != (phase >= 2 ? 1 : 0) || first->m_owner != 0 ||
                    (phase == 3 && second->m_owner != 8)) { return 36; }
                if (phase >= 2)
                {
                    char* packet = nullptr;
                    if (!packets.pop(&packet) || packet == nullptr) { return 36; }
                    std::unique_ptr<char[]> owned(packet);
                    if (std::memcmp(packet, header, 12) != 0 || std::memcmp(packet + 12, "TEST", 4) != 0)
                    {
                        return 36;
                    }
                }
                if (!packets.empty()) { return 36; }
            }
        }
        return 0;
    }
#endif
    if (mode == "send-bounds")
    {
#ifdef _WIN32
        SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
#endif
        ProcessWork& work = ProcessWork::instance();
        const MessageType type = static_cast<MessageType>(42);
        const std::string name = TestIpcName("NetGatewayTest_send_bounds_", pid);
        CheckIpc(work.setReceiveName(name), "isolated send-bounds receive name");
        // 原实现在第一个负长度post中发生实际越界复制；父runner有总期限并核对退出码。
        work.post(pid, "TEST", -1, type);
        work.post(name, "TEST", -1, type);
        work.post(pid, "TEST", INT32_MAX, type);
        work.post(name, "TEST", INT32_MAX, type);
        NetInterfaceIpcAuditReceiver receiver(false);
        ProcessWork* receiving = &work;
        NetFacadeTestOwner<ProcessWork*> receiveOwner(receiving, StopIpcAuditReceiver);
        work.addProcessReceiveCallback(&receiver);
        if (!work.initReceive(64, 4)) { work.uninitReceive(); return 37; }
        work.initPostThread();
        work.send(pid, "TEST", -1, type);
        work.send(name, "TEST", -1, type);
        // v2按声明块容量校验，不把Windows页尾余量当成有效正文容量。
        const std::vector<char> oversized(53, 'x');
        if (work.trySend(pid, oversized.data(), static_cast<int32_t>(oversized.size()), type) != PROCESS_WORK_TOO_LARGE)
        {
            work.uninitReceive();
            return 38;
        }
        for (uint32_t index = 0; index < 8; ++index)
        {
            work.send(pid, oversized.data(), static_cast<int32_t>(oversized.size()), type);
        }
        CheckIpc(work.post(pid, "TEST", 4, type) && work.post(name, "TEST", 4, type),
            "valid posts accepted after invalid lengths");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (receiver.m_count.load() < 2 && std::chrono::steady_clock::now() < deadline)
        {
            CSystem::sleepPrecise(1);
        }
        const bool passed = receiver.m_count.load() == 2 && !receiver.m_bad.load() &&
            std::chrono::steady_clock::now() < deadline;
        work.uninitReceive();
        return passed ? 0 : 38;
    }
#ifdef _WIN32
    if (mode == "semaphore")
    {
        ProcessWork& work = ProcessWork::instance();
        const std::string receiverName = TestIpcName("NetGatewayTest_notification_", pid);
        CheckIpc(work.setReceiveName(receiverName), "isolated notification receive name");
        NetInterfaceIpcAuditReceiver receiver(false);
        ProcessWork* receiving = &work;
        NetFacadeTestOwner<ProcessWork*> receiveOwner(receiving, StopIpcAuditReceiver);
        work.initPostThread();
        work.addProcessReceiveCallback(&receiver);
        uint64_t identity = 0;
        if (!CSystem::processIdentity(pid, identity))
        {
            work.uninitReceive(); return 28;
        }
        SharedMemory directoryMemory("P3D" + std::to_string(pid), sizeof(ProcessWorkSharedDirectory), true);
        ProcessWorkSharedDirectory* directory = static_cast<ProcessWorkSharedDirectory*>(directoryMemory.writeWithoutLock());
        if (directory == nullptr) { work.uninitReceive(); return 28; }
        const uint32_t next = static_cast<uint32_t>(ProcessWorkAtomic::load(&directory->m_nextSession) + 1);
        const std::string name = ProcessWorkChannel::objectName('R', pid, identity, next);
        HANDLE incompatible = CreateEventA(nullptr, TRUE, FALSE, name.c_str());
        if (incompatible == nullptr)
        {
            work.uninitReceive();
            return 28;
        }
        const bool initialized = work.initReceive(64, 4);
        CloseHandle(incompatible);
        if (initialized)
        {
            work.uninitReceive();
            return 29;
        }
        // 不重建发送线程、不重登回调、不显式uninit；失败初始化必须只撤销自己的资源。
        if (!work.initReceive(64, 4))
        {
            work.uninitReceive();
            return 30;
        }
        CheckIpc(work.post(pid, "TEST", 4, static_cast<MessageType>(42)) &&
            work.post(receiverName, "TEST", 4, static_cast<MessageType>(42)), "posts accepted after notification recovery");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (receiver.m_count.load() < 2 && std::chrono::steady_clock::now() < deadline)
        {
            CSystem::sleepPrecise(1);
        }
        const bool passed = receiver.m_count.load() == 2 && !receiver.m_bad.load() &&
            std::chrono::steady_clock::now() < deadline;
        work.uninitReceive();
        return passed ? 0 : 31;
    }
#endif
    if (mode != "callback" && mode != "init")
    {
        return 23;
    }
    ProcessWork& work = ProcessWork::instance();
    NetInterfaceIpcAuditReceiver throwing(true);
    NetInterfaceIpcAuditReceiver good(false);
    ProcessWork* receiving = &work;
    NetFacadeTestOwner<ProcessWork*> receiveOwner(receiving, StopIpcAuditReceiver);
    if (mode == "callback")
    {
        work.addProcessReceiveCallback(&throwing);
        work.addProcessReceiveCallback(nullptr);
    }
    work.addProcessReceiveCallback(&good);
    if (mode == "init" && (work.initReceive(0, 1) || work.initReceive(16, 0) || work.initReceive(16, -1)))
    {
        work.uninitReceive();
        return 24;
    }
    if (!work.initReceive(64, 4))
    {
        work.uninitReceive();
        return 25;
    }
    if (mode == "init" && work.initReceive(64, 4))
    {
        work.uninitReceive();
        return 26;
    }
    NetSenderIpcChannel sender;
    bool passed = sender.open(pid, pid, 52) == NET_SENDER_IPC_ACCEPTED;
    for (uint32_t i = 0; passed && i < 2; ++i)
    {
        const auto sendDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        int32_t result = NET_SENDER_IPC_BUSY;
        while (NetSenderIpcChannel::retryable(result) && std::chrono::steady_clock::now() < sendDeadline)
        {
            result = sender.trySend(reinterpret_cast<const uint8_t*>("TEST"), 4, 42);
            if (NetSenderIpcChannel::retryable(result)) { CSystem::sleepPrecise(1); }
        }
        passed = result == NET_SENDER_IPC_ACCEPTED && std::chrono::steady_clock::now() < sendDeadline;
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (passed && good.m_count.load() < 2 && std::chrono::steady_clock::now() < deadline)
    {
        passed = sender.flushNotifications() >= 0;
        CSystem::sleepPrecise(1);
    }
    passed = passed && good.m_count.load() == 2 && !good.m_bad.load() &&
        (mode != "callback" || (throwing.m_count.load() == 2 && !throwing.m_bad.load())) &&
        std::chrono::steady_clock::now() < deadline;
    sender.close();
    work.uninitReceive();
    return passed ? 0 : 27;
}

void NetInterfaceIpcTestCases::queueLifecycle()
{
    LockFreeQueue<int32_t> queue;
    int32_t value = 99;
    CheckIpc(!queue.pop(&value) && value == 99, "empty queue changed output");
    queue.push(7);
    CheckIpc(queue.pop(&value) && value == 7 && queue.empty(), "normal queue lifecycle");
    queue.destroy();
    queue.push(9);
    CheckIpc(!queue.pop(&value) && queue.empty() && queue.size() == 0 && value == 7,
        "destroyed queue must reject publication without abort or leaked nodes");
    queue.init();
    queue.push(11);
    CheckIpc(queue.pop(&value) && value == 11 && queue.empty(), "queue failed to recover after init");
}



void NetInterfaceIpcTestCases::inboxIsolation()
{
    CheckIpc(NetSenderLocalHubTest::run() == 0, "bounded inbox isolation and full-window FIFO");
}

void NetInterfaceIpcTestCases::hubLifecycle()
{
    NetIpcAdapterTest::lifecycle();
}