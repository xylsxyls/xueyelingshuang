#include "NetClientSupervisorTest.h"
#include "NetClientControlAtomicTest.h"
#include "NetClientTestHost.h"
#include "../../NetGatewayTest/NetGatewayTest/NetGatewayProcessSystem.h"
#include "../../NetClientManager/NetClientManager/NetClientManager.h"
#include "NetSender/NetSenderAPI.h"
#include "NetInterface/NetInterfaceAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <cstdlib>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#include <sddl.h>
#else
#include <unistd.h>
#endif

uint32_t NetClientSupervisorTestSystem::m_unobservablePid = 0;
int32_t NetClientSupervisorTestSystem::processInstanceState(uint32_t pid, uint64_t birth)
{
    if (pid != 0 && m_unobservablePid == pid) { return -1; }
    return CSystem::processInstanceState(pid, birth);
}
std::function<void()> NetClientSupervisorTestSystem::m_beforeCommit;
bool NetClientSupervisorTestSystem::m_rejectSnapshotCommit = false;
#ifdef _WIN32
bool NetClientSupervisorTestSystem::m_failNextSnapshotFlush = false;
bool NetClientSupervisorTestSystem::m_failNextBodyFlush = false;
bool NetClientSupervisorTestSystem::flushFileHandle(intptr_t file, uint32_t* error)
{
    if (!m_failNextBodyFlush) { return CSystem::flushFileHandle(file, error); }
    m_failNextBodyFlush = false;
    if (error) { *error = ERROR_WRITE_FAULT; }
    return false;
}
bool NetClientSupervisorTestSystem::flushSharedAtomicFile(const std::vector<uint64_t>& state)
{
    if (m_failNextSnapshotFlush) { m_failNextSnapshotFlush = false; return false; }
    return CSystem::flushSharedAtomicFile(state);
}
#endif
bool NetClientSupervisorTestSystem::m_failChildIdentity = false;
uint32_t NetClientSupervisorTestSystem::m_childIdentityFailures = 0;
std::string* NetClientSupervisorTestSystem::m_ticketOutput = nullptr;
bool NetClientSupervisorTestSystem::processIdentity(uint32_t pid, uint64_t& birth)
{
    if (m_failChildIdentity && pid != CSystem::currentProcessPid())
    {
        m_failChildIdentity = false;
        ++m_childIdentityFailures;
        return false;
    }
    return CSystem::processIdentity(pid, birth);
}
int32_t NetClientSupervisorTestSystem::compareExchangeSharedAtomicFile(const std::vector<uint64_t>& state,
    uint32_t index, uint64_t& expected, uint64_t desired)
{
    if (index == 1 && m_rejectSnapshotCommit) { return -1; }
    if (index == 1 && m_beforeCommit)
    {
        std::function<void()> once;
        once.swap(m_beforeCommit);
        once();
    }
    return CSystem::compareExchangeSharedAtomicFile(state, index, expected, desired);
}

intptr_t* NetClientSupervisorTestSystem::m_snapshotReader = nullptr;
bool NetClientSupervisorTestSystem::m_rejectStartup = false;
std::function<bool()> NetClientSupervisorTestSystem::m_competingStart;
#ifndef _WIN32
bool NetClientSupervisorTestSystem::m_cancelProbe = false;
int32_t NetClientSupervisorTestSystem::m_probeExit = -1;
int32_t NetClientSupervisorTestSystem::pollProcessMonitor(uint64_t monitor, int32_t& code)
{
    const int32_t result = CSystem::pollProcessMonitor(monitor, code);
    if (m_cancelProbe && result == 1) { m_probeExit = code; }
    return result;
}
#endif
std::atomic<bool>* NetClientSupervisorTestSystem::m_stopOnWait = nullptr;
uint32_t NetClientSupervisorTestSystem::startChildProcess(const std::string& executable,
    const std::vector<std::string>& arguments, uint32_t& pid, uint64_t& monitor, bool breakaway)
{
#ifndef _WIN32
    if (m_cancelProbe) { return CSystem::startChildProcess("/bin/sleep", {"3"}, pid, monitor); }
#endif
    if (m_competingStart) { pid = 0; monitor = 0; return m_competingStart() ? 0 : 5; }
    if (m_rejectStartup) { pid = 0; monitor = 0; return 5; }
    return CSystem::startChildProcess(executable, arguments, pid, monitor, breakaway);
}

bool NetClientSupervisorTestSystem::readFileHandle(intptr_t file, uint64_t offset, uint8_t* bytes, uint32_t size,
    uint32_t* received, uint32_t* error)
{
    if (m_snapshotReader && *m_snapshotReader == -1)
    {
        *m_snapshotReader = CSystem::duplicateFileHandle(file);
    }
    return CSystem::readFileHandle(file, offset, bytes, size, received, error);
}

std::string NetClientSupervisorTestSystem::m_root;
std::vector<uint64_t> NetClientSupervisorTestSystem::m_manualOutputState;
std::vector<uint64_t> NetClientSupervisorTestSystem::m_stopCommitState;

bool NetClientSupervisorTestSystem::deleteFile(const std::wstring& path)
{
    uint64_t armed = 1;
    if (!m_stopCommitState.empty() &&
        CSystem::compareExchangeSharedAtomicFile(m_stopCommitState, 0, armed, 0) == 1)
    {
        uint64_t expected = 0;
        CSystem::compareExchangeSharedAtomicFile(m_stopCommitState, 1, expected, 1);
        const uint64_t begin = CSystem::monotonicMilliseconds();
        uint64_t resumed = 0;
        while (CSystem::readSharedAtomicFile(m_stopCommitState, 2, resumed) && resumed == 0 &&
            CSystem::monotonicMilliseconds() - begin < 10000)
        {
            CSystem::Sleep(1);
        }
        if (resumed != 1)
        {
            expected = 0;
            CSystem::compareExchangeSharedAtomicFile(m_stopCommitState, 3, expected, 1);
        }
    }
    return CSystem::deleteFile(path);
}

void NetClientSupervisorTestSystem::Sleep(uint32_t milliseconds)
{
    if (m_stopOnWait) { m_stopOnWait->store(true); }
    uint64_t enabled = 0;
    if (!m_manualOutputState.empty() && CSystem::readSharedAtomicFile(m_manualOutputState, 4, enabled) && enabled == 1)
    {
        uint64_t expected = 0;
        CSystem::compareExchangeSharedAtomicFile(m_manualOutputState, 5, expected, 1);
        uint64_t paused = 0;
        while (CSystem::readSharedAtomicFile(m_manualOutputState, 0, paused) && paused != 0)
        {
            CSystem::Sleep(1);
        }
    }
    CSystem::Sleep(milliseconds);
}

bool NetClientSupervisorTestSystem::writeTextOutput(const char* text, FILE* stream)
{
    if (m_ticketOutput && text && stream == stdout)
    {
        m_ticketOutput->append(text);
    }
    if (!m_manualOutputState.empty() && text != nullptr && std::string(text).find("CLIENT_GATEWAY_") == 0)
    {
        uint64_t expected = 0;
        if (CSystem::compareExchangeSharedAtomicFile(m_manualOutputState, 2, expected, 1) != 1)
        {
            return false;
        }
        const uint64_t start = CSystem::monotonicMilliseconds();
        uint64_t released = 0;
        for (;;)
        {
            if (!CSystem::readSharedAtomicFile(m_manualOutputState, 3, released)) { return false; }
            if (released == 1) { break; }
            if (CSystem::monotonicMilliseconds() - start >= 10000) { return false; }
            CSystem::Sleep(1);
        }
    }
    return CSystem::writeTextOutput(text, stream);
}


bool NetClientSupervisorTestSystem::guardLauncherValid(NetTestProcess& process)
{
    int32_t code = -1;
    const int32_t status = process.poll(code);
#ifdef _WIN32
    return status == 0;
#else
    return status == 0 || (status == 1 && code == 0);
#endif
}

bool NetClientSupervisorTestSystem::guardIdentity(NetTestProcess& process, const NetSenderGatewayRuntime& runtime)
{
    if (runtime.m_guardPid == 0 || runtime.m_guardBirth == 0 ||
        NetSenderGatewaySupervisor::alive(runtime.m_guardPid, runtime.m_guardBirth) != 1)
    {
        return false;
    }
#ifdef _WIN32
    return runtime.m_guardPid == process.pid();
#else
    return runtime.m_guardPid != process.pid();
#endif
}

bool NetClientSupervisorTestSystem::waitGuardExit(NetTestProcess& process, uint32_t pid, uint64_t birth, uint32_t timeoutMs)
{
    if (pid == 0 || birth == 0) { return false; }
    int32_t code = -1;
    const uint64_t begin = CSystem::monotonicMilliseconds();
    if (process.wait(timeoutMs, code) != 1 || code != 0) { return false; }
    for (;;)
    {
        const int32_t alive = NetSenderGatewaySupervisor::alive(pid, birth);
        if (alive == 0) { break; }
        const uint64_t now = CSystem::monotonicMilliseconds();
        if (alive < 0 || now < begin || now - begin >= timeoutMs) { return false; }
        CSystem::Sleep(1);
    }
    std::string output;
    const std::string expected = "GUARD_FIXTURE_EXIT pid=" + std::to_string(pid) +
        " birth=" + std::to_string(birth) + " code=0";
    return process.waitTree(1000) == 1 && process.output(output) &&
        (output.find(expected + "\n") != std::string::npos || output.find(expected + "\r\n") != std::string::npos);
}

std::string NetClientSupervisorTestSystem::sharedApplicationDataDirectory()
{
    return m_root.empty() ? NetGatewayProcessSystem::sharedApplicationDataDirectory() : m_root;
}

std::string NetClientSupervisorTestSystem::joinPath(const std::string& base, const std::string& name)
{
    if (name == "NetClientManager1.2.exe" || name == "NetClientManager1.2")
    {
        return CSystem::currentExecutablePathUtf8();
    }
    return CSystem::joinPath(base, name);
}

// 仅测试宿主重定向路径、同步点和指定的文件提交故障。
#define CSystem NetClientSupervisorTestSystem
#include "../../NetSender/NetSender/src/NetSenderGatewaySnapshot.cpp"
#include "../../NetSender/NetSender/src/NetSenderGatewayCoordinator.cpp"
#include "../../NetSender/NetSender/src/NetSenderGatewaySupervisor.cpp"
#include "../../NetClientManager/NetClientManager/NetClientGuardCommand.cpp"
#undef CSystem

// 该替身仅控制子进程授权检查的计时；其他快照、进程身份及跨进程授权全部真实。
class NetClientAuthorizationTestClock : public CSystem
{
public:
    // 由当前串行用例设置；正值表示首次读时钟返回100，后续返回106。
    static uint32_t m_reads;
    /** 返回授权观察边界的单调毫秒值。 */
    static uint64_t monotonicMilliseconds()
    {
        if (m_reads == 0) { return CSystem::monotonicMilliseconds(); }
        return m_reads++ == 1 ? 100 : 106;
    }
};
uint32_t NetClientAuthorizationTestClock::m_reads = 0;
#include "../../NetClientManager/NetClientManager/NetClientGatewayChild.h"
int32_t NetClientSupervisorTestSystem::m_guardObservation = 1;
uint32_t NetClientSupervisorTestSystem::m_guardReads = 0;
// 授权和停止检查共享实际存储，仅在指定观察时刻替换系统存活查询。
class NetClientGuardObservationTest
{
public:
    /** 收集夹具的第二次查询；其他查询使用完整真实进程身份。 */
    static int32_t alive(uint32_t pid, uint64_t birth)
    {
        if (NetClientSupervisorTestSystem::m_guardObservation != 1 &&
            ++NetClientSupervisorTestSystem::m_guardReads == 2)
        {
            return NetClientSupervisorTestSystem::m_guardObservation;
        }
        return NetSenderGatewaySupervisor::alive(pid, birth);
    }
};
#define NetSenderGatewaySupervisor NetClientGuardObservationTest
#define CSystem NetClientAuthorizationTestClock
#include "../../NetClientManager/NetClientManager/NetClientGatewayChild.cpp"
#undef NetSenderGatewaySupervisor
#undef CSystem
#define CSystem NetClientSupervisorTestSystem
#include "../../NetClientManager/NetClientManager/NetClientGatewaySupervisorProcess.cpp"
#undef CSystem

int NetClientControlAtomicTest::grantArguments()
{
    const std::vector<std::string> valid = {"--guard-pid=42", "--guard-birth=18446744073709551615",
        "--launch=9223372036854775809", "--protocol=3", "--address=127.0.0.1"};
    uint32_t pid = 0;
    uint64_t birth = 0, launch = 0;
    std::vector<std::string> arguments;
    bool ok = NetClientGatewayChild::parse(valid, pid, birth, launch, arguments) &&
        pid == 42 && birth == UINT64_MAX && launch == UINT64_C(0x8000000000000001) &&
        arguments.size() == 2 && arguments[0] == "--protocol=3" && arguments[1] == "--address=127.0.0.1";
    std::vector<std::vector<std::string>> rejected;
    rejected.push_back({});
    rejected.push_back({"--guard-pid=42", "--guard-birth=1"});
    rejected.push_back({"--guard-pid=0", "--guard-birth=1", "--launch=1"});
    rejected.push_back({"--guard-pid=4294967296", "--guard-birth=1", "--launch=1"});
    rejected.push_back({"--guard-pid=42", "--guard-birth=0", "--launch=1"});
    rejected.push_back({"--guard-pid=42", "--guard-birth=1", "--launch=0"});
    for (const std::string& bad : {"", "-1", "+1", " 1", "1 ", "1x", "18446744073709551616"})
    {
        rejected.push_back({"--guard-pid=42", "--guard-birth=" + bad, "--launch=1"});
        rejected.push_back({"--guard-pid=42", "--guard-birth=1", "--launch=" + bad});
    }
    for (size_t index = 0; index < 3; ++index)
    {
        std::vector<std::string> duplicate(valid);
        duplicate.push_back(valid[index]);
        rejected.push_back(duplicate);
    }
    for (const auto& input : rejected)
    {
        pid = 99; birth = 88; launch = 77;
        arguments.assign(1, "preserved");
        ok = !NetClientGatewayChild::parse(input, pid, birth, launch, arguments) &&
            pid == 99 && birth == 88 && launch == 77 && arguments.size() == 1 && arguments[0] == "preserved" && ok;
    }
    return ok ? 0 : 1;
}

int NetClientControlAtomicTest::supervisor()
{
    NetClientControlAtomicTest test;
    if (!test.prepare() || !CSystem::openSharedAtomicFile(test.m_path, 8, test.m_state))
    {
        return 1;
    }
    NetClientSupervisorTestSystem::m_root = test.m_directory;
    bool ok = true;
    {
        NetSenderGatewaySupervisor guard;
        NetSenderGatewaySupervisor business;
        NetSenderGatewayRuntime runtime = {};
        std::string bootIdentity;
        ok = guard.open(false) == NI_NOT_FOUND && CSystem::systemBootIdentity(bootIdentity);
        const std::string emptyDirectory = CSystem::joinPath(
            CSystem::joinPath(test.m_directory, "xueyelingshuang/NetClientManager"), bootIdentity);
        const std::string absentControl = CSystem::joinPath(emptyDirectory, "coordinator.bin");
        ok = ok && CSystem::createDirectoriesUtf8(emptyDirectory) &&
            guard.open(false) == NI_NOT_FOUND && !CSystem::DirOrFileExist(absentControl) &&
            guard.open() == NI_OK && business.open(false) == NI_OK && guard.query(runtime) == NI_OK && runtime.m_phase == 0 &&
            runtime.m_guardPid == 0 && runtime.m_managerPid == 0;
        // 命令在确认前实际退出：已取得的Guard资格保留，但不能永远阻止下一次覆盖。
        const std::string abandonedLog = CSystem::joinPath(test.m_directory, "abandoned-start-command.log");
        test.m_logs.push_back(abandonedLog);
        NetTestProcess abandoned;
        ok = ok && abandoned.start(CSystem::currentExecutablePathUtf8(),
            {"--guard-use-business", std::to_string(CSystem::currentProcessPid())}, abandonedLog);
        uint64_t commandBirth = 0;
        int32_t abandonedCode = -1;
        uint64_t abandonedTicket = 0;
        uint64_t lookupTicket = UINT64_MAX;
        const uint32_t commandPid = abandoned.pid();
        ok = ok && abandoned.poll(abandonedCode) == 0 && CSystem::processIdentity(abandoned.pid(), commandBirth) &&
            business.bind(commandPid, commandBirth, "exit-before-lookup", false,
                runtime.m_epoch, runtime.m_revision, abandonedTicket) == NI_OK &&
            business.ticket(commandPid, commandBirth, lookupTicket) == NI_OK && lookupTicket == abandonedTicket &&
            guard.claim(false, runtime.m_epoch, abandoned.pid(), commandBirth ^ UINT64_C(0x100000000)) == NI_CANCELLED &&
            guard.claim(false, runtime.m_epoch, abandoned.pid(), commandBirth) == NI_OK &&
            guard.query(runtime) == NI_OK && runtime.m_commandPid == abandoned.pid() &&
            runtime.m_commandBirth == commandBirth && guard.reconcile() == NI_OK &&
            guard.query(runtime) == NI_OK && runtime.m_commandPid == abandoned.pid() &&
            abandoned.terminate() && abandoned.waitTree(1000) == 1 &&
            business.ticket(commandPid, commandBirth, lookupTicket) == NI_NOT_FOUND && lookupTicket == abandonedTicket &&
            business.queryBound(commandPid, commandBirth, runtime.m_epoch, abandonedTicket, runtime) == NI_CANCELLED &&
            guard.reconcile() == NI_OK && guard.query(runtime) == NI_OK &&
            runtime.m_commandPid == 0 && runtime.m_commandBirth == 0 &&
            runtime.m_guardPid == CSystem::currentProcessPid() && runtime.m_phase == 1 &&
            guard.finished() == NI_OK && guard.query(runtime) == NI_OK && runtime.m_phase == 0;
        const uint32_t self = CSystem::currentProcessPid();
        uint64_t birth = 0;
        ok = ok && CSystem::processIdentity(self, birth);
        const uint64_t initialEpoch = runtime.m_epoch;
        uint64_t earlyTicket = 0;
        // 还没有任何Guard时，关闭必须完成于IDLE；旧代命令失效，新显式请求仍能进入。
        ok = ok && business.destroy() == NI_OK && guard.query(runtime) == NI_OK &&
            runtime.m_phase == 0 && runtime.m_epoch == initialEpoch + 1 &&
            runtime.m_guardPid == 0 && runtime.m_managerPid == 0 &&
            guard.claim(false, initialEpoch) == NI_CANCELLED &&
            business.bind(self, birth, "early-start", false, runtime.m_epoch, runtime.m_revision, earlyTicket) == NI_OK &&
            business.release(self, birth, earlyTicket, true) == NI_OK &&
            guard.query(runtime) == NI_OK && runtime.m_phase == 0 &&
            runtime.m_epoch == initialEpoch + 2 && (runtime.m_flags & 16) != 0;
        const std::string log = CSystem::joinPath(test.m_directory, "supervisor-child.log");
        test.m_logs.push_back(log);
        std::unique_ptr<NetTestProcess> child(new NetTestProcess);
        test.m_children.push_back(std::move(child));
        ok = ok && test.m_children.back()->start(CSystem::currentExecutablePathUtf8(),
            {"--supervisor-child", test.m_directory}, log);
        const uint32_t childPid = test.m_children.back()->pid();
        uint64_t childBirth = 0;
        uint64_t ticketA = 0, ticketB = 0, duplicate = 0;
        ok = ok && CSystem::processIdentity(childPid, childBirth) &&
            business.bind(self, birth, "A1", false, runtime.m_epoch, runtime.m_revision, ticketA) == NI_OK &&
            business.bind(self, birth, "A-other-module", false, runtime.m_epoch, runtime.m_revision, duplicate) == NI_OK &&
            ticketA == duplicate && business.bind(childPid, childBirth, "B1", false, runtime.m_epoch, runtime.m_revision, ticketB) == NI_OK &&
            ticketA != ticketB && guard.claim(false, runtime.m_epoch) == NI_OK &&
            guard.query(runtime) == NI_OK && runtime.m_guardPid == self && runtime.m_managerPid == 0 &&
            (runtime.m_flags & 1) != 0 && (runtime.m_flags & 14) == 0;
        const char* args[] = {"--protocol=3", "--address=127.0.0.1", "--port=1"};
        ok = ok && guard.configure(args, 3) == NI_OK;
        std::vector<std::string> copied;
        /** 同步复制提供方借用的配置到本模块容器
        @param [in,out] context 本模块vector
        @param [in] argument 仅在本次回调有效
        @return 复制完成true
        */
        const auto receive = [](void* context, const char* argument) -> bool {
            static_cast<std::vector<std::string>*>(context)->push_back(argument);
            return true;
        };
        ok = ok && guard.arguments(receive, &copied) == NI_OK && copied.size() == 3 &&
            copied[0] == args[0] && copied[1] == args[1] && copied[2] == args[2] &&
            waitValue(test.m_state, 1, 1) && guard.grant(childPid, childBirth, runtime.m_launch) == NI_OK;
        const uint64_t start = CSystem::monotonicMilliseconds();
        while (ok)
        {
            ok = guard.query(runtime) == NI_OK;
            if (!ok || (runtime.m_phase == 2 && (runtime.m_flags & 15) == 14))
            {
                break;
            }
            if (CSystem::monotonicMilliseconds() - start >= 5000)
            {
                ok = false;
                break;
            }
            CSystem::Sleep(1);
        }
        const uint64_t launch = runtime.m_launch;
        ok = ok && guard.configure(args, 3) == NI_INVALID_STATE &&
            business.release(self, birth, ticketA, true) == NI_OK &&
            business.release(childPid, childBirth, ticketB, false) == NI_OK &&
            guard.query(runtime) == NI_OK && runtime.m_phase == 2 &&
            business.release(self, birth, ticketA, true) == NI_OK &&
            guard.query(runtime) == NI_OK && runtime.m_phase == 2 &&
            business.bind(self, birth, "automatic", true, runtime.m_epoch, runtime.m_revision, duplicate) == NI_INVALID_STATE &&
            business.bind(self, birth, "A2", false, runtime.m_epoch, runtime.m_revision, duplicate) == NI_OK && duplicate != ticketA &&
            business.release(self, birth, ticketA, true) == NI_OK &&
            guard.query(runtime) == NI_OK && runtime.m_phase == 2 &&
            business.destroy() == NI_OK && guard.query(runtime) == NI_OK &&
            runtime.m_phase == 3 && (runtime.m_flags & 16) != 0 &&
            guard.restart(launch) == NI_CANCELLED;
        int32_t code = -1;
        ok = test.m_children.back()->wait(10000, code) == 1 && code == 0 &&
            test.m_children.back()->waitTree(1000) == 1 && ok;
        ok = ok && guard.finished() == NI_OK && guard.query(runtime) == NI_OK &&
            runtime.m_phase == 0 && runtime.m_guardPid == 0 && runtime.m_managerPid == 0 &&
            business.destroy() == NI_OK;
    }
    // 所有本轮进程已实际结束或测试失败后被自有句柄回收，才清理独占目录。
    for (const auto& child : test.m_children)
    {
        ok = child->terminateTree() && ok;
    }
    ok = CSystem::closeSharedAtomicFile(test.m_state) && ok;
    const std::vector<std::string> files = CSystem::findFilePath(test.m_directory, 3);
    for (const std::string& file : files)
    {
        ok = CSystem::deleteFile(CStringManager::Utf8ToUnicode(file)) && ok;
    }
    std::string boot;
    ok = CSystem::systemBootIdentity(boot) && ok;
    const std::string vendor = CSystem::joinPath(test.m_directory, "xueyelingshuang");
    const std::string role = CSystem::joinPath(vendor, "NetClientManager");
    const std::string bootDirectory = CSystem::joinPath(role, boot);
    for (const std::string& directory : {bootDirectory, role, vendor})
    {
#ifdef _WIN32
        const bool removed = RemoveDirectoryW(CStringManager::Utf8ToUnicode(directory).c_str()) != FALSE;
#else
        const bool removed = rmdir(directory.c_str()) == 0;
#endif
        ok = removed && ok;
    }
    NetClientSupervisorTestSystem::m_root.clear();
    const bool cleaned = test.cleanup();
    return ok && cleaned ? 0 : 1;
}

int NetClientControlAtomicTest::supervisorChild(const std::string& directory)
{
    NetClientSupervisorTestSystem::m_root = CSystem::canonicalPathUtf8(directory, false, true);
    if (NetClientSupervisorTestSystem::m_root.empty())
    {
        return 2;
    }
    NetSenderGatewaySupervisor observer;
    if (observer.open(false) != NI_OK)
    {
        return 1;
    }
    const uint64_t begin = CSystem::monotonicMilliseconds();
    NetSenderGatewayRuntime runtime = {};
    while (observer.query(runtime) == NI_OK && runtime.m_phase != 1 &&
        CSystem::monotonicMilliseconds() - begin < 5000)
    {
        CSystem::Sleep(1);
    }
    if (runtime.m_phase != 1 || runtime.m_guardPid == 0 || runtime.m_guardBirth == 0 || runtime.m_launch == 0)
    {
        return 1;
    }
    std::atomic<bool> stop(false);
    NetClientGatewayChild wrongBirth, wrongLaunch, notGranted, manager;
    if (wrongBirth.authorize(runtime.m_guardPid, runtime.m_guardBirth + 1, runtime.m_launch, 0, stop) != NI_CANCELLED ||
        wrongLaunch.authorize(runtime.m_guardPid, runtime.m_guardBirth, runtime.m_launch + 1, 0, stop) != NI_CANCELLED ||
        notGranted.authorize(runtime.m_guardPid, runtime.m_guardBirth, runtime.m_launch, 0, stop) != NI_INVALID_STATE)
    {
        return 1;
    }
    std::vector<uint64_t> gate;
    uint64_t expected = 0;
    if (!CSystem::openSharedAtomicFile(CSystem::joinPath(directory, "control.bin"), 8, gate, false))
    {
        return 1;
    }
    const bool released = CSystem::compareExchangeSharedAtomicFile(gate, 1, expected, 1) == 1;
    const bool closed = CSystem::closeSharedAtomicFile(gate);
    while (observer.query(runtime) == NI_OK && (runtime.m_flags & 2) == 0 &&
        CSystem::monotonicMilliseconds() - begin < 5000) { CSystem::Sleep(1); }
    if (!released || !closed || (runtime.m_flags & 2) == 0) { return 1; }
    NetClientGatewayChild late;
    NetClientAuthorizationTestClock::m_reads = 1;
    const int32_t lateGrant = late.authorize(runtime.m_guardPid, runtime.m_guardBirth, runtime.m_launch, 5, stop);
    NetClientAuthorizationTestClock::m_reads = 0;
    if (lateGrant != NI_INVALID_STATE || late.publish(true, false) != NI_INVALID_STATE ||
        manager.authorize(runtime.m_guardPid, runtime.m_guardBirth, runtime.m_launch, 0, stop) != NI_OK ||
        manager.stopping() != 0 || manager.publish(false, true) != NI_OK ||
        observer.query(runtime) != NI_OK || runtime.m_phase != 1 || (runtime.m_flags & 12) != 0 ||
        manager.publish(true, false) != NI_OK || observer.query(runtime) != NI_OK ||
        runtime.m_phase != 2 || (runtime.m_flags & 12) != 4 || manager.publish(true, true) != NI_OK)
    {
        return 1;
    }
    while (CSystem::monotonicMilliseconds() - begin < 15000)
    {
        const int32_t stopping = manager.stopping();
        if (stopping != 0)
        {
            return stopping == 1 && manager.publish(true, true) == NI_OK &&
                manager.revoke() == NI_OK && observer.ready(runtime.m_launch, true) == NI_CANCELLED ? 0 : 1;
        }
        CSystem::Sleep(1);
    }
    return 1;
}

int NetClientControlAtomicTest::managerAuthorizationChild(const std::string& directory,
    const std::string& guardPid, const std::string& guardBirth, const std::string& launch)
{
    NetClientSupervisorTestSystem::m_root = CSystem::canonicalPathUtf8(directory, false, true);
    if (NetClientSupervisorTestSystem::m_root.empty())
    {
        return 2;
    }
    std::vector<uint64_t> gate;
    uint64_t expected = 0;
    if (!CSystem::openSharedAtomicFile(CSystem::joinPath(directory, "control.bin"), 8, gate, false))
    {
        return 2;
    }
    const bool announced = CSystem::compareExchangeSharedAtomicFile(gate, 1, expected, 1) == 1;
    const bool closed = CSystem::closeSharedAtomicFile(gate);
    if (!announced || !closed)
    {
        return 1;
    }
    NetClientManager& manager = NetClientManager::instance();
    const std::vector<std::string> args = {"--guard-pid=" + guardPid, "--guard-birth=" + guardBirth,
        "--launch=" + launch, "--protocol=3", "--address=127.0.0.1", "--port=1", "--seeds=127.0.0.1:1",
        "--cache-file=" + CSystem::joinPath(directory, "manager.cache")};
    int result = manager.init(args);
    if (result == 0)
    {
        result = manager.run();
    }
    return manager.uninit() ? result : 1;
}

int NetClientControlAtomicTest::managerAuthorization()
{
    NetClientControlAtomicTest test;
    if (!test.prepare() || !CSystem::openSharedAtomicFile(test.m_path, 8, test.m_state))
    {
        return 1;
    }
    NetClientSupervisorTestSystem::m_root = test.m_directory;
    bool ok = true;
    {
        NetSenderGatewaySupervisor guard;
        NetSenderGatewayRuntime runtime = {};
        uint64_t birth = 0, ticket = 0;
        const uint32_t self = CSystem::currentProcessPid();
        ok = CSystem::processIdentity(self, birth) && guard.open() == NI_OK &&
            guard.query(runtime) == NI_OK &&
            guard.bind(self, birth, "manager-integration", false, runtime.m_epoch, runtime.m_revision, ticket) == NI_OK &&
            guard.claim(false, runtime.m_epoch) == NI_OK && guard.query(runtime) == NI_OK;
        const std::string log = CSystem::joinPath(test.m_directory, "actual-manager.log");
        test.m_logs.push_back(log);
        test.m_children.push_back(std::unique_ptr<NetTestProcess>(new NetTestProcess));
        NetTestProcess& child = *test.m_children.back();
        ok = ok && child.start(CSystem::currentExecutablePathUtf8(),
            {"--actual-manager-child", test.m_directory, std::to_string(self), std::to_string(birth),
                std::to_string(runtime.m_launch)}, log) && waitValue(test.m_state, 1, 1);
        uint64_t managerBirth = 0;
        ok = ok && CSystem::processIdentity(child.pid(), managerBirth);
        const uint64_t waiting = CSystem::monotonicMilliseconds();
        while (ok && CSystem::monotonicMilliseconds() - waiting < 100)
        {
            int32_t code = 0;
            ProcessWorkChannel channel;
            ok = child.poll(code) == 0 && guard.query(runtime) == NI_OK &&
                runtime.m_phase == 1 && runtime.m_managerPid == 0 && (runtime.m_flags & 12) == 0 &&
                !channel.openSender(static_cast<int32_t>(child.pid()));
            CSystem::Sleep(1);
        }
        ok = ok && guard.grant(child.pid(), managerBirth, runtime.m_launch) == NI_OK;
        const uint64_t begin = CSystem::monotonicMilliseconds();
        while (ok)
        {
            int32_t code = 0;
            ok = child.poll(code) == 0 && guard.query(runtime) == NI_OK;
            if (!ok || (runtime.m_phase == 2 && (runtime.m_flags & 4) != 0))
            {
                break;
            }
            if (CSystem::monotonicMilliseconds() - begin >= 10000)
            {
                ok = false;
                break;
            }
            CSystem::Sleep(1);
        }
        ok = ok && runtime.m_managerPid == child.pid() && runtime.m_managerBirth == managerBirth &&
            guard.destroy() == NI_OK;
        int32_t code = -1;
        ok = child.wait(10000, code) == 1 && code == 0 && child.waitTree(1000) == 1 && ok;
        std::string output;
        const bool read = child.output(output);
        if (!ok || !read)
        {
            std::fprintf(stderr, "actual Manager authorization failed exit=%d\n%s", code, output.c_str());
        }
        ok = read && output.find("CLIENT_GATEWAY_STARTED") != std::string::npos &&
            output.find("CLIENT_GATEWAY_STOPPED") != std::string::npos && ok;
        ok = ok && guard.finished() == NI_OK && guard.query(runtime) == NI_OK &&
            runtime.m_phase == 0 && runtime.m_guardPid == 0 && runtime.m_managerPid == 0;
    }
    bool ownedExited = true;
    for (const auto& child : test.m_children)
    {
        ownedExited = child->terminateTree() && ownedExited;
    }
    ok = ownedExited && ok;
    if (!ownedExited || !CSystem::closeSharedAtomicFile(test.m_state))
    {
        return 1;
    }
    const std::vector<std::string> files = CSystem::findFilePath(test.m_directory, 3);
    for (const std::string& file : files)
    {
        ok = CSystem::deleteFile(CStringManager::Utf8ToUnicode(file)) && ok;
    }
    std::string boot;
    ok = CSystem::systemBootIdentity(boot) && ok;
    const std::string vendor = CSystem::joinPath(test.m_directory, "xueyelingshuang");
    const std::string role = CSystem::joinPath(vendor, "NetClientManager");
    for (const std::string& directory : {CSystem::joinPath(role, boot), role, vendor})
    {
#ifdef _WIN32
        ok = (RemoveDirectoryW(CStringManager::Utf8ToUnicode(directory).c_str()) != FALSE) && ok;
#else
        ok = (rmdir(directory.c_str()) == 0) && ok;
#endif
    }
    NetClientSupervisorTestSystem::m_root.clear();
    const bool cleaned = test.cleanup();
    return ok && cleaned ? 0 : 1;
}

/** 仅串行测试主线程设置继承的独占控制目录，空串恢复为未设置
@param [in] value 父测试实际创建的绝对目录
@return 环境更新完成时true
*/
static bool ClientSupervisorRoot(const std::string& value)
{
#ifdef _WIN32
    return _putenv_s("NET_GATEWAY_TEST_CONTROL_ROOT", value.c_str()) == 0;
#else
    return (value.empty() ? unsetenv("NET_GATEWAY_TEST_CONTROL_ROOT") :
        setenv("NET_GATEWAY_TEST_CONTROL_ROOT", value.c_str(), 1)) == 0;
#endif
}

int NetClientControlAtomicTest::supervisorProcessEntry(bool guard, const std::vector<std::string>& arguments)
{
    const std::string root = CSystem::GetEnvironment("NET_GATEWAY_TEST_CONTROL_ROOT");
    NetClientSupervisorTestSystem::m_root = CSystem::canonicalPathUtf8(root, false, true);
    if (root.empty() || NetClientSupervisorTestSystem::m_root.empty())
    {
        return 2;
    }
    if (guard)
    {
        uint64_t epoch = 0;
        if ((arguments.size() != 2 && arguments.size() != 3) ||
            (arguments.size() == 3 && arguments[2] != "--replace") || arguments[0] != root ||
            !CStringManager::parseUnsigned64(arguments[1], epoch) || epoch == 0)
        {
            return 2;
        }
        NetClientGuardCommand command;
        std::atomic<bool> signal(false);
        std::vector<std::string> options = {
#ifdef _WIN32
            "--daemon",
#else
            "--bootstrap",
#endif
            "--epoch=" + std::to_string(epoch),
            "--protocol=3", "--address=127.0.0.1", "--port=1", "--seeds=127.0.0.1:1",
            "--cache-file=" + CSystem::joinPath(root, "guard-manager.cache"),
            "--stop-file=" + CSystem::joinPath(root, "manager.stop")};
        const std::string bridgePort = CSystem::GetEnvironment("NET_CLIENT_BRIDGE_PORT");
        if (!bridgePort.empty())
        {
            uint64_t port = 0;
            if (!CStringManager::parseUnsigned64(bridgePort, port) || port == 0 || port > 65535)
            {
                return 2;
            }
            for (std::string& option : options)
            {
                if (option.compare(0, 7, "--port=") == 0) { option = "--port=" + bridgePort; }
                if (option.compare(0, 8, "--seeds=") == 0) { option = "--seeds=127.0.0.1:" + bridgePort; }
                if (option.compare(0, 13, "--cache-file=") == 0) { option = "--cache-file=" + CSystem::joinPath(root, "cache"); }
                if (option.compare(0, 12, "--stop-file=") == 0) { option = "--stop-file=" + CSystem::joinPath(root, "stop"); }
            }
            options.push_back("--run-for-ms=30000");
        }
        if (arguments.size() == 3) { options.push_back("--replace"); }
        const int result = command.run(options, signal);
        // POSIX的这一后续代码在bootstrap与fork后的Guard各执行一次；按完整身份区分回执。
        const uint32_t exitedPid = CSystem::currentProcessPid();
        uint64_t exitedBirth = 0;
        if (!CSystem::processIdentity(exitedPid, exitedBirth)) { return 1; }
        const std::string receipt = "GUARD_FIXTURE_EXIT pid=" + std::to_string(exitedPid) +
            " birth=" + std::to_string(exitedBirth) + " code=" + std::to_string(result) + "\n";
        return CSystem::writeTextOutput(receipt.c_str(), stdout) ? result : 1;
    }
    if (!CSystem::GetEnvironment("NET_CLIENT_BRIDGE_PORT").empty())
    {
        return RunNetClientBridgeHost(arguments);
    }
    NetClientManager& manager = NetClientManager::instance();
    int result = manager.init(arguments);
    if (result == 0)
    {
        result = manager.run();
    }
    return manager.uninit() ? result : 1;
}

int NetClientControlAtomicTest::guardAuthorization()
{
    return supervisorScenario(0);
}

int NetClientControlAtomicTest::guardRecovery()
{
    return supervisorScenario(1);
}

int NetClientControlAtomicTest::guardReplacement()
{
    return supervisorScenario(2);
}

int NetClientControlAtomicTest::guardNormalExit()
{
    return supervisorScenario(3);
}

int NetClientControlAtomicTest::guardDeathChild(const std::string& root, const std::string& role,
    const std::string& business, const std::string& birth)
{
    NetClientSupervisorTestSystem::m_root = CSystem::canonicalPathUtf8(root, false, true);
    if (NetClientSupervisorTestSystem::m_root.empty() || (role != "owner" && role != "waiter" && role != "owner-replacement" && role != "manager") ||
        !CSystem::openSharedAtomicFile(CSystem::joinPath(root, "control.bin"), 8,
            NetClientSupervisorTestSystem::m_manualOutputState, false))
    {
        return 2;
    }
    int result = 1;
    {
        uint64_t expected = 0;
        if (role == "owner" || role == "owner-replacement")
        {
            NetSenderGatewaySupervisor owner;
            NetSenderGatewayRuntime runtime = {};
            const bool claimed = owner.open() == NI_OK && owner.query(runtime) == NI_OK &&
                owner.claim(false, runtime.m_epoch) == NI_OK;
            const bool announced = claimed && CSystem::compareExchangeSharedAtomicFile(
                NetClientSupervisorTestSystem::m_manualOutputState, 1, expected, 1) == 1;
            bool granted = role == "owner";
            if (role == "owner-replacement")
            {
                uint64_t manager = 0, identity = 0;
                const uint64_t begin = CSystem::monotonicMilliseconds();
                while (announced && CSystem::readSharedAtomicFile(NetClientSupervisorTestSystem::m_manualOutputState, 6, manager) &&
                    manager == 0 && CSystem::monotonicMilliseconds() - begin < 5000) { CSystem::Sleep(1); }
                granted = manager > 0 && manager <= UINT32_MAX &&
                    CSystem::processIdentity(static_cast<uint32_t>(manager), identity) &&
                    owner.query(runtime) == NI_OK && owner.grant(static_cast<uint32_t>(manager), identity, runtime.m_launch) == NI_OK;
            }
            // 正常结束测试宿主但故意不finished，留下真实死亡身份供另一进程观察。
            result = announced && granted && waitValue(NetClientSupervisorTestSystem::m_manualOutputState, 3, 1) ? 0 : 1;
        }
        else if (role == "manager")
        {
            // 仅推进公开许可/STARTED状态，不模拟业务运输；实际Manager生命周期另由82至86覆盖。
            NetSenderGatewaySupervisor manager;
            NetSenderGatewayRuntime runtime = {};
            bool ready = manager.open(false) == NI_OK;
            const uint64_t begin = CSystem::monotonicMilliseconds();
            while (ready && manager.query(runtime) == NI_OK &&
                (runtime.m_managerPid != CSystem::currentProcessPid() || (runtime.m_flags & 2) == 0) &&
                CSystem::monotonicMilliseconds() - begin < 5000) { CSystem::Sleep(1); }
            ready = ready && manager.started(runtime.m_launch) == NI_OK &&
                CSystem::compareExchangeSharedAtomicFile(NetClientSupervisorTestSystem::m_manualOutputState, 7, expected, 1) == 1;
            result = ready && waitValue(NetClientSupervisorTestSystem::m_manualOutputState, 3, 1) ? 0 : 1;
        }
        else if (CSystem::compareExchangeSharedAtomicFile(NetClientSupervisorTestSystem::m_manualOutputState,
            4, expected, 1) == 1)
        {
            NetClientGuardCommand command;
            std::atomic<bool> signal(false);
            result = command.run({"--business-pid=" + business, "--business-identity=" + birth,
                "--request-id=guard-death-waiter"}, signal);
        }
    }
    return CSystem::closeSharedAtomicFile(NetClientSupervisorTestSystem::m_manualOutputState) ? result : 1;
}

int NetClientControlAtomicTest::guardDeathDuringCommand()
{
    return guardDeathScenario(false);
}

int NetClientControlAtomicTest::guardReplacementDuringCommand()
{
    return guardDeathScenario(true);
}

int NetClientControlAtomicTest::guardDeathScenario(bool replacement)
{
    NetClientControlAtomicTest test;
    if (!test.prepare() || !CSystem::openSharedAtomicFile(test.m_path, 8, test.m_state)) { return 1; }
    const std::string previous = NetClientSupervisorTestSystem::m_root;
    NetClientSupervisorTestSystem::m_root = test.m_directory;
    bool ok = true;
    {
        const uint32_t self = CSystem::currentProcessPid();
        uint64_t birth = 0;
        ok = CSystem::processIdentity(self, birth);
        if (replacement)
        {
            uint64_t expected = 0;
            ok = CSystem::compareExchangeSharedAtomicFile(test.m_state, 0, expected, 1) == 1 && ok;
        }
        for (const std::string& role : {"owner", "waiter"})
        {
            const std::string log = CSystem::joinPath(test.m_directory, role + ".log");
            test.m_logs.push_back(log);
            test.m_children.push_back(std::unique_ptr<NetTestProcess>(new NetTestProcess));
            const bool started = ok && test.m_children.back()->start(CSystem::currentExecutablePathUtf8(),
                {"--guard-death-child", test.m_directory, replacement && role == "owner" ? "owner-replacement" : role,
                    std::to_string(self), std::to_string(birth)}, log);
            ok = started && waitValue(test.m_state, role == "owner" ? 1 : 5, 1) && ok;
        }
        NetSenderGatewaySupervisor transition;
        NetSenderGatewayRuntime runtime = {};
        if (replacement)
        {
            const std::string log = CSystem::joinPath(test.m_directory, "manager.log");
            test.m_logs.push_back(log);
            test.m_children.push_back(std::unique_ptr<NetTestProcess>(new NetTestProcess));
            bool manager = test.m_children.back()->start(CSystem::currentExecutablePathUtf8(),
                {"--guard-death-child", test.m_directory, "manager", std::to_string(self), std::to_string(birth)}, log);
            uint64_t expected = 0;
            manager = manager && CSystem::compareExchangeSharedAtomicFile(test.m_state, 6, expected,
                test.m_children.back()->pid()) == 1 && waitValue(test.m_state, 7, 1);
            ok = manager && transition.open(false) == NI_OK && transition.query(runtime) == NI_OK &&
                transition.claim(true, runtime.m_epoch) == NI_OK && transition.query(runtime) == NI_OK &&
                runtime.m_replacerPid == self && runtime.m_phase == 3 && ok;
        }
        uint64_t expected = 0;
#ifdef _WIN32
        // 仅改变本用例自建 owner 子进程的 DACL；保留父进程已有句柄直至退出后完成查询。
        HANDLE held = nullptr;
        uint64_t heldBirth = 0;
        if (!replacement && ok)
        {
            const uint32_t pid = test.m_children[0]->pid();
            held = OpenProcess(WRITE_DAC | SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            PSECURITY_DESCRIPTOR descriptor = nullptr;
            ok = held != nullptr && CSystem::processIdentity(pid, heldBirth) &&
                ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;0x1400;;;WD)", SDDL_REVISION_1,
                    &descriptor, nullptr) && SetKernelObjectSecurity(held, DACL_SECURITY_INFORMATION, descriptor);
            if (descriptor) { LocalFree(descriptor); }
        }
#endif
        const bool released = CSystem::compareExchangeSharedAtomicFile(test.m_state, 3, expected, 1) == 1;
        int32_t ownerCode = -1, waiterCode = -1;
        const bool ownerExited = test.m_children[0]->wait(5000, ownerCode) == 1 && ownerCode == 0;
#ifdef _WIN32
        if (held != nullptr)
        {
            const uint32_t pid = GetProcessId(held);
            const int32_t alive = NetSenderGatewaySupervisor::alive(pid, heldBirth);
            ok = ownerExited && WaitForSingleObject(held, 0) == WAIT_OBJECT_0 && pid != 0 && alive != 1 && ok;
            std::printf("GUARD_EXITED_QUERY_ONLY result=%d\n", alive);
            CloseHandle(held);
        }
#endif
        if (replacement)
        {
            int32_t managerCode = -1;
            const bool managerExited = test.m_children[2]->wait(5000, managerCode) == 1 && managerCode == 0;
            uint64_t paused = 1;
            ok = managerExited && CSystem::compareExchangeSharedAtomicFile(test.m_state, 0, paused, 0) == 1 && ok;
        }
        const int32_t waiterState = test.m_children[1]->wait(replacement ? 300 : 1000, waiterCode);
        const bool observedFailure = replacement ? waiterState == 0 : waiterState == 1 && waiterCode == 1;
        std::printf("GUARD_COMMAND_DEATH replacement=%u owner_exit=%u expected_command_state=%u\n",
            replacement ? 1 : 0, ownerExited ? 1 : 0, observedFailure ? 1 : 0);
        ok = released && ownerExited && observedFailure && ok;
        if (replacement && ok)
        {
            const std::string log = CSystem::joinPath(test.m_directory, "manual-loser.log");
            test.m_logs.push_back(log);
            test.m_children.push_back(std::unique_ptr<NetTestProcess>(new NetTestProcess));
            NetTestProcess& manual = *test.m_children.back();
            int32_t code = -1;
            std::string output;
            const bool idle = transition.reconcile() == NI_OK && transition.query(runtime) == NI_OK &&
                runtime.m_guardPid == 0 && runtime.m_replacerPid == self && runtime.m_replacerBirth == birth;
            const bool rejected = idle && manual.start(CSystem::currentExecutablePathUtf8(),
                {"--manual-guard-command", test.m_directory, test.m_path}, log) &&
                manual.wait(2500, code) == 1 && code == 1 && manual.output(output) &&
                output.find("CLIENT_GATEWAY_") == std::string::npos;
            ok = rejected && transition.query(runtime) == NI_OK && runtime.m_guardPid == 0 &&
                runtime.m_replacerPid == self && test.m_children[1]->wait(0, waiterCode) == 0;
            std::printf("GUARD_HANDOFF reserved=%u manual_exit=%d business_waiting=%u\n",
                idle ? 1 : 0, code, ok ? 1 : 0);
        }
        uint64_t paused = 1;
        CSystem::compareExchangeSharedAtomicFile(test.m_state, 0, paused, 0);
        NetSenderGatewaySupervisor cleanup;
        const bool cancelled = cleanup.open(false) == NI_OK && cleanup.destroy() == NI_OK;
        const bool waiterExited = test.m_children[1]->wait(5000, waiterCode) == 1 && waiterCode == 1;
        ok = cancelled && waiterExited && cleanup.reconcile() == NI_OK && ok;
    }
    bool exited = true;
    for (const auto& child : test.m_children) { exited = child->terminateTree() && exited; }
    NetClientSupervisorTestSystem::m_root = previous;
    if (!exited || !CSystem::closeSharedAtomicFile(test.m_state)) { return 1; }
    for (const std::string& file : CSystem::findFilePath(test.m_directory, 3))
    {
        ok = CSystem::deleteFile(CStringManager::Utf8ToUnicode(file)) && ok;
    }
    std::string boot;
    ok = CSystem::systemBootIdentity(boot) && ok;
    const std::string vendor = CSystem::joinPath(test.m_directory, "xueyelingshuang");
    const std::string role = CSystem::joinPath(vendor, "NetClientManager");
    for (const std::string& directory : {CSystem::joinPath(role, boot), role, vendor})
    {
#ifdef _WIN32
        ok = RemoveDirectoryW(CStringManager::Utf8ToUnicode(directory).c_str()) != FALSE && ok;
#else
        ok = rmdir(directory.c_str()) == 0 && ok;
#endif
    }
    const bool cleaned = test.cleanup();
    return ok && cleaned ? 0 : 1;
}

int NetClientControlAtomicTest::manualGuardRegistration()
{
    return supervisorScenario(4);
}

int NetClientControlAtomicTest::manualGuardCommandChild(const std::string& root, const std::string& path)
{
    NetClientSupervisorTestSystem::m_root = CSystem::canonicalPathUtf8(root, false, true);
    if (NetClientSupervisorTestSystem::m_root.empty() ||
        path != CSystem::joinPath(NetClientSupervisorTestSystem::m_root, "control.bin") ||
        !CSystem::openSharedAtomicFile(path, 8, NetClientSupervisorTestSystem::m_manualOutputState, false))
    {
        return 2;
    }
    NetClientGuardCommand command;
    std::atomic<bool> signal(false);
    bool spawned = false;
    NetClientSupervisorTestSystem::m_competingStart = [&spawned]() { spawned = true; return true; };
    const int result = command.run({}, signal);
    NetClientSupervisorTestSystem::m_competingStart = std::function<bool()>();
    const bool closed = CSystem::closeSharedAtomicFile(NetClientSupervisorTestSystem::m_manualOutputState);
    return closed && !spawned ? result : 2;
}

int NetClientControlAtomicTest::stopCommitThenDetach()
{
    return supervisorScenario(5);
}

int NetClientControlAtomicTest::stopCommitChild(const std::string& root, const std::string& role,
    const std::string& business, const std::string& birth, const std::string& ticket)
{
    NetClientSupervisorTestSystem::m_root = CSystem::canonicalPathUtf8(root, false, true);
    if (NetClientSupervisorTestSystem::m_root.empty() || (role != "business" && role != "stop") ||
        !CSystem::openSharedAtomicFile(CSystem::joinPath(NetClientSupervisorTestSystem::m_root, "control.bin"),
            8, NetClientSupervisorTestSystem::m_stopCommitState, false))
    {
        return 2;
    }
    int result = 1;
    uint64_t expected = 0;
    if (role == "business")
    {
        result = CSystem::compareExchangeSharedAtomicFile(NetClientSupervisorTestSystem::m_stopCommitState,
            5, expected, 1) == 1 && waitValue(NetClientSupervisorTestSystem::m_stopCommitState, 4, 1) ? 0 : 1;
    }
    else if (CSystem::compareExchangeSharedAtomicFile(NetClientSupervisorTestSystem::m_stopCommitState,
        0, expected, 1) == 1)
    {
        NetClientGuardCommand command;
        std::atomic<bool> signal(false);
        result = command.run({"--stop", "--business-pid=" + business,
            "--business-identity=" + birth, "--registration=" + ticket}, signal);
    }
    uint64_t timedOut = 1;
    const bool observed = CSystem::readSharedAtomicFile(NetClientSupervisorTestSystem::m_stopCommitState, 3, timedOut);
    const bool closed = CSystem::closeSharedAtomicFile(NetClientSupervisorTestSystem::m_stopCommitState);
    return observed && timedOut == 0 && closed ? result : 1;
}

int NetClientControlAtomicTest::supervisorScenario(uint32_t scenario)
{
    NetClientControlAtomicTest test;
    if (!test.prepare())
    {
        return 1;
    }
    NetClientSupervisorTestSystem::m_root = test.m_directory;
    const std::string previous = CSystem::GetEnvironment("NET_GATEWAY_TEST_CONTROL_ROOT");
    bool ok = ClientSupervisorRoot(test.m_directory);
    if (scenario == 4 || scenario == 5)
    {
        ok = CSystem::openSharedAtomicFile(test.m_path, 8, test.m_state) && ok;
    }
    {
        NetSenderGatewaySupervisor business;
        NetSenderGatewayRuntime runtime = {};
        uint64_t birth = 0, ticket = 0;
        const uint32_t self = CSystem::currentProcessPid();
        ok = ok && CSystem::processIdentity(self, birth) && business.open() == NI_OK &&
            business.query(runtime) == NI_OK &&
            business.bind(self, birth, "real-guard", false, runtime.m_epoch, runtime.m_revision, ticket) == NI_OK;
        if (ok && scenario == 0)
        {
            NetSenderGatewaySupervisor winner;
            bool intervened = false;
            ok = winner.open(false) == NI_OK;
            NetClientSupervisorTestSystem::m_beforeCommit = [&]() {
                intervened = winner.claim(false, runtime.m_epoch) == NI_OK && winner.finished() == NI_OK;
            };
            const int32_t result = business.claim(false, runtime.m_epoch);
            NetClientSupervisorTestSystem::m_beforeCommit = std::function<void()>();
            if (result == NI_OK) { business.finished(); }
            ok = ok && intervened && result == NI_READY && business.query(runtime) == NI_OK &&
                runtime.m_guardPid == 0 && runtime.m_phase == 0;
            const uint64_t publicRevision = runtime.m_revision;
            ok = ok && winner.claim(false, runtime.m_epoch) == NI_OK && winner.finished() == NI_OK &&
                business.claim(false, runtime.m_epoch, 0, 0, publicRevision) == NI_READY &&
                business.query(runtime) == NI_OK && runtime.m_guardPid == 0;
            NetClientSupervisorTestSystem::m_beforeCommit = [&]() {
                intervened = winner.release(self, birth, ticket, false) == NI_OK;
            };
            intervened = false;
            const int32_t unrelated = business.claim(false, runtime.m_epoch, 0, 0, runtime.m_revision);
            NetClientSupervisorTestSystem::m_beforeCommit = std::function<void()>();
            ok = ok && intervened && unrelated == NI_OK && business.query(runtime) == NI_OK &&
                runtime.m_guardPid == self && runtime.m_phase == 1;
            if (unrelated == NI_OK) { ok = business.finished() == NI_OK && ok; }
            ok = ok && business.query(runtime) == NI_OK &&
                business.bind(self, birth, "continued-business", false, runtime.m_epoch, runtime.m_revision, ticket) == NI_OK;
            std::printf("GUARD_START_CAS intervened=%u loser_ready=%u\n", intervened ? 1 : 0, ok ? 1 : 0);
        }
        if (ok && scenario == 3)
        {
            const uint64_t epoch = runtime.m_epoch;
            NetClientSupervisorTestSystem::m_childIdentityFailures = 0;
            NetClientSupervisorTestSystem::m_failChildIdentity = true;
            NetClientGatewaySupervisorProcess failed;
            const std::atomic<bool> signal(false);
            const int result = failed.run(CSystem::currentExecutablePathUtf8(), {}, true, epoch, signal);
            NetClientSupervisorTestSystem::m_failChildIdentity = false;
            ok = result == 1 && NetClientSupervisorTestSystem::m_childIdentityFailures == 1 &&
                business.queryBound(self, birth, epoch, ticket, runtime) == NI_OK &&
                runtime.m_phase == 0 && runtime.m_guardPid == 0 && runtime.m_managerPid == 0;
            std::printf("MANAGER_FAILED_GRANT_KEPT_TICKET=%u\n", ok ? 1U : 0U);
        }
        const std::string log = CSystem::joinPath(test.m_directory, "actual-guard.log");
        test.m_logs.push_back(log);
        test.m_children.push_back(std::unique_ptr<NetTestProcess>(new NetTestProcess));
        NetTestProcess& guard = *test.m_children.back();
        std::vector<std::pair<uint32_t, uint64_t>> guardIdentities;
        ok = ok && guard.start(CSystem::currentExecutablePathUtf8(),
            {"--actual-guard-child", test.m_directory, std::to_string(runtime.m_epoch)}, log);
        const uint64_t begin = CSystem::monotonicMilliseconds();
        while (ok)
        {
            ok = NetClientSupervisorTestSystem::guardLauncherValid(guard) && business.query(runtime) == NI_OK;
            if (!ok || (runtime.m_phase == 2 && (runtime.m_flags & 4) != 0))
            {
                break;
            }
            if (CSystem::monotonicMilliseconds() - begin >= 10000)
            {
                ok = false;
                break;
            }
            CSystem::Sleep(1);
        }
        if (ok)
        {
            ok = NetClientSupervisorTestSystem::guardIdentity(guard, runtime);
            guardIdentities.push_back(std::make_pair(runtime.m_guardPid, runtime.m_guardBirth));
        }
        // 异常恢复连续两代，不能只验证第一次恢复后就结束。
        for (uint32_t recovery = 0; ok && recovery < (scenario == 1 ? 2U : 1U); ++recovery)
        {
            const uint32_t previousManager = runtime.m_managerPid;
            const uint64_t previousBirth = runtime.m_managerBirth;
            const uint32_t previousGuard = runtime.m_guardPid;
            const uint64_t previousGuardBirth = runtime.m_guardBirth;
            ok = ok && NetClientSupervisorTestSystem::guardIdentity(guard, runtime) && previousManager != 0 &&
                runtime.m_guardPid != previousManager &&
                NetSenderGatewaySupervisor::alive(previousManager, previousBirth) == 1 &&
                business.shutdown() == NI_CANCELLED && business.query(runtime) == NI_OK && runtime.m_phase == 2;
            if (ok && scenario == 1)
            {
                // 真正的停止文件类型错误让生产Manager以错误退出；在Guard退避期间恢复原环境。
                const std::string fault = CSystem::joinPath(test.m_directory, "manager.stop");
                ok = CSystem::createDirectoriesUtf8(fault);
                const uint64_t deadline = CSystem::monotonicMilliseconds() + 5000;
                while (ok && NetSenderGatewaySupervisor::alive(previousManager, previousBirth) == 1 &&
                    CSystem::monotonicMilliseconds() < deadline)
                {
                    CSystem::Sleep(1);
                }
                ok = NetSenderGatewaySupervisor::alive(previousManager, previousBirth) == 0 && ok;
    #ifdef _WIN32
                ok = (RemoveDirectoryW(CStringManager::Utf8ToUnicode(fault).c_str()) != FALSE) && ok;
    #else
                ok = (rmdir(fault.c_str()) == 0) && ok;
    #endif
            }
            if (ok && scenario == 2)
            {
                const std::string replacementLog = CSystem::joinPath(test.m_directory, "replacement-guard.log");
                test.m_logs.push_back(replacementLog);
                test.m_children.push_back(std::unique_ptr<NetTestProcess>(new NetTestProcess));
                ok = test.m_children.back()->start(CSystem::currentExecutablePathUtf8(),
                    {"--actual-guard-child", test.m_directory, std::to_string(runtime.m_epoch), "--replace"}, replacementLog);
            }
            if (ok && (scenario == 1 || scenario == 2))
            {
                const uint64_t deadline = CSystem::monotonicMilliseconds() + 10000;
                for (;;)
                {
                    ok = business.query(runtime) == NI_OK;
                    if (!ok || (runtime.m_phase == 2 && (runtime.m_flags & 4) != 0 &&
                        (runtime.m_managerPid != previousManager || runtime.m_managerBirth != previousBirth)))
                    {
                        break;
                    }
                    if (CSystem::monotonicMilliseconds() >= deadline)
                    {
                        ok = false;
                        break;
                    }
                    CSystem::Sleep(1);
                }
                uint64_t retained = 0;
                ok = ok && NetSenderGatewaySupervisor::alive(previousManager, previousBirth) == 0 &&
                    NetClientSupervisorTestSystem::guardIdentity(*test.m_children.back(), runtime) &&
                    (scenario == 2 || (runtime.m_guardPid == previousGuard && runtime.m_guardBirth == previousGuardBirth)) &&
                    business.ticket(self, birth, retained) == NI_OK && retained == ticket;
                if (scenario == 2)
                {
                    ok = (runtime.m_guardPid != previousGuard || runtime.m_guardBirth != previousGuardBirth) &&
                        NetClientSupervisorTestSystem::waitGuardExit(guard, previousGuard, previousGuardBirth, 5000) && ok;
                    guardIdentities.push_back(std::make_pair(runtime.m_guardPid, runtime.m_guardBirth));
                }
            }
        }
        if (ok && scenario == 4)
        {
            const std::string manualLog = CSystem::joinPath(test.m_directory, "manual-command.log");
            test.m_logs.push_back(manualLog);
            test.m_children.push_back(std::unique_ptr<NetTestProcess>(new NetTestProcess));
            NetTestProcess& manual = *test.m_children.back();
            const bool started = manual.start(CSystem::currentExecutablePathUtf8(),
                {"--manual-guard-command", test.m_directory, test.m_path}, manualLog);
            uint64_t commandBirth = 0, unexpectedTicket = 0;
            const bool paused = started && CSystem::processIdentity(manual.pid(), commandBirth) &&
                waitValue(test.m_state, 2, 1);
            const bool unbound = paused && business.ticket(manual.pid(), commandBirth, unexpectedTicket) == NI_NOT_FOUND;
            NetSenderGatewayRuntime stoppedState = {};
            const bool stopped = paused && business.release(self, birth, ticket, true) == NI_OK &&
                business.query(stoppedState) == NI_OK && (stoppedState.m_phase == 3 || stoppedState.m_phase == 0);
            uint64_t expected = 0;
            const bool resumed = CSystem::compareExchangeSharedAtomicFile(test.m_state, 3, expected, 1) == 1;
            std::printf("MANUAL_GUARD unbound=%u last_stop=%u paused=%u\n",
                unbound ? 1 : 0, stopped ? 1 : 0, paused ? 1 : 0);
            ok = paused && unbound && stopped && resumed && ok;
        }
        if (ok && scenario == 5)
        {
            const std::string businessLog = CSystem::joinPath(test.m_directory, "overlap-business.log");
            const std::string commandLog = CSystem::joinPath(test.m_directory, "overlap-stop.log");
            test.m_logs.push_back(businessLog);
            test.m_logs.push_back(commandLog);
            test.m_children.push_back(std::unique_ptr<NetTestProcess>(new NetTestProcess));
            NetTestProcess& other = *test.m_children.back();
            bool observed = other.start(CSystem::currentExecutablePathUtf8(),
                {"--stop-commit-child", test.m_directory, "business", "0", "0", "0"}, businessLog) &&
                waitValue(test.m_state, 5, 1);
            uint64_t otherBirth = 0, otherTicket = 0;
            observed = observed && CSystem::processIdentity(other.pid(), otherBirth) &&
                business.query(runtime) == NI_OK &&
                business.bind(other.pid(), otherBirth, "overlap-B", false,
                    runtime.m_epoch, runtime.m_revision, otherTicket) == NI_OK;
            test.m_children.push_back(std::unique_ptr<NetTestProcess>(new NetTestProcess));
            NetTestProcess& stop = *test.m_children.back();
            observed = observed && stop.start(CSystem::currentExecutablePathUtf8(),
                {"--stop-commit-child", test.m_directory, "stop", std::to_string(self),
                    std::to_string(birth), std::to_string(ticket)}, commandLog) &&
                waitValue(test.m_state, 1, 1);
            int32_t code = -1;
            NetSenderGatewayRuntime current = {};
            const bool committed = observed && stop.poll(code) == 0 &&
                business.queryBound(self, birth, runtime.m_epoch, ticket, current) == NI_CANCELLED &&
                business.queryBound(other.pid(), otherBirth, runtime.m_epoch, otherTicket, current) == NI_OK &&
                current.m_phase == 2;
            const bool detached = committed && business.release(other.pid(), otherBirth, otherTicket, false) == NI_OK &&
                business.queryBound(other.pid(), otherBirth, runtime.m_epoch, otherTicket, current) == NI_CANCELLED &&
                business.query(current) == NI_OK && current.m_phase == 2;
            uint64_t expected = 0;
            const bool resumed = CSystem::compareExchangeSharedAtomicFile(test.m_state, 2, expected, 1) == 1;
            const bool returned = observed && stop.wait(5000, code) == 1 && code == 0 && stop.waitTree(1000) == 1;
            const uint64_t until = CSystem::monotonicMilliseconds() + 300;
            bool retained = detached && returned;
            while (retained && CSystem::monotonicMilliseconds() < until)
            {
                retained = business.query(current) == NI_OK && current.m_phase == 2 &&
                    current.m_guardPid == runtime.m_guardPid && current.m_guardBirth == runtime.m_guardBirth &&
                    current.m_managerPid == runtime.m_managerPid && current.m_managerBirth == runtime.m_managerBirth &&
                    NetSenderGatewaySupervisor::alive(current.m_guardPid, current.m_guardBirth) == 1 &&
                    NetSenderGatewaySupervisor::alive(current.m_managerPid, current.m_managerBirth) == 1;
                CSystem::Sleep(1);
            }
            expected = 0;
            const bool released = CSystem::compareExchangeSharedAtomicFile(test.m_state, 4, expected, 1) == 1;
            uint64_t timedOut = 1;
            const bool complete = CSystem::readSharedAtomicFile(test.m_state, 3, timedOut) && timedOut == 0;
            std::printf("STOP_COMMIT_DETACH committed=%u detached=%u retained=%u complete=%u\n",
                committed ? 1 : 0, detached ? 1 : 0, retained ? 1 : 0, complete ? 1 : 0);
            ok = committed && detached && resumed && returned && retained && released && complete && ok;
        }
        if (ok && scenario == 3)
        {
            const std::string normalStop = CSystem::joinPath(test.m_directory, "manager.stop");
            intptr_t file = CSystem::openFileHandle(normalStop.c_str(), 2);
            ok = file != -1 && CSystem::closeFileHandle(&file);
        }
        else
        {
            ok = business.destroy() == NI_OK && ok;
        }
        const uint32_t managerPid = runtime.m_managerPid;
        const uint64_t managerBirth = runtime.m_managerBirth;
        int32_t code = -1;
        for (size_t index = 0; index < test.m_children.size(); ++index)
        {
            NetTestProcess& process = *test.m_children[index];
            if (index < guardIdentities.size())
            {
                ok = NetClientSupervisorTestSystem::waitGuardExit(process,
                    guardIdentities[index].first, guardIdentities[index].second, 10000) && ok;
            }
            else
            {
                ok = process.wait(10000, code) == 1 && code == 0 && process.waitTree(1000) == 1 && ok;
            }
        }
        std::string output;
        const bool read = guard.output(output);
        if (!ok || !read)
        {
            std::fprintf(stderr, "actual Guard supervision failed\n%s", output.c_str());
        }
        ok = read && business.query(runtime) == NI_OK && runtime.m_phase == 0 &&
            runtime.m_guardPid == 0 && runtime.m_managerPid == 0 &&
            NetSenderGatewaySupervisor::alive(managerPid, managerBirth) == 0 && ok;
        if (scenario == 3)
        {
            const uint64_t observe = CSystem::monotonicMilliseconds() + 1200;
            while (ok && CSystem::monotonicMilliseconds() < observe)
            {
                ok = business.query(runtime) == NI_OK && runtime.m_phase == 0 &&
                    runtime.m_guardPid == 0 && runtime.m_managerPid == 0;
                CSystem::Sleep(1);
            }
        }
    }
    bool ownedExited = true;
    for (const auto& child : test.m_children)
    {
        ownedExited = child->terminateTree() && ownedExited;
    }
    const bool restored = ClientSupervisorRoot(previous);
    ok = ownedExited && restored && ok;
    if (!ownedExited)
    {
        return 1;
    }
    ok = CSystem::closeSharedAtomicFile(test.m_state) && ok;
    const std::vector<std::string> files = CSystem::findFilePath(test.m_directory, 3);
    for (const std::string& file : files)
    {
        ok = CSystem::deleteFile(CStringManager::Utf8ToUnicode(file)) && ok;
    }
    std::string boot;
    ok = CSystem::systemBootIdentity(boot) && ok;
    const std::string vendor = CSystem::joinPath(test.m_directory, "xueyelingshuang");
    const std::string role = CSystem::joinPath(vendor, "NetClientManager");
    for (const std::string& directory : {CSystem::joinPath(role, boot), role, vendor})
    {
#ifdef _WIN32
        ok = (RemoveDirectoryW(CStringManager::Utf8ToUnicode(directory).c_str()) != FALSE) && ok;
#else
        ok = (rmdir(directory.c_str()) == 0) && ok;
#endif
    }
    NetClientSupervisorTestSystem::m_root.clear();
    const bool cleaned = test.cleanup();
    return ok && cleaned ? 0 : 1;
}
    
/** 在公开命令确认旧 launch 的线性化点插入同一 Guard 的 Manager 恢复。
@param [in] directory 当前用例的隔离控制目录
@return 仅确认新代并输出实际恢复进程身份时为 true
*/
static bool ClientTestRecoveredStartupReceipt(const std::string& directory)
{
    NetSenderGatewayRegistry registry;
    std::string boot;
    if (!CSystem::systemBootIdentity(boot) ||
        !registry.open(CSystem::joinPath(CSystem::joinPath(directory, "xueyelingshuang/NetClientManager"), boot)))
    {
        return false;
    }
    NetTestProcess workers[3];
    NetSenderGatewayProcess identities[3];
    NetSenderGatewayProcess command;
    command.m_pid = CSystem::currentProcessPid();
    bool ok = CSystem::processIdentity(command.m_pid, command.m_birth);
    for (uint32_t index = 0; ok && index < 3; ++index)
    {
        ok = workers[index].start(CSystem::currentExecutablePathUtf8(),
            {"--guard-use-business", std::to_string(command.m_pid)},
            CSystem::joinPath(directory, "receipt-worker-" + std::to_string(index) + ".log"));
        identities[index].m_pid = workers[index].pid();
        ok = ok && CSystem::processIdentity(identities[index].m_pid, identities[index].m_birth);
    }
    bool advanced = false;
    uint64_t recoveredLaunch = 0;
    std::string receipt;
    if (ok)
    {
        NetClientSupervisorTestSystem::m_competingStart = [&]() {
            uint64_t head = 0;
            NetSenderGatewayRegistryState state;
            if (!registry.read(head, state) ||
                NetSenderGatewayRegistry::claim(state, identities[0], true, state.m_epoch, command) != 1 ||
                NetSenderGatewayRegistry::grant(state, identities[0], identities[1], state.m_launch) != 1 ||
                NetSenderGatewayRegistry::started(state, identities[1], state.m_launch) != 1 ||
                registry.publish(head, state, head) != 1) { return false; }
            NetClientSupervisorTestSystem::m_beforeCommit = [&]() {
                uint64_t current = 0;
                NetSenderGatewayRegistryState next;
                if (!workers[1].terminateTree() || !registry.read(current, next)) { return; }
                next.m_manager = NetSenderGatewayProcess();
                next.m_launch = ++next.m_serial;
                next.m_pendingLaunch = true;
                next.m_granted = next.m_started = next.m_ready = false;
                next.m_phase = NET_SENDER_GATEWAY_STARTING;
                recoveredLaunch = next.m_launch;
                advanced = NetSenderGatewayRegistry::grant(next, identities[0], identities[2], recoveredLaunch) == 1 &&
                    NetSenderGatewayRegistry::started(next, identities[2], recoveredLaunch) == 1 &&
                    registry.publish(current, next, current) == 1;
            };
            return true;
        };
        NetClientSupervisorTestSystem::m_ticketOutput = &receipt;
        std::atomic<bool> stopped(false);
        NetClientGuardCommand startup;
        const int result = startup.run({"--replace"}, stopped);
        NetClientSupervisorTestSystem::m_ticketOutput = nullptr;
        NetClientSupervisorTestSystem::m_beforeCommit = std::function<void()>();
        NetClientSupervisorTestSystem::m_competingStart = std::function<bool()>();
        uint64_t head = 0;
        NetSenderGatewayRegistryState actual;
        ok = advanced && result == 0 && registry.read(head, actual) && actual.m_command.m_pid == 0 &&
            actual.m_guard.equals(identities[0]) && actual.m_manager.equals(identities[2]) &&
            receipt == "CLIENT_GATEWAY_STARTED guard=" + std::to_string(identities[0].m_pid) +
                " manager=" + std::to_string(identities[2].m_pid) + " launch=" + std::to_string(recoveredLaunch) + "\n";
        // 已交付过 STARTED 的 Manager 此时退出；覆盖者先于原 Guard 观察到退出也不能夺走恢复资格。
        NetSenderGatewaySupervisor contender;
        NetSenderGatewayRuntime observed = {};
        const bool gated = workers[2].terminateTree() && contender.open(false) == NI_OK &&
            contender.claim(true, actual.m_epoch) == NI_READY && contender.query(observed) == NI_OK &&
            observed.m_replacerPid == 0 && observed.m_guardPid == identities[0].m_pid;
        std::printf("GUARD_RECOVERY_GATE waiting=%d\n", gated);
        ok = gated && ok;
        // 构造已授权给本进程的下一代 Manager，隔离检查首次发布 STARTED 时的 OS 查询失败。
        NetSenderGatewayProcess localManager;
        localManager.m_pid = command.m_pid;
        localManager.m_birth = command.m_birth;
        NetSenderGatewayRegistryState pending;
        uint64_t pendingHead = 0;
        const bool prepared = registry.read(pendingHead, pending) &&
            NetSenderGatewayRegistry::finished(pending, identities[0]) == 1 &&
            NetSenderGatewayRegistry::claim(pending, identities[0], false, pending.m_epoch) == 1 &&
            NetSenderGatewayRegistry::grant(pending, identities[0], localManager, pending.m_launch) == 1 &&
            registry.publish(pendingHead, pending, pendingHead) == 1;
        NetClientSupervisorTestSystem::m_unobservablePid = identities[0].m_pid;
        uint64_t ticket = UINT64_MAX;
        const bool unavailable = prepared &&
            contender.started(pending.m_launch) == NI_INVALID_STATE &&
            contender.started(pending.m_launch - 1) == NI_CANCELLED &&
            contender.claim(false, pending.m_epoch, identities[0].m_pid, identities[0].m_birth) == NI_INVALID_STATE &&
            contender.bind(identities[0].m_pid, identities[0].m_birth, "probe", false,
                pending.m_epoch, pending.m_serial, ticket) == NI_INVALID_STATE && ticket == UINT64_MAX &&
            contender.query(observed) == NI_OK && observed.m_phase == 1 && (observed.m_flags & 4) == 0;
        NetClientSupervisorTestSystem::m_unobservablePid = 0;
        const bool published = prepared && contender.started(pending.m_launch) == NI_OK;
        std::printf("GUARD_IDENTITY_UNAVAILABLE distinguished=%d recovered=%d\n", unavailable, published);
        ok = unavailable && published && ok;
        // 真实 Guard 已退出，Manager（本进程）尚在收尾，此时没有能接管启动的进程。
        const bool draining = workers[0].terminateTree() && contender.reconcile() == NI_OK &&
            contender.query(observed) == NI_OK && observed.m_phase == NET_SENDER_GATEWAY_STOPPING &&
            observed.m_guardPid == identities[0].m_pid && observed.m_replacerPid == 0 &&
            observed.m_managerPid == localManager.m_pid;
        ticket = UINT64_MAX;
        const bool rejected = draining &&
            contender.prepareStart(command.m_pid, command.m_birth, "orphan", false, observed.m_epoch,
                observed.m_revision, false, ticket, observed) == NI_INVALID_STATE &&
            contender.prepareStart(command.m_pid, command.m_birth, "automatic", true, observed.m_epoch,
                observed.m_revision, false, ticket, observed) == NI_INVALID_STATE && ticket == UINT64_MAX;
        std::printf("NO_GUARD_DURING_DRAIN rejected=%d\n", rejected);
        ok = rejected && ok;
        std::printf("GUARD_RECOVERED_RECEIPT advanced=%d result=%d passed=%d\n", advanced, result, ok);
    }
    for (NetTestProcess& child : workers)
    {
        if (child.pid() != 0) { ok = child.terminateTree() && ok; }
    }
    return registry.close() && ok;
}

int NetClientControlAtomicTest::bindingObservation()
{
    NetClientControlAtomicTest test;
    if (!test.prepare())
    {
        return 1;
    }
    NetClientSupervisorTestSystem::m_root = test.m_directory;
    bool ok = true;
    {
        NetSenderGatewaySupervisor control;
        NetSenderGatewayRuntime runtime = {};
        const uint32_t self = CSystem::currentProcessPid();
        uint64_t birth = 0, first = 0, second = 0;
        ok = CSystem::processIdentity(self, birth) && control.open() == NI_OK &&
            control.query(runtime) == NI_OK;
        const uint64_t epoch = runtime.m_epoch;
        const uint64_t revision = runtime.m_revision;
        NetSenderGatewaySupervisor other;
        const std::vector<std::string> failedStart = {"--business-pid=" + std::to_string(self),
            "--business-identity=" + std::to_string(birth), "--request-id=failed-start"};
        std::atomic<bool> stopped(false);
        NetClientSupervisorTestSystem::m_rejectStartup = true;
        NetClientGuardCommand rejected;
        const int rejectedResult = rejected.run(failedStart, stopped);
        NetClientSupervisorTestSystem::m_rejectStartup = false;
        ok = ok && rejectedResult == 1 && other.open(false) == NI_OK &&
            other.ticket(self, birth, first) == NI_NOT_FOUND &&
            other.prepareStart(self, birth, "automatic", true, epoch, revision, false, first, runtime) == NI_READY &&
            control.ticket(self, birth, first) == NI_NOT_FOUND;
        ok = ok && control.bind(self, birth, "first", false, epoch, runtime.m_revision, first) == NI_OK &&
            first != 0 && control.queryBound(self, birth, epoch, first, runtime) == NI_OK &&
            runtime.m_phase == 0 && runtime.m_managerPid == 0;
        std::vector<std::string> replace(failedStart);
        replace.push_back("--replace");
        NetClientSupervisorTestSystem::m_rejectStartup = true;
        NetClientGuardCommand failedReplacement;
        const int replaced = failedReplacement.run(replace, stopped);
        NetClientSupervisorTestSystem::m_rejectStartup = false;
        uint64_t retained = 0;
        ok = ok && replaced == 1 && other.ticket(self, birth, retained) == NI_OK && retained == first;
        {
            const std::vector<std::string> identity = {"--ticket", "--business-pid=" + std::to_string(self),
                "--business-identity=" + std::to_string(birth)};
            NetClientGuardCommand pending;
            const bool claimed = other.claim(false, epoch) == NI_OK;
            NetClientSupervisorTestSystem::m_stopOnWait = &stopped;
            const int cancelled = pending.run(failedStart, stopped);
            NetClientSupervisorTestSystem::m_stopOnWait = nullptr;
            NetClientGuardCommand lookup;
            std::string output;
            NetClientSupervisorTestSystem::m_ticketOutput = &output;
            const int queried = lookup.run(identity, stopped);
            NetClientSupervisorTestSystem::m_ticketOutput = nullptr;
            ok = claimed && cancelled == 1 && stopped.load() && queried == 0 &&
                output == "CLIENT_GATEWAY_TICKET ticket=" + std::to_string(first) + "\n" &&
                other.finished() == NI_OK && ok;
            stopped.store(false);
            ok = control.queryBound(self, birth, epoch, first, runtime) == NI_OK && ok;
        }
        const NetSenderGatewayRuntime before = runtime;
        ok = ok && control.release(self, birth, first, false) == NI_OK &&
            control.queryBound(self, birth, epoch, first, runtime) == NI_CANCELLED &&
            runtime.m_epoch == before.m_epoch && runtime.m_revision == before.m_revision &&
            runtime.m_flags == before.m_flags &&
            other.bind(self, birth, "automatic", true, epoch, revision, retained) != NI_OK;
        ok = ok && control.query(runtime) == NI_OK &&
            control.bind(self, birth, "second", false, epoch, runtime.m_revision, second) == NI_OK &&
            second != first && control.queryBound(self, birth, epoch, first, runtime) == NI_CANCELLED &&
            control.queryBound(self, birth, epoch, second, runtime) == NI_OK;
        ok = ok && control.queryBound(self, birth + 1, epoch, second, runtime) == NI_CANCELLED &&
            control.queryBound(self, birth, epoch, 0, runtime) == NI_INVALID_ARGUMENT;
        ok = ok && control.destroy() == NI_OK &&
            control.queryBound(self, birth, epoch, second, runtime) == NI_CANCELLED;
        ok = ok && control.query(runtime) == NI_OK && runtime.m_epoch != epoch &&
            control.bind(self, birth, "third", false, runtime.m_epoch, runtime.m_revision, first) == NI_OK &&
            control.queryBound(self, birth, epoch, second, runtime) == NI_CANCELLED &&
            control.queryBound(self, birth, runtime.m_epoch, first, runtime) == NI_OK;
        NetClientSupervisorTestSystem::m_competingStart = [&]() { return other.claim(false, runtime.m_epoch) == NI_OK; };
        NetClientSupervisorTestSystem::m_stopOnWait = &stopped;
        NetClientGuardCommand contender;
        const int resident = contender.run(std::vector<std::string>(), stopped);
        NetClientSupervisorTestSystem::m_competingStart = std::function<bool()>();
        NetClientSupervisorTestSystem::m_stopOnWait = nullptr;
        ok = resident == 0 && !stopped.load() && other.finished() == NI_OK && ok;
        // 本次替换的监视已结束；另一代在同一 epoch 常驻，不能用其存活延长本次命令。
        bool intervened = false;
        NetClientSupervisorTestSystem::m_competingStart = [&]() {
            intervened = other.claim(false, runtime.m_epoch) == NI_OK && other.finished() == NI_OK &&
                other.claim(false, runtime.m_epoch) == NI_OK;
            return intervened;
        };
        NetClientSupervisorTestSystem::m_stopOnWait = &stopped;
        NetClientGuardCommand ended;
        const int terminal = ended.run({"--replace"}, stopped);
        NetClientSupervisorTestSystem::m_competingStart = std::function<bool()>();
        NetClientSupervisorTestSystem::m_stopOnWait = nullptr;
        ok = intervened && terminal == 1 && !stopped.load() && other.finished() == NI_OK && ok;
#ifndef _WIN32
        NetClientSupervisorTestSystem::m_cancelProbe = true;
        NetClientSupervisorTestSystem::m_probeExit = -1;
        NetClientSupervisorTestSystem::m_stopOnWait = &stopped;
        {
            NetClientGuardCommand cancelled;
            ok = cancelled.run({"--replace"}, stopped) == 1 && stopped.load() && ok;
        }
        NetClientSupervisorTestSystem::m_cancelProbe = false;
        NetClientSupervisorTestSystem::m_stopOnWait = nullptr;
        ok = NetClientSupervisorTestSystem::m_probeExit == 128 + SIGTERM && ok;
#endif
        ok = ClientTestRecoveredStartupReceipt(test.m_directory) && ok;
    }
    const std::vector<std::string> files = CSystem::findFilePath(test.m_directory, 3);
    for (const std::string& file : files)
    {
        ok = CSystem::deleteFile(CStringManager::Utf8ToUnicode(file)) && ok;
    }
    std::string boot;
    ok = CSystem::systemBootIdentity(boot) && ok;
    const std::string vendor = CSystem::joinPath(test.m_directory, "xueyelingshuang");
    const std::string role = CSystem::joinPath(vendor, "NetClientManager");
    for (const std::string& directory : {CSystem::joinPath(role, boot), role, vendor})
    {
#ifdef _WIN32
        ok = (RemoveDirectoryW(CStringManager::Utf8ToUnicode(directory).c_str()) != FALSE) && ok;
#else
        ok = (rmdir(directory.c_str()) == 0) && ok;
#endif
    }
    NetClientSupervisorTestSystem::m_root.clear();
    const bool cleaned = test.cleanup();
    return ok && cleaned ? 0 : 1;
}

/** 设置当前串行测试创建子进程时继承的环境，不修改生产配置文件
@param [in] name,value 固定测试变量名和值；空值清除变量
@return 系统实际设置成功时true
*/
static bool ClientFixtureEnvironment(const char* name, const std::string& value)
{
#ifdef _WIN32
    return _putenv_s(name, value.c_str()) == 0;
#else
    return (value.empty() ? unsetenv(name) : setenv(name, value.c_str(), 1)) == 0;
#endif
}

int NetClientControlAtomicTest::runManagerFixture(const std::vector<std::string>& arguments, std::string& output)
{
    NetClientControlAtomicTest test;
    if (!test.prepare() || !CSystem::openSharedAtomicFile(test.m_path, 8, test.m_state))
    {
        return 1;
    }
    const std::string previousRoot = NetClientSupervisorTestSystem::m_root;
    NetClientSupervisorTestSystem::m_root = test.m_directory;
    bool ok = true;
    int32_t code = -1;
    {
        NetSenderGatewaySupervisor guard;
        NetSenderGatewayRuntime runtime = {};
        uint64_t birth = 0, ticket = 0;
        const uint32_t self = CSystem::currentProcessPid();
        ok = CSystem::processIdentity(self, birth) && guard.open() == NI_OK &&
            guard.query(runtime) == NI_OK &&
            guard.bind(self, birth, "manager-fixture", false, runtime.m_epoch, runtime.m_revision, ticket) == NI_OK &&
            guard.claim(false, runtime.m_epoch) == NI_OK && guard.query(runtime) == NI_OK;
        const char* names[] = {"NET_CLIENT_FIXTURE_ROOT", "NET_CLIENT_FIXTURE_GUARD",
            "NET_CLIENT_FIXTURE_BIRTH", "NET_CLIENT_FIXTURE_LAUNCH"};
        const std::string values[] = {test.m_directory, std::to_string(self),
            std::to_string(birth), std::to_string(runtime.m_launch)};
        std::string previous[4];
        for (size_t index = 0; index != 4; ++index)
        {
            previous[index] = CSystem::GetEnvironment(names[index]);
            ok = ClientFixtureEnvironment(names[index], values[index]) && ok;
        }
        const std::string log = CSystem::joinPath(test.m_directory, "manager-fixture.log");
        test.m_logs.push_back(log);
        test.m_children.push_back(std::unique_ptr<NetTestProcess>(new NetTestProcess));
        NetTestProcess& child = *test.m_children.back();
        std::vector<std::string> command(1, "--fixture-manager");
        command.insert(command.end(), arguments.begin(), arguments.end());
        const bool launched = ok && child.start(CSystem::currentExecutablePathUtf8(), command, log);
        for (size_t index = 0; index != 4; ++index)
        {
            ok = ClientFixtureEnvironment(names[index], previous[index]) && ok;
        }
        uint64_t childBirth = 0, expected = 0;
        ok = launched && ok && waitValue(test.m_state, 1, 1) &&
            CSystem::processIdentity(child.pid(), childBirth) &&
            guard.grant(child.pid(), childBirth, runtime.m_launch) == NI_OK &&
            CSystem::compareExchangeSharedAtomicFile(test.m_state, 2, expected, 1) == 1;
        if (ok)
        {
            ok = child.wait(30000, code) == 1 && child.waitTree(1000) == 1 && child.output(output);
        }
        const int32_t destroyed = guard.destroy();
        const bool exited = child.terminateTree();
        ok = exited && destroyed == NI_OK && ok;
        if (exited)
        {
            ok = guard.finished() == NI_OK && guard.query(runtime) == NI_OK &&
                runtime.m_phase == 0 && runtime.m_managerPid == 0 && runtime.m_guardPid == 0 && ok;
        }
    }
    NetClientSupervisorTestSystem::m_root = previousRoot;
    bool exited = true;
    for (const auto& child : test.m_children)
    {
        exited = child->terminateTree() && exited;
    }
    if (!exited || !CSystem::closeSharedAtomicFile(test.m_state))
    {
        return 1;
    }
    for (const std::string& file : CSystem::findFilePath(test.m_directory, 3))
    {
        ok = CSystem::deleteFile(CStringManager::Utf8ToUnicode(file)) && ok;
    }
    std::string boot;
    ok = CSystem::systemBootIdentity(boot) && ok;
    const std::string vendor = CSystem::joinPath(test.m_directory, "xueyelingshuang");
    const std::string role = CSystem::joinPath(vendor, "NetClientManager");
    for (const std::string& directory : {CSystem::joinPath(role, boot), role, vendor})
    {
#ifdef _WIN32
        ok = (RemoveDirectoryW(CStringManager::Utf8ToUnicode(directory).c_str()) != FALSE) && ok;
#else
        ok = (rmdir(directory.c_str()) == 0) && ok;
#endif
    }
    const bool cleaned = test.cleanup();
    return ok && cleaned ? code : 1;
}