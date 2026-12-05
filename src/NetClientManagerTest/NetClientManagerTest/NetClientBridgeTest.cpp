#include "NetClientBridgeTest.h"
#include "NetClientSupervisorTest.h"
#include <cstdlib>
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <cstdio>
#include <cstring>
#include <algorithm>
#ifndef _WIN32
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <spawn.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <crt_externs.h>
#else
extern char** environ;
#endif
#endif
#include <stdexcept>

#ifdef _WIN32
static const NetClientBridgeSocket kInvalidBridgeSocket = INVALID_SOCKET;
static const int kBridgeSendEnd = SD_SEND;
typedef int NetClientBridgeAddressSize;
#else
static const NetClientBridgeSocket kInvalidBridgeSocket = -1;
static const int kBridgeSendEnd = SHUT_WR;
typedef socklen_t NetClientBridgeAddressSize;
#endif

/** 为监听和已接纳的套接字分别启用非阻塞模式；子进程不继承回环监听
@param [in] socket 本次测试拥有的套接字
@return 是否完成选项设置
*/
static bool BridgeConfigureSocket(NetClientBridgeSocket socket)
{
#ifdef _WIN32
    u_long enabled = 1;
    return ioctlsocket(socket, FIONBIO, &enabled) == 0 &&
        SetHandleInformation(reinterpret_cast<HANDLE>(socket), HANDLE_FLAG_INHERIT, 0) != FALSE;
#else
    const int status = fcntl(socket, F_GETFL);
    const int flags = fcntl(socket, F_GETFD);
    if (status < 0 || flags < 0 || fcntl(socket, F_SETFL, status | O_NONBLOCK) < 0 ||
        fcntl(socket, F_SETFD, flags | FD_CLOEXEC) < 0)
    {
        return false;
    }
#ifdef SO_NOSIGPIPE
    const int enabled = 1;
    return setsockopt(socket, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled)) == 0;
#else
    return true;
#endif
#endif
}

/** 检查上一个非阻塞套接字操作是否允许重试
@return 暂时不可写或 POSIX 中断时返回 true
*/
static bool BridgeRetrySocket()
{
#ifdef _WIN32
    return WSAGetLastError() == WSAEWOULDBLOCK;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
#endif
}

/** 向自有回环连接发送有界数据，远端关闭报告普通错误
@param [in] socket,data,size 套接字、正文和字节数
@return 本次接纳字节数或负数
*/
static int BridgeSend(NetClientBridgeSocket socket, const char* data, int size)
{
#ifdef MSG_NOSIGNAL
    return static_cast<int>(send(socket, data, size, MSG_NOSIGNAL));
#else
    return static_cast<int>(send(socket, data, size, 0));
#endif
}

bool NetClientBridgeTest::startManager(const std::string& path, const std::vector<std::string>& arguments,
    uint32_t& pid, uint64_t& monitor)
{
#ifdef _WIN32
    return CSystem::startDetachedProcess(path, arguments, pid, monitor) == 0;
#else
    std::vector<char*> argv;
    argv.push_back(const_cast<char*>(path.c_str()));
    for (const std::string &arg : arguments)
    {
        argv.push_back(const_cast<char *>(arg.c_str()));
    }
    argv.push_back(nullptr);
    pid_t child = 0;
#ifdef __APPLE__
    char** environment = *_NSGetEnviron();
#else
    char** environment = environ;
#endif
    if (posix_spawn(&child, path.c_str(), nullptr, nullptr, argv.data(), environment) != 0)
    {
        return false;
    }
    pid = static_cast<uint32_t>(child);
    monitor = static_cast<uint64_t>(child);
    return true;
#endif
}

/** 读取本次拥有的子进程状态，退出时关闭句柄或回收 PID
@param [in,out] monitor 本次子进程标识，释放后清零
@param [out] code 正常退出码，异常结束为 -1
@return 运行中 0、已退出 1、系统错误 -1
*/
static int BridgePollManager(uint64_t& monitor, int32_t& code)
{
#ifdef _WIN32
    const int status = CSystem::pollProcessMonitor(monitor, code);
    if (status == 1)
    {
        CSystem::closeProcessMonitor(monitor);
    }
    return status;
#else
    int status = 0;
    const pid_t child = static_cast<pid_t>(monitor);
    const pid_t result = waitpid(child, &status, WNOHANG);
    if (result == 0 || (result < 0 && errno == EINTR))
    {
        return 0;
    }
    if (result != child)
    {
        if (result < 0 && errno == ECHILD) { monitor = 0; }
        return -1;
    }
    monitor = 0;
    code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return 1;
#endif
}

/** 回收正常停止失败的自有子进程，绝不按可复用 PID 重新打开 Windows 进程
@param [in,out] monitor startManager 取得且尚未释放的句柄或未回收子 PID，完成后清零
@return 已确认退出并回收时 true；系统失败为 false
*/
bool NetClientBridgeTest::stopOwnedProcess(uint64_t& monitor)
{
    if (monitor == 0) { return true; }
#ifdef _WIN32
    HANDLE process = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(monitor));
    /** 等待本次拥有的原句柄，不按 PID 重开
    @param [in] timeout 等待毫秒，零只查询
    @return 1 已退出、0 未退出、-1 系统错误
    */
    const auto wait = [process](uint32_t timeout) {
        const DWORD result = WaitForSingleObject(process, timeout);
        return result == WAIT_OBJECT_0 ? 1 : result == WAIT_TIMEOUT ? 0 : -1;
    };
    /** 请求终止测试拥有的子进程
    @return 请求被受理时 true，仍须等待确认退出
    */
    const auto terminate = [process]() { return TerminateProcess(process, 125) != FALSE; };
    /** 确认退出后释放原监视句柄并清零
    */
    const auto close = [&monitor]() { CSystem::closeProcessMonitor(monitor); };
    return stopOwnedProcessCalls(monitor, wait, terminate, close);
#else
    const pid_t child = static_cast<pid_t>(monitor);
    if (child <= 0) { monitor = 0; return false; }
    int status = 0;
    pid_t result;
    do { result = waitpid(child, &status, WNOHANG); } while (result < 0 && errno == EINTR);
    if (result == child || (result < 0 && errno == ECHILD))
    {
        monitor = 0;
        return true;
    }
    if (result < 0 || (kill(child, SIGKILL) != 0 && errno != ESRCH))
    {
        return false;
    }
    // 该 PID 是本进程尚未回收的直接子进程，在 waitpid 前不能被系统复用。
    do { result = waitpid(child, &status, 0); } while (result < 0 && errno == EINTR);
    const bool collected = result == child || (result < 0 && errno == ECHILD);
    if (collected) { monitor = 0; }
    return collected;
#endif
}

/** 断言测试条件并报告首次出错的阶段
@param [in] valid,message 检查结果和诊断
*/
static void BridgeRequire(bool valid, const char* message)
{
    if (!valid)
    {
        throw std::runtime_error(message);
    }
}

NetClientBridgeInbox::NetClientBridgeInbox() : m_hold(false), m_waiting(false), m_addressed(false)
{

}

void NetClientBridgeInbox::receive(int32_t pid, const char* buffer, int32_t length, MessageType type)
{
    NetSenderLocalPacketView packet = {};
    if (!m_addressed.load() && type == NET_SENDER_LOCAL_MESSAGE && length > 0 &&
        NetSenderLocalPacket::parse(reinterpret_cast<const uint8_t*>(buffer), static_cast<uint32_t>(length), packet) == NI_OK &&
        packet.m_kind == NET_LOCAL_ACK)
    {
        std::memcpy(m_endpoint, packet.m_target, sizeof(m_endpoint));
        std::memcpy(m_gateway, packet.m_source, sizeof(m_gateway));
        m_addressed.store(true);
    }
    if (m_hold.load() && type == NET_SENDER_LOCAL_MESSAGE)
    {
        m_waiting.store(true);
        while (m_hold.load())
        {
            CSystem::Sleep(1);
        }
    }
    NetSenderLocalInbox::receive(pid, buffer, length, type);
}

/** 串行启动测试子进程时临时提供独占目录和回环端口
@param [in] name,value 固定测试变量名及值，空串恢复为未设置
@return 实际环境更新成功时true
*/
static bool BridgeEnvironment(const char* name, const std::string& value)
{
#ifdef _WIN32
    return _putenv_s(name, value.c_str()) == 0;
#else
    return (value.empty() ? unsetenv(name) : setenv(name, value.c_str(), 1)) == 0;
#endif
}

NetClientBridgeTest::NetClientBridgeTest() :
m_local(m_inbox),
m_peer(0),
m_gatewayPid(0),
m_compact(false),
m_received(0),
m_closed(0),
m_valid(true),
#ifdef _WIN32
m_winsock(false),
#endif
m_receiving(false),
m_stream(kInvalidBridgeSocket),
m_monitor(0),
m_guardPid(0),
m_guardBirth(0)
{

}

NetClientBridgeTest::~NetClientBridgeTest()
{
    finish();
}

bool NetClientBridgeTest::finish(uint32_t timeoutMs)
{
    bool ok = true;
    m_inbox.m_hold.store(false);
    m_local.shutdown();
    if (m_receiving)
    {
        NetSenderDesktopBackend::processWork().uninitReceive();
        m_receiving = false;
    }
    for (NetClientBridgeSocket socket : m_sockets)
    {
#ifdef _WIN32
        ok = (closesocket(socket) == 0) && ok;
#else
        ok = (close(socket) == 0) && ok;
#endif
    }
    m_sockets.clear();
#ifdef _WIN32
    if (m_winsock)
    {
        ok = (WSACleanup() == 0) && ok;
        m_winsock = false;
    }
#endif
    if (m_guard)
    {
        const bool requested = m_control && m_control->destroy() == NI_OK;
        const bool normal = NetClientSupervisorTestSystem::waitGuardExit(*m_guard, m_guardPid, m_guardBirth, timeoutMs);
        const bool actualExited = m_guardPid != 0 && m_guardBirth != 0 &&
            NetSenderGatewaySupervisor::alive(m_guardPid, m_guardBirth) == 0;
        std::string output;
        const bool read = m_guard->output(output);
        if (!normal || !read)
        {
            std::fprintf(stderr, "bridge Guard cleanup failed\n%s", output.c_str());
        }
        const bool exited = m_guard->terminateTree();
        ok = requested && normal && read && exited && actualExited && ok;
        if (!exited || !actualExited)
        {
            return false;
        }
        if (m_monitor != 0)
        {
            int32_t managerCode = -1;
            ok = BridgePollManager(m_monitor, managerCode) == 1 && managerCode == 0 && ok;
        }
        m_guard.reset();
        m_guardPid = 0;
        m_guardBirth = 0;
        m_control.reset();
        NetClientSupervisorTestSystem::m_root = m_previousRoot;
        for (const std::string& file : CSystem::findFilePath(m_directory, 3))
        {
            ok = CSystem::deleteFile(CStringManager::Utf8ToUnicode(file)) && ok;
        }
        std::string boot;
        ok = CSystem::systemBootIdentity(boot) && ok;
        const std::string vendor = CSystem::joinPath(m_directory, "xueyelingshuang");
        const std::string role = CSystem::joinPath(vendor, "NetClientManager");
        for (const std::string& directory : {CSystem::joinPath(role, boot), role, vendor})
        {
#ifdef _WIN32
            ok = (RemoveDirectoryW(CStringManager::Utf8ToUnicode(directory).c_str()) != FALSE) && ok;
#else
            ok = (rmdir(directory.c_str()) == 0) && ok;
#endif
        }
    }
    if (m_monitor)
    {
        const std::string stop = CSystem::joinPath(m_directory, "stop");
        intptr_t file = CSystem::openFileHandle(stop.c_str(), 2);
        if (file == -1 || !CSystem::closeFileHandle(&file))
        {
            ok = false;
        }
        int32_t code = -1;
        const uint64_t deadline = CSystem::monotonicMilliseconds() + timeoutMs;
        int status = 0;
        while (CSystem::monotonicMilliseconds() < deadline)
        {
            status = BridgePollManager(m_monitor, code);
            if (status != 0) { break; }
            CSystem::Sleep(5);
        }
        ok = (status == 1 && code == 0 && CSystem::monotonicMilliseconds() < deadline) && ok;
        if (m_monitor != 0)
        {
            // 清理成功也不能把退出超时改判为通过。
            ok = false;
            if (!stopOwnedProcess(m_monitor))
            {
                std::fprintf(stderr, "bridge owned child cleanup failed\n");
            }
        }
        if (m_monitor == 0 && CSystem::DirOrFileExist(stop))
        {
            ok = CSystem::deleteFile(stop.c_str()) && ok;
        }
    }
    if (m_monitor == 0 && !m_directory.empty())
    {
        const std::string cache = CSystem::joinPath(m_directory, "cache");
        if (CSystem::DirOrFileExist(cache))
        {
            ok = CSystem::deleteFile(cache.c_str()) && ok;
        }
#ifdef _WIN32
        ok = (RemoveDirectoryW(CStringManager::Utf8ToUnicode(m_directory).c_str()) != FALSE) && ok;
#else
        ok = (rmdir(m_directory.c_str()) == 0) && ok;
#endif
        m_directory.clear();
    }
    return ok;
}

NetInterfaceTunnelRecord NetClientBridgeTest::record(uint32_t index, std::vector<uint8_t>& payload, bool compact)
{
    payload.resize(index == 0 || compact ? 1 : 8192);
    for (size_t offset = 0; offset < payload.size(); ++offset)
    {
        payload[offset] = static_cast<uint8_t>(index * 19 + offset * 11);
    }
    NetInterfaceTunnelRecord value = {};
    value.m_kind = NI_TUNNEL_BYTES;
    value.m_product = 7;
    value.m_channel = 1000 + index;
    value.m_data = payload.data();
    value.m_size = static_cast<uint32_t>(payload.size());
    return value;
}

/** 追加一条完整的 NTW3 编码
@param [in] value 记录
@param [in,out] bytes 接收连续的编码副本
*/
static void BridgeAppend(const NetInterfaceTunnelRecord& value, std::vector<uint8_t>& bytes)
{
    const size_t offset = bytes.size();
    const uint32_t size = NET_INTERFACE_TUNNEL_HEADER_SIZE + value.m_size;
    bytes.resize(offset + size);
    uint32_t written = 0;
    BridgeRequire(NetInterfaceTunnel::encode(value, bytes.data() + offset, size, written) == NI_OK && written == size,
        "bridge encode");
}

void NetClientBridgeTest::start(bool constrainReceiver)
{
#ifdef _WIN32
    WSADATA winsock = {};
    BridgeRequire(WSAStartup(MAKEWORD(2, 2), &winsock) == 0, "winsock startup");
    m_winsock = true;
#endif
    NetClientBridgeSocket listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    BridgeRequire(listener != kInvalidBridgeSocket, "loopback socket");
    m_sockets.push_back(listener);
    int window = 64 * 1024;
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    NetClientBridgeAddressSize size = sizeof(address);
    BridgeRequire(BridgeConfigureSocket(listener) &&
        setsockopt(listener, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&window), sizeof(window)) == 0 &&
        bind(listener, reinterpret_cast<sockaddr*>(&address), size) == 0 && listen(listener, 8) == 0 &&
        getsockname(listener, reinterpret_cast<sockaddr*>(&address), &size) == 0, "loopback listen");
    const std::string token = CSystem::uuid(0);
    BridgeRequire(!token.empty(), "isolated cache name");
    const std::string root = CSystem::GetEnvironment("XUEYELINGSHUANG");
    const std::string directory = CSystem::joinPath(root.empty() ? "." : CSystem::joinPath(root, "src/temp"), "NetClientBridge-" + token);
#ifdef _WIN32
    BridgeRequire(CreateDirectoryW(CStringManager::Utf8ToUnicode(directory).c_str(), nullptr) != FALSE, "isolated cache directory");
#else
    BridgeRequire(mkdir(directory.c_str(), 0700) == 0, "isolated cache directory");
#endif
    m_directory = directory;
    const std::string absoluteDirectory = CSystem::canonicalPathUtf8(directory, false, true);
    BridgeRequire(!absoluteDirectory.empty(), "absolute owned cache directory");
    m_directory = absoluteDirectory;
    m_previousRoot = NetClientSupervisorTestSystem::m_root;
    NetClientSupervisorTestSystem::m_root = m_directory;
    m_control.reset(new NetSenderGatewaySupervisor);
    NetSenderGatewayRuntime runtime = {};
    const uint32_t self = CSystem::currentProcessPid();
    uint64_t birth = 0, ticket = 0;
    BridgeRequire(CSystem::processIdentity(self, birth) && m_control->open() == NI_OK &&
        m_control->query(runtime) == NI_OK &&
        m_control->bind(self, birth, "bridge", false, runtime.m_epoch, runtime.m_revision, ticket) == NI_OK,
        "bridge business registration");
    const std::string previousRoot = CSystem::GetEnvironment("NET_GATEWAY_TEST_CONTROL_ROOT");
    const std::string previousPort = CSystem::GetEnvironment("NET_CLIENT_BRIDGE_PORT");
    const bool configured = BridgeEnvironment("NET_GATEWAY_TEST_CONTROL_ROOT", m_directory) &&
        BridgeEnvironment("NET_CLIENT_BRIDGE_PORT", std::to_string(ntohs(address.sin_port)));
    m_guard.reset(new NetTestProcess);
    const bool launched = configured && m_guard->start(CSystem::currentExecutablePathUtf8(),
        {"--actual-guard-child", m_directory, std::to_string(runtime.m_epoch)}, CSystem::joinPath(m_directory, "guard.log"));
    const bool restoredRoot = BridgeEnvironment("NET_GATEWAY_TEST_CONTROL_ROOT", previousRoot);
    const bool restoredPort = BridgeEnvironment("NET_CLIENT_BRIDGE_PORT", previousPort);
    BridgeRequire(launched && restoredRoot && restoredPort, "bridge actual Guard launch");
    /** 等待当前Guard为实际Manager发布STARTED，保留完整进程身份
    @return 本批完整身份和实际本地初始化均可观察时true
    */
    waitUntil([&]() {
        BridgeRequire(NetClientSupervisorTestSystem::guardLauncherValid(*m_guard) && m_control->query(runtime) == NI_OK,
            "bridge Guard exited before Manager STARTED");
        return runtime.m_phase == 2 && (runtime.m_flags & 4) != 0;
    }, "bridge manager STARTED");
    const uint32_t pid = runtime.m_managerPid;
    BridgeRequire(NetClientSupervisorTestSystem::guardIdentity(*m_guard, runtime) && pid != 0 && pid != runtime.m_guardPid &&
        NetSenderGatewaySupervisor::alive(pid, runtime.m_managerBirth) == 1, "bridge Manager identity");
    m_guardPid = runtime.m_guardPid;
    m_guardBirth = runtime.m_guardBirth;
#ifdef _WIN32
    std::vector<uint32_t> owned;
    BridgeRequire(m_guard->ownedProcesses(CSystem::currentExecutablePathUtf8(), owned) && std::find(owned.begin(), owned.end(), pid) != owned.end(),
        "bridge Manager belongs to owned tree");
    HANDLE monitor = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE, FALSE, pid);
    BridgeRequire(monitor != nullptr, "bridge owned Manager monitor");
    m_monitor = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(monitor));
    uint64_t observedBirth = 0;
    BridgeRequire(CSystem::processIdentity(pid, observedBirth) && observedBirth == runtime.m_managerBirth,
        "bridge opened exact Manager birth");
#endif
    BridgeRequire(NetSenderDesktopBackend::processWork().setReceiveName("NetClientBridge-" + token), "unique IPC name");
    BridgeRequire(NetSenderDesktopBackend::processWork().addProcessReceiveCallback(&m_inbox), "IPC callback registration");
    m_receiving = true;
    ProcessWorkMemoryConfig memory;
    if (constrainReceiver)
    {
        memory.m_localQueueBytes = 65536;
    }
    BridgeRequire(NetSenderDesktopBackend::processWork().initReceive(16452, constrainReceiver ? 4 : 128, 0, 0, 0, 0, memory),
        "start IPC receiver");
    uint64_t peer = 0;
    BridgeRequire(m_local.connectRaw(static_cast<int32_t>(pid), CSystem::secureRandomBytesCallback,
        nullptr, this, peer) == NI_OK, "connect IPC to new manager");
    m_local.poll();
    BridgeRequire(m_peer == peer && peer, "IPC ready");
    std::vector<uint8_t> payload, marker;
    const NetInterfaceTunnelRecord opening = record(0, payload);
    BridgeAppend(opening, marker);
    BridgeRequire(m_local.sendRecord(peer, opening) == NI_OK, "publish business marker");
    /** 推进本机发送并接纳回环 TCP；同步借用开场记录及当前连接集合
    @return 已找到并消费业务开场记录时返回 true
    */
    waitUntil([&]() {
        m_local.poll();
        NetClientBridgeSocket connection = accept(listener, nullptr, nullptr);
        if (connection != kInvalidBridgeSocket)
        {
            m_sockets.push_back(connection);
            BridgeRequire(BridgeConfigureSocket(connection), "accepted socket options");
        }
        else
        {
            BridgeRequire(BridgeRetrySocket(), "loopback accept");
        }
        for (size_t index = 1; index < m_sockets.size(); ++index)
        {
            char bytes[NET_INTERFACE_TUNNEL_HEADER_SIZE + 1];
            const int got = recv(m_sockets[index], bytes, sizeof(bytes), MSG_PEEK);
            if (got == sizeof(bytes) && std::memcmp(bytes, marker.data(), sizeof(bytes)) == 0)
            {
                m_stream = m_sockets[index];
                BridgeRequire(recv(m_stream, bytes, sizeof(bytes), 0) == sizeof(bytes), "consume business marker");
                return true;
            }
        }
        return false;
    }, "business TCP stream beside discovery stream");
}

void NetClientBridgeTest::receiveTcp(const std::vector<uint8_t>& expected)
{
    size_t offset = 0;
    /** 逐字节接收并核对预期正文；同步更新已收偏移，读取失败或错序时抛出测试错误
    @return 收到 EOF 且正文完整时返回 true
    */
    waitUntil([&]() {
        char bytes[65536];
        int got = 0;
        while ((got = recv(m_stream, bytes, sizeof(bytes), 0)) > 0)
        {
            BridgeRequire(offset + got <= expected.size() &&
                std::memcmp(bytes, expected.data() + offset, got) == 0, "TCP bytes out of order or duplicated");
            offset += got;
        }
        if (got == 0)
        {
            std::printf("bridge TCP EOF bytes=%llu expected=%llu\n", static_cast<unsigned long long>(offset),
                static_cast<unsigned long long>(expected.size()));
            BridgeRequire(offset == expected.size(), "TCP closed before last record");
            return true;
        }
        BridgeRequire(BridgeRetrySocket(), "TCP read failed");
        if (!m_compact)
        {
            m_local.poll();
        }
        return false;
    }, "TCP EOF deadline");
}

int NetClientBridgeTest::toTcp()
{
    NetClientBridgeTest host;
    host.start();
    const uint32_t count = 512;
    uint32_t sent = 0;
    std::vector<uint8_t> payload, expected;
    /** 重试尚未接纳的本机记录并推进发送；同步更新发送计数和独立预期正文
    @return 全部记录接纳且本机输出排空时返回 true
    */
    waitUntil([&]() {
        while (sent < count)
        {
            const NetInterfaceTunnelRecord value = record(sent + 1, payload);
            const int32_t result = host.m_local.sendRecord(host.m_peer, value);
            if (result == NI_LIMIT_EXCEEDED)
            {
                break;
            }
            BridgeRequire(result == NI_OK, "IPC final stream submission");
            BridgeAppend(value, expected);
            ++sent;
        }
        host.m_local.poll();
        return sent == count && host.m_local.outputState(host.m_peer) == NI_OK;
    }, "publish IPC records before END");
    host.m_local.close(host.m_peer, NI_OK);
    host.m_local.poll();
    host.receiveTcp(expected);
    return host.finish() ? 0 : 1;
}

#ifdef _WIN32
int NetClientBridgeTest::guardRecovery()
{
    NetClientBridgeTest host;
    NetSenderLocal recoveredLocal(host.m_inbox);
    bool passed = true;
    try
    {
        host.start();
        const uint32_t original = static_cast<uint32_t>(host.m_gatewayPid);
        const uint32_t guardPid = host.m_guard->pid();
        NetSenderGatewayRuntime originalRuntime = {};
        BridgeRequire(host.m_control->query(originalRuntime) == NI_OK &&
            originalRuntime.m_managerPid == original && originalRuntime.m_guardPid == guardPid,
            "recovery original granted identity");
        std::vector<uint8_t> payload, pending;
        const NetInterfaceTunnelRecord oldRequest = record(3001, payload);
        BridgeAppend(oldRequest, pending);
        BridgeRequire(host.m_local.sendRecord(host.m_peer, oldRequest) == NI_OK, "recovery original request admitted");
        size_t oldBytes = 0;
        /** 核对旧请求已到实际TCP服务端；服务端刻意不响应，保持本请求在途
        @return 旧请求正文全部实际收到时true
        */
        waitUntil([&]() {
            host.m_local.poll();
            char bytes[65536];
            const int got = recv(host.m_stream, bytes, sizeof(bytes), 0);
            if (got > 0)
            {
                BridgeRequire(oldBytes + got <= pending.size() &&
                    std::memcmp(bytes, pending.data() + oldBytes, got) == 0, "recovery old request bytes");
                oldBytes += got;
            }
            else
            {
                BridgeRequire(got < 0 && BridgeRetrySocket(), "recovery old request premature close");
            }
            return oldBytes == pending.size();
        }, "recovery original in-flight request");
        BridgeRequire(host.m_received == 0, "recovery old request unexpectedly completed");
        BridgeRequire(TerminateProcess(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(host.m_monitor)), 1) != FALSE,
            "recovery terminate exact original process");
        /** 保留原始句柄直至观察到指定异常退出码，不把提交终止当完成
        @return 原管理器已退出并回收时true
        */
        waitUntil([&]() {
            int32_t code = -1;
            const int status = BridgePollManager(host.m_monitor, code);
            BridgeRequire(status >= 0 && (status == 0 || code == 1), "recovery original abnormal exit");
            return status == 1;
        }, "recovery original exit deadline");
        host.m_local.close(host.m_peer, NI_OK);
        /** 关闭仍可能排空已接纳的IPC尾部；必须观察实际唯一终态，不能假定一次poll完成
        @return 原连接实际关闭且在途请求没有虚构响应时true
        */
        waitUntil([&]() {
            host.m_local.poll();
            BridgeRequire(host.m_closed <= 1 && host.m_received == 0 && host.m_valid,
                "recovery old connection duplicate terminal or response");
            return host.m_closed == 1;
        }, "recovery old connection terminal without response");
        // 已启动的本机运输不可重新配置；回收旧实例，再为新管理器建立独立代次。
        host.m_local.shutdown();
        host.m_peer = 0;
        host.m_closed = 0;
        const size_t firstNewSocket = host.m_sockets.size();
        uint32_t recovered = 0;
        /** 从生产Supervisor观察新授权，核对实际Guard拥有树及完整出生身份
        @return 当前新代实际STARTED时true
        */
        waitUntil([&]() {
            int32_t guardCode = -1;
            NetSenderGatewayRuntime runtime = {};
            BridgeRequire(host.m_guard->poll(guardCode) == 0 && host.m_control->query(runtime) == NI_OK,
                "recovery Guard exited before new manager");
            // 旧进程退出后 PID 可复用，以 PID 和出生身份二者确认是否仍是旧实例。
            if (runtime.m_phase != 2 || (runtime.m_flags & 4) == 0 ||
                (runtime.m_managerPid == original && runtime.m_managerBirth == originalRuntime.m_managerBirth))
            {
                return false;
            }
            BridgeRequire(runtime.m_guardPid == guardPid && runtime.m_guardBirth == originalRuntime.m_guardBirth &&
                runtime.m_launch != originalRuntime.m_launch && runtime.m_managerPid != guardPid,
                "recovery new grant identity");
            std::vector<uint32_t> owned;
            BridgeRequire(host.m_guard->ownedProcesses(CSystem::currentExecutablePathUtf8(), owned) &&
                std::find(owned.begin(), owned.end(), runtime.m_managerPid) != owned.end(),
                "recovery new Manager belongs to owned tree");
            HANDLE monitor = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE,
                FALSE, runtime.m_managerPid);
            BridgeRequire(monitor != nullptr, "recovery open owned child monitor");
            host.m_monitor = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(monitor));
            uint64_t birth = 0;
            BridgeRequire(CSystem::processIdentity(runtime.m_managerPid, birth) && birth == runtime.m_managerBirth,
                "recovery opened exact child birth");
            recovered = runtime.m_managerPid;
            return true;
        }, "recovery new manager STARTED deadline");
        host.m_gatewayPid = static_cast<int32_t>(recovered);
        uint64_t peer = 0;
        const int32_t connected = recoveredLocal.connectRaw(static_cast<int32_t>(recovered), CSystem::secureRandomBytesCallback,
            nullptr, &host, peer);
        std::printf("GUARD_RECOVERY_CONNECT result=%d original=%u recovered=%u\n", connected, original, recovered);
        BridgeRequire(connected == NI_OK, "recovery connect new business peer");
        recoveredLocal.poll();
        BridgeRequire(host.m_peer == peer && peer != 0 && host.m_valid, "recovery new IPC ready");
        std::vector<uint8_t> expected;
        const NetInterfaceTunnelRecord fresh = record(1, payload);
        BridgeAppend(fresh, expected);
        BridgeRequire(recoveredLocal.sendRecord(peer, fresh) == NI_OK, "recovery fresh request admitted");
        std::vector<std::vector<uint8_t>> streams;
        std::vector<bool> ended;
        NetClientBridgeSocket business = kInvalidBridgeSocket;
        /** 逐次接纳新TCP流并保留完整前缀；所有NTW3流只能出现唯一的新请求，不得携带旧请求
        @return 新请求在唯一业务流完整到达时true
        */
        const auto observe = [&]() -> bool {
            recoveredLocal.poll();
            for (;;)
            {
                NetClientBridgeSocket connection = accept(host.m_sockets.front(), nullptr, nullptr);
                if (connection == kInvalidBridgeSocket)
                {
                    BridgeRequire(BridgeRetrySocket(), "recovery accept failed");
                    break;
                }
                host.m_sockets.push_back(connection);
                streams.push_back(std::vector<uint8_t>());
                ended.push_back(false);
                BridgeRequire(BridgeConfigureSocket(connection), "recovery accepted socket options");
                BridgeRequire(streams.size() <= 64, "recovery connection count bound");
            }
            for (size_t index = firstNewSocket; index < host.m_sockets.size(); ++index)
            {
                std::vector<uint8_t>& bytes = streams[index - firstNewSocket];
                char buffer[65536];
                const int got = recv(host.m_sockets[index], buffer, sizeof(buffer), 0);
                if (got > 0)
                {
                    bytes.insert(bytes.end(), buffer, buffer + got);
                }
                else
                {
                    BridgeRequire(got == 0 || BridgeRetrySocket(), "recovery observed stream failed");
                    ended[index - firstNewSocket] = got == 0;
                }
                BridgeRequire(bytes.size() <= 65536, "recovery observation size bound");
                // 同一监听器也接收管理器的发现通路，它以HELLO开始；业务原始通路以BYTES开始。
                // 所有流仍完整保留并检查旧请求，不能仅凭共同的NTW3魔数归类成业务流。
                BridgeRequire(std::search(bytes.begin(), bytes.end(), pending.begin(), pending.end()) == bytes.end(),
                    "recovery old in-flight frame replayed on new stream");
                if (bytes.size() >= NET_INTERFACE_TUNNEL_HEADER_SIZE &&
                    std::memcmp(bytes.data(), expected.data(), 4) == 0 && bytes[5] == NI_TUNNEL_BYTES)
                {
                    BridgeRequire(bytes.size() <= expected.size() &&
                        std::memcmp(bytes.data(), expected.data(), bytes.size()) == 0,
                        "recovery forbidden old or duplicated request");
                    BridgeRequire(business == kInvalidBridgeSocket || business == host.m_sockets[index],
                        "recovery duplicate business connection");
                    business = host.m_sockets[index];
                    BridgeRequire(got != 0 || bytes.size() == expected.size(), "recovery truncated business stream");
                }
            }
            if (business == kInvalidBridgeSocket)
            {
                return false;
            }
            for (size_t index = firstNewSocket; index < host.m_sockets.size(); ++index)
            {
                if (host.m_sockets[index] == business)
                {
                    return streams[index - firstNewSocket].size() == expected.size();
                }
            }
            return false;
        };
        waitUntil(observe, "recovery fresh TCP request deadline");
        size_t response = 0;
        /** 服务端真实回传新请求正文，持续检查其他连接的旧请求重放
        @return 新客户端逐字节核对一条完整响应后true
        */
        waitUntil([&]() {
            observe();
            if (response < expected.size())
            {
                const int sent = BridgeSend(business, reinterpret_cast<const char*>(expected.data() + response),
                    static_cast<int>(expected.size() - response));
                if (sent > 0)
                {
                    response += sent;
                }
                else
                {
                    BridgeRequire(sent < 0 && BridgeRetrySocket(), "recovery response send failed");
                }
            }
            BridgeRequire(host.m_valid && host.m_received <= 1 && host.m_closed == 0,
                "recovery wrong response or premature close");
            return response == expected.size() && host.m_received == 1;
        }, "recovery bidirectional business deadline");
        const std::string stopPath = CSystem::joinPath(host.m_directory, "stop");
        intptr_t stop = CSystem::openFileHandle(stopPath.c_str(), 2);
        BridgeRequire(stop != -1 && CSystem::closeFileHandle(&stop), "recovery cooperative stop marker");
        /** 一直观察到新Manager与Guard正常退出；不以某一时刻没有重放作为成功
        @return Guard已观察新管理器正常退出并自行退出时true
        */
        waitUntil([&]() {
            observe();
            BridgeRequire(host.m_received == 1, "recovery late duplicate response");
            int32_t code = -1;
            const int status = host.m_guard->poll(code);
            BridgeRequire(status >= 0 && (status == 0 || code == 0), "recovery Guard normal stop");
            return status == 1;
        }, "recovery Guard final stop deadline");
        /** Guard退出后仍排空内核中已接纳的尾字节及连接，禁止事件观察以所有新流EOF结束
        @return 已接纳的新流均实际读到EOF时true
        */
        waitUntil([&]() {
            observe();
            BridgeRequire(host.m_received == 1, "recovery response duplicated while draining final TCP bytes");
            for (bool eof : ended)
            {
                if (!eof)
                {
                    return false;
                }
            }
            return !ended.empty();
        }, "recovery all streams final EOF");
        int32_t code = -1;
        NetSenderGatewayRuntime endedRuntime = {};
        BridgeRequire(BridgePollManager(host.m_monitor, code) == 1 && code == 0 &&
            host.m_guard->waitTree(1000) == 1 && host.m_control->query(endedRuntime) == NI_OK &&
            endedRuntime.m_phase == 0 && endedRuntime.m_guardPid == 0 && endedRuntime.m_managerPid == 0,
            "recovery actual ownership released");
        BridgeRequire(CSystem::deleteFile(stopPath.c_str()), "recovery remove stop marker");
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "%s\n", error.what());
        passed = false;
    }
    recoveredLocal.shutdown();
    const bool hostCleaned = host.finish();
    return passed && hostCleaned ? 0 : 1;
}
#endif

int NetClientBridgeTest::toLocal()
{
    NetClientBridgeTest host;
    host.start(true);
    const uint32_t count = 64;
    std::vector<uint8_t> payload, bytes;
    for (uint32_t index = 1; index <= count; ++index)
    {
        BridgeAppend(record(index, payload), bytes);
    }
    host.m_inbox.m_hold.store(true);
    size_t sent = 0;
    /** 把剩余预期正文提交到回环 TCP；同步更新已发偏移
    @return 全部字节已由套接字接纳时返回 true
    */
    waitUntil([&]() {
        const int result = BridgeSend(host.m_stream, reinterpret_cast<const char*>(bytes.data() + sent),
            static_cast<int>(bytes.size() - sent));
        if (result > 0)
        {
            sent += result;
        }
        else
        {
            BridgeRequire(result < 0 && BridgeRetrySocket(), "loopback send failed");
        }
        return sent == bytes.size();
    }, "send TCP stream");
    /** 读取本机收件箱的暂停观察位，不修改运输状态
    @return 实际收件线程已在暂停点等待时返回 true
    */
    waitUntil([&]() { return host.m_inbox.m_waiting.load(); }, "IPC receiver remains paused before TCP FIN");
    BridgeRequire(shutdown(host.m_stream, kBridgeSendEnd) == 0, "TCP FIN");
    host.receiveTcp(std::vector<uint8_t>());
    host.m_inbox.m_hold.store(false);
    /** 推进本机接收，观察本次连接结束回调
    @return 已收到结束回调时返回 true
    */
    waitUntil([&]() {
        host.m_local.poll();
        return host.m_closed != 0;
    }, "IPC close delivery");
    std::printf("bridge IPC END records=%u expected=%u closes=%u\n", host.m_received, count, host.m_closed);
    BridgeRequire(host.m_valid && host.m_received == count && host.m_closed == 1, "IPC closed before last record");
    return host.finish() ? 0 : 1;
}

/** 向真实 IPC 运输提交一个有序数据包或结束包，重试只针对未发布的背压
@param [in,out] channel 本次连接的 IPC 发送器
@param [in] packet 带双方代次的包，正文借用到本次发布
*/
void NetClientBridgeTest::sendPacket(NetSenderIpcChannel& channel, const NetSenderLocalPacketView& packet)
{
    uint8_t bytes[16440];
    uint32_t size = 0;
    BridgeRequire(NetSenderLocalPacket::encode(packet, bytes, sizeof(bytes), size) == NI_OK, "encode packed IPC");
    /** 重试发布捕获的完整 IPC 包，只接受可重试背压
    @return 本包已被 IPC 接纳时返回 true
    */
    waitUntil([&]() {
        const int32_t result = channel.trySend(bytes, size, NET_SENDER_LOCAL_MESSAGE);
        BridgeRequire(result == NET_SENDER_IPC_ACCEPTED || NetSenderIpcChannel::retryable(result), "publish packed IPC");
        return result == NET_SENDER_IPC_ACCEPTED;
    }, "packed IPC stalled");
}

int NetClientBridgeTest::duplexToTcp()
{
    NetClientBridgeTest host;
    host.start();
    host.m_compact = true;
    /** 观察实际初始 ACK 提供的两端代次，不推算连接身份
    @return 收件箱已收到完整寻址信息时返回 true
    */
    waitUntil([&]() { return host.m_inbox.m_addressed.load(); }, "IPC generations from initial ACK");
    NetSenderIpcChannel channel;
    BridgeRequire(channel.open(host.m_gatewayPid, CSystem::currentProcessPid(), 16440) == NET_SENDER_IPC_ACCEPTED,
        "open packed IPC publisher");
    NetSenderLocalPacketView packet = {};
    std::memcpy(packet.m_source, host.m_inbox.m_endpoint, sizeof(packet.m_source));
    std::memcpy(packet.m_target, host.m_inbox.m_gateway, sizeof(packet.m_target));
    std::vector<uint8_t> expected, payload;
    for (uint32_t index = 1; index <= 4800; ++index)
    {
        BridgeAppend(record(index, payload, true), expected);
    }
    // 一包包含 600 条，远超一次 poll 的解码预算。END 可在最后一包仍有前缀待解码时到达。
    packet.m_kind = NET_LOCAL_DATA;
    packet.m_packet = 1;
    for (size_t offset = 0; offset < expected.size(); offset += 15000)
    {
        ++packet.m_packet;
        packet.m_data = expected.data() + offset;
        packet.m_size = 15000;
        sendPacket(channel, packet);
    }
    packet.m_kind = NET_LOCAL_END;
    packet.m_packet = 0;
    packet.m_size = 0;
    packet.m_data = nullptr;
    sendPacket(channel, packet);
    const int sent = BridgeSend(host.m_stream, reinterpret_cast<const char*>(expected.data()),
        static_cast<int>(expected.size()));
    BridgeRequire(sent >= 25, "reverse TCP records overlap IPC END");
    host.receiveTcp(expected);
    return host.finish() ? 0 : 1;
}

int NetClientBridgeTest::duplexToLocal()
{
    NetClientBridgeTest host;
    host.start();
    host.m_compact = true;
    const uint32_t count = 4800;
    std::vector<uint8_t> bytes, payload;
    for (uint32_t index = 1; index <= count; ++index)
    {
        BridgeAppend(record(index, payload, true), bytes);
    }
    // 先让真实 IPC 发送队列持有反向记录，使 TCP FIN 到达时还有反向写，覆盖多轮入站解码。
    const NetInterfaceTunnelRecord reverseRecord = record(0, payload);
    uint32_t reverse = 0;
    for (; reverse < 4096; ++reverse)
    {
        const int32_t result = host.m_local.sendRecord(host.m_peer, reverseRecord);
        if (result == NI_LIMIT_EXCEEDED)
        {
            break;
        }
        BridgeRequire(result == NI_OK, "prequeue reverse IPC records");
    }
    BridgeRequire(reverse > 0, "reverse IPC queue is empty");
    host.m_local.poll();
    size_t sent = 0;
    /** 提交双向场景的剩余 TCP 正文；同步更新本次已发偏移
    @return 本次全部正文已被套接字接纳时返回 true
    */
    waitUntil([&]() {
        const int size = BridgeSend(host.m_stream, reinterpret_cast<const char*>(bytes.data() + sent),
            static_cast<int>(bytes.size() - sent));
        if (size > 0)
        {
            sent += size;
        }
        else
        {
            BridgeRequire(size < 0 && BridgeRetrySocket(), "duplex TCP write");
        }
        return sent == bytes.size();
    }, "duplex publish TCP prefix");
    BridgeRequire(shutdown(host.m_stream, kBridgeSendEnd) == 0, "duplex TCP FIN");
    /** 推进本机接收并持续提交反向记录；同步更新已接纳记录数
    @return 本次连接结束回调已到达时返回 true
    */
    waitUntil([&]() {
        host.m_local.poll();
        if (host.m_closed)
        {
            return true;
        }
        for (unsigned step = 0; step < 64; ++step)
        {
            const int32_t result = host.m_local.sendRecord(host.m_peer, reverseRecord);
            if (result == NI_INVALID_STATE || result == NI_LIMIT_EXCEEDED)
            {
                break;
            }
            BridgeRequire(result == NI_OK, "duplex IPC write");
            ++reverse;
        }
        return false;
    }, "duplex IPC closure");
    std::printf("bridge duplex IPC records=%u expected=%u reverse=%u closes=%u\n", host.m_received, count, reverse, host.m_closed);
    BridgeRequire(reverse && host.m_valid && host.m_received == count && host.m_closed == 1, "duplex lost TCP prefix");
    return host.finish() ? 0 : 1;
}

void NetClientBridgeTest::onRawLocalReady(uint64_t peer, int32_t pid)
{
    m_valid = m_valid && !m_peer && pid > 0;
    m_peer = peer;
    m_gatewayPid = pid;
}

bool NetClientBridgeTest::onRawLocalRecord(uint64_t peer, const NetInterfaceTunnelRecord& value)
{
    std::vector<uint8_t> payload;
    const NetInterfaceTunnelRecord expected = record(++m_received, payload, m_compact);
    m_valid = m_valid && !m_closed && peer == m_peer && value.m_kind == expected.m_kind &&
        value.m_product == expected.m_product && value.m_channel == expected.m_channel &&
        value.m_size == expected.m_size && std::memcmp(value.m_data, expected.m_data, value.m_size) == 0;
    return true;
}

void NetClientBridgeTest::onRawLocalClosed(uint64_t peer, int32_t reason)
{
    m_valid = m_valid && peer == m_peer && reason == NI_OK;
    ++m_closed;
}

int NetClientBridgeTest::deadlineContract()
{
    for (uint32_t scenario = 0; scenario < 6; ++scenario)
    {
        uint64_t now = scenario == 5 ? 1000 : 999;
        uint32_t calls = 0;
        uint32_t waits = 0;
        bool timedOut = false;
        /** 读取本场景控制的单调毫秒
        @return 当前场景毫秒
        */
        const auto clock = [&]() { return now; };
        /** 记录操作次数并模拟操作内推进时钟
        @return 前三个场景操作完成，其余未完成
        */
        const auto check = [&]() {
            ++calls;
            if (scenario == 1 || scenario == 3) { now = 1000; }
            if (scenario == 2) { now = 1001; }
            return scenario < 3;
        };
        /** 记录协作等待并把场景时钟推进至截止
        */
        const auto wait = [&]() { ++waits; now = 1000; };
        try
        {
            waitUntilClock(check, clock, wait, UINT64_C(1000), "controlled deadline");
        }
        catch (const std::runtime_error&)
        {
            timedOut = true;
        }
        if (timedOut != (scenario != 0) || calls != (scenario == 5 ? 0U : 1U) ||
            waits != (scenario == 4 ? 1U : 0U))
        {
            return 1;
        }
    }
    return 0;
}


int NetClientBridgeTest::cleanupContract()
{
    // 同一回收内核覆盖系统失败；第一轮不能丢失标识，第二轮确认退出后只释放一次。
    for (uint32_t scenario = 0; scenario < 3; ++scenario)
    {
        uint64_t monitor = 42;
        uint32_t waits = 0, terminated = 0, closed = 0;
        bool exited = false;
        /** 返回可控系统结果，首场景首次等待失败，其余场景终止后仍未退出
        @param [in] timeout 内核选定的等待毫秒，校验由场景返回状态完成
        @return 1 已退出，0 未退出，-1 查询失败
        */
        const auto wait = [&](uint32_t timeout) {
            (void)timeout;
            ++waits;
            return exited ? 1 : scenario == 0 ? -1 : 0;
        };
        /** 模拟终止请求失败或已受理但尚未退出
        @return 仅第三场景受理
        */
        const auto terminate = [&]() { ++terminated; return scenario == 2; };
        /** 记录唯一释放并清零拥有标识
        */
        const auto close = [&]() { ++closed; monitor = 0; };
        if (stopOwnedProcessCalls(monitor, wait, terminate, close) || monitor != 42 ||
            closed != 0 || terminated != (scenario == 0 ? 0U : 1U) || waits != (scenario == 0 ? 1U : 2U))
        {
            return 1;
        }
        exited = true;
        if (!stopOwnedProcessCalls(monitor, wait, terminate, close) || monitor != 0 || closed != 1 ||
            !stopOwnedProcessCalls(monitor, wait, terminate, close) || closed != 1)
        {
            return 1;
        }
    }

    NetClientBridgeTest fixture;
    const std::string token = CSystem::uuid(0);
    BridgeRequire(!token.empty(), "cleanup fixture token");
    const std::string directory = CSystem::joinPath(".", "NetClientBridgeCleanup-" + token);
#ifdef _WIN32
    BridgeRequire(CreateDirectoryW(CStringManager::Utf8ToUnicode(directory).c_str(), nullptr) != FALSE,
        "cleanup fixture directory");
#else
    BridgeRequire(mkdir(directory.c_str(), 0700) == 0, "cleanup fixture directory");
#endif
    fixture.m_directory = directory;
    uint32_t pid = 0;
    BridgeRequire(startManager(CSystem::currentExecutablePathUtf8(), {"--bridge-cleanup-child"},
        pid, fixture.m_monitor), "cleanup fixture child");
#ifdef _WIN32
    HANDLE duplicate = nullptr;
    BridgeRequire(DuplicateHandle(GetCurrentProcess(),
        reinterpret_cast<HANDLE>(static_cast<uintptr_t>(fixture.m_monitor)), GetCurrentProcess(),
        &duplicate, SYNCHRONIZE, FALSE, 0) != FALSE, "cleanup child observation");
    /** 释放独立观察句柄，不控制子进程生命周期
    @param [in] value 本场景拥有的观察句柄
    */
    const auto closeObservation = [](void* value) { CloseHandle(value); };
    std::unique_ptr<void, decltype(closeObservation)> observation(duplicate, closeObservation);
#endif
    const bool result = fixture.finish(20);
#ifdef _WIN32
    const bool exited = WaitForSingleObject(observation.get(), 0) == WAIT_OBJECT_0;
#else
    int status = 0;
    const bool exited = waitpid(static_cast<pid_t>(pid), &status, WNOHANG) < 0 && errno == ECHILD;
#endif
    return !result && exited && fixture.m_monitor == 0 && fixture.m_directory.empty() &&
        !CSystem::DirOrFileExist(directory) && fixture.finish() ? 0 : 1;
}