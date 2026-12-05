#include "NetInterface/NetInterfaceAPI.h"
#include "NetGatewayFixtureServerLease.h"
#include "NetGatewayProcessSystem.h"
#include "CStringManager/CStringManagerAPI.h"
#include <memory>
#include <algorithm>
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <spawn.h>
#include <sys/wait.h>
#include <signal.h>
#ifdef __APPLE__
#include <crt_externs.h>
#else
extern char** environ;
#endif
#endif

std::string NetGatewayProcessSystem::scope()
{
    const std::string value = CSystem::GetEnvironment("NET_GATEWAY_TEST_SCOPE");
    return value.size() == 32 && value.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos ?
        value : std::string();
}

std::string NetGatewayProcessSystem::role(const std::string& name)
{
    const std::string token = scope();
    if (token.empty() || (name != "NetClientManager" && name != "NetServerManager" &&
        name != "NetClientManagerSupervisor"))
    {
        return std::string();
    }
    return "GWT." + token + "." + name;
}

bool NetGatewayProcessSystem::isServerReady(uint32_t pid)
{
    int32_t found = 0;
    return pid != 0 && pid <= INT32_MAX &&
        NetGatewayServerLeaseView::findReady(static_cast<int32_t>(pid), found) == NI_OK &&
        found == static_cast<int32_t>(pid);
}

std::wstring NetGatewayProcessSystem::startupKey()
{
    const std::string token = scope();
    return token.empty() ? std::wstring() :
        L"Software\\Xyls\\NetGatewayTest\\" + CStringManager::Utf8ToUnicode(token);
}

uint32_t NetGatewayProcessSystem::setUserLoginStartup(const std::string& name, const std::string& command)
{
#ifdef _WIN32
    const std::wstring keyName = startupKey();
    const std::wstring value = CStringManager::Utf8ToUnicode(command);
    if (name != "NetClientManager" || keyName.empty() || command.size() > 32768 ||
        command.find('\0') != std::string::npos || (!command.empty() && value.empty())) { return ERROR_INVALID_PARAMETER; }
    HKEY key = nullptr;
    const LONG opened = RegCreateKeyExW(HKEY_CURRENT_USER, keyName.c_str(), 0, nullptr,
        REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, &key, nullptr);
    if (opened != ERROR_SUCCESS)
    {
        return static_cast<uint32_t>(opened);
    }
    const LONG result = command.empty() ? RegDeleteValueW(key, L"NetClientManager") :
        RegSetValueExW(key, L"NetClientManager", 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
            static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    const LONG closed = RegCloseKey(key);
    if (result != ERROR_SUCCESS && !(command.empty() && result == ERROR_FILE_NOT_FOUND))
    {
        return static_cast<uint32_t>(result);
    }
    return static_cast<uint32_t>(closed);
#else
    (void)name;
    (void)command;
    return 1;
#endif
}
bool NetGatewayProcessSystem::cleanupScope(const std::string& token)
{
    if (token.size() != 32 || token.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
    { return false; }
#ifdef _WIN32
    return true;
#else
    std::unique_ptr<DIR, int(*)(DIR*)> directory(opendir("/tmp"), closedir);
    if (!directory) { return false; }
    bool passed = true;
    const std::string prefix = "xyls.GWT." + token + ".";
    const char* roles[] = { "NetClientManager", "NetServerManager", "NetClientManagerSupervisor" };
    for (;;)
    {
        errno = 0;
        dirent* entry = readdir(directory.get());
        if (entry == nullptr) { passed = passed && errno == 0; break; }
        const std::string name(entry->d_name);
        if (name.compare(0, prefix.size(), prefix) != 0) { continue; }
        bool owned = false;
        for (size_t index = 0; index < 3; ++index)
        {
            const std::string base = prefix + roles[index];
            if (name.compare(0, base.size(), base) != 0) { continue; }
            const std::string tail = name.substr(base.size());
            if (tail.compare(0, 7, ".ready.") == 0)
            {
                const std::string pid = tail.substr(7);
                owned = !pid.empty() && pid.size() <= 10 && pid.find_first_not_of("0123456789") == std::string::npos;
            }
            else if (tail.size() > 12 && tail.compare(0, 6, ".test.") == 0 &&
                tail.compare(tail.size() - 6, 6, ".lease") == 0)
            {
                const std::string slot = tail.substr(6, tail.size() - 12);
                owned = slot == token || (!slot.empty() && slot.size() <= 10 &&
                    slot.find_first_not_of("0123456789") == std::string::npos);
            }
            if (owned) { break; }
        }
        if (!owned) { passed = false; continue; }
        const std::string path = "/tmp/" + name;
        const int descriptor = open(path.c_str(), O_RDWR | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
        if (descriptor < 0) { passed = passed && errno == ENOENT; continue; }
        struct stat actual = {}, named = {};
        const bool matched = fstat(descriptor, &actual) == 0 && S_ISREG(actual.st_mode) &&
            actual.st_uid == geteuid() && actual.st_nlink == 1 && flock(descriptor, LOCK_EX | LOCK_NB) == 0 &&
            lstat(path.c_str(), &named) == 0 && named.st_dev == actual.st_dev && named.st_ino == actual.st_ino &&
            named.st_uid == actual.st_uid && named.st_nlink == 1 && S_ISREG(named.st_mode);
        if (!matched || unlink(path.c_str()) != 0) { passed = false; }
        if (close(descriptor) != 0) { passed = false; }
    }
    if (closedir(directory.release()) != 0) { passed = false; }
    return passed;
#endif
}
    
std::string NetGatewayProcessSystem::sharedApplicationDataDirectory()
{
    if (scope().empty()) { return ""; }
    const std::string root = CSystem::GetEnvironment("NET_GATEWAY_TEST_CONTROL_ROOT");
    return root.empty() ? "" : CSystem::canonicalPathUtf8(root, false, true);
}

uint32_t NetGatewayProcessSystem::startChildProcess(const std::string& executable,
    const std::vector<std::string>& arguments, uint32_t& pid, uint64_t& monitor, bool breakaway)
{
    (void)breakaway;
    pid = 0;
    monitor = 0;
    const std::string root = sharedApplicationDataDirectory();
    if (root.empty()) { return 87; }
    std::vector<std::string> routed(arguments);
    bool daemon = false, configured = false;
    for (const std::string& argument : arguments)
    {
        daemon = daemon || argument == "--daemon" || argument == "--bootstrap";
        configured = configured || argument.compare(0, 11, "--protocol=") == 0;
    }
    if (daemon && !configured)
    {
        const std::string supplied = CSystem::GetEnvironment("NET_GATEWAY_TEST_PORT");
        const std::string portText = supplied.empty() ? "1" : supplied;
        uint64_t port = 0;
        if (!CStringManager::parseUnsigned64(portText, port) || port == 0 || port > 65535)
        {
            return 87;
        }
        const std::string protocol = CSystem::GetEnvironment("NET_GATEWAY_TEST_PROTOCOL");
        if (!protocol.empty() && protocol != "2" && protocol != "3") { return 87; }
        routed.push_back(protocol == "2" ? "--protocol=2" : "--protocol=3");
        routed.push_back("--address=127.0.0.1");
        routed.push_back("--port=" + portText);
        if (protocol == "2")
        {
            routed.push_back("--hostname=localhost");
            routed.push_back("--authority=" + CSystem::joinPath(root, "cold-ca.pem"));
            routed.push_back("--certificate=" + CSystem::joinPath(root, "cold-cert.pem"));
            routed.push_back("--private-key=" + CSystem::joinPath(root, "cold-key.pem"));
            routed.push_back("--device-file=" + CSystem::joinPath(root, "cold-device.bin"));
        }
        else
        {
            routed.push_back("--seeds=127.0.0.1:" + portText);
            routed.push_back("--cache-file=" + CSystem::joinPath(root, "default-client.cache"));
        }
    }
#ifdef _WIN32
    return CSystem::startChildProcess(executable, routed, pid, monitor);
#else
    // 只在隔离测试中保留祖先监督管道与进程组；正式CSystem仍关闭非标准描述符。
    if (executable.empty() || executable[0] != '/' || executable.find('\0') != std::string::npos ||
        routed.size() > 64)
    {
        return EINVAL;
    }
    std::vector<char*> command;
    command.push_back(const_cast<char*>(executable.c_str()));
    for (const std::string& argument : routed)
    {
        if (argument.size() > 32760 || argument.find('\0') != std::string::npos)
        {
            return EINVAL;
        }
        command.push_back(const_cast<char*>(argument.c_str()));
    }
    command.push_back(nullptr);
    const std::string ancestry = CSystem::GetEnvironment("NET_GATEWAY_TEST_LIFETIME_FDS");
    std::vector<int> descriptors;
    size_t begin = 0;
    while (begin < ancestry.size())
    {
        const size_t end = ancestry.find(',', begin);
        const std::string item = ancestry.substr(begin, end == std::string::npos ? end : end - begin);
        const size_t first = item.find(':'), second = first == std::string::npos ? first : item.find(':', first + 1);
        uint64_t descriptor = 0, device = 0, inode = 0;
        if (first == std::string::npos || second == std::string::npos || descriptors.size() >= 64 ||
            !CStringManager::parseUnsigned64(item.substr(0, first), descriptor) || descriptor < 3 || descriptor > 4095 ||
            !CStringManager::parseUnsigned64(item.substr(first + 1, second - first - 1), device) ||
            !CStringManager::parseUnsigned64(item.substr(second + 1), inode))
        {
            return EINVAL;
        }
        const int fd = static_cast<int>(descriptor);
        struct stat actual = {};
        const int flags = fcntl(fd, F_GETFL);
        if (flags < 0 || (flags & O_ACCMODE) != O_WRONLY || (flags & O_NONBLOCK) == 0 ||
            fstat(fd, &actual) != 0 || !S_ISFIFO(actual.st_mode) ||
            static_cast<uint64_t>(actual.st_dev) != device || static_cast<uint64_t>(actual.st_ino) != inode ||
            std::find(descriptors.begin(), descriptors.end(), fd) != descriptors.end())
        {
            return EINVAL;
        }
        descriptors.push_back(fd);
        if (end == std::string::npos)
        {
            break;
        }
        begin = end + 1;
        if (begin == ancestry.size())
        {
            return EINVAL;
        }
    }
    // 非Windows进程测试必须有实际外层监督管道；不允许创建不可归属的后台进程。
    if (descriptors.empty())
    {
        return EINVAL;
    }
    std::unique_ptr<NetGatewayFixtureChild> child(new NetGatewayFixtureChild());
    posix_spawn_file_actions_t actions;
    int error = posix_spawn_file_actions_init(&actions);
    if (error != 0)
    {
        return static_cast<uint32_t>(error);
    }
    // 本夹具的父进程由NetTestProcess启动，未列出的描述符均为CLOEXEC。
    // 显式dup2只保留经设备/节点/可写FIFO身份核验的祖先管道，日志仍继承0/1/2。
    for (int fd : descriptors)
    {
        if (error == 0)
        {
            error = posix_spawn_file_actions_adddup2(&actions, fd, fd);
        }
    }
    pid_t created = 0;
    if (error == 0)
    {
#ifdef __APPLE__
        char** environment = *_NSGetEnviron();
#else
        char** environment = environ;
#endif
        error = posix_spawn(&created, executable.c_str(), &actions, nullptr, command.data(), environment);
    }
    posix_spawn_file_actions_destroy(&actions);
    if (error != 0)
    {
        return static_cast<uint32_t>(error);
    }
    child->m_pid = static_cast<int32_t>(created);
    pid = static_cast<uint32_t>(created);
    monitor = reinterpret_cast<uintptr_t>(child.release());
    return 0;
#endif
}

#ifdef _WIN32
int32_t NetGatewayProcessSystem::windowsProcessJobState()
{
    return sharedApplicationDataDirectory().empty() ? -1 : 0;
}
#endif

#ifndef _WIN32
int32_t NetGatewayProcessSystem::pollProcessMonitor(uint64_t monitor, int32_t& exitCode)
{
    const uintptr_t address = static_cast<uintptr_t>(monitor);
    if (address == 0 || static_cast<uint64_t>(address) != monitor)
    {
        return -1;
    }
    NetGatewayFixtureChild* child = reinterpret_cast<NetGatewayFixtureChild*>(address);
    if (child->m_failed)
    {
        return -1;
    }
    if (!child->m_reaped)
    {
        int status = 0;
        pid_t waited = 0;
        do
        {
            waited = waitpid(static_cast<pid_t>(child->m_pid), &status, WNOHANG);
        } while (waited < 0 && errno == EINTR);
        if (waited == 0)
        {
            return 0;
        }
        if (waited != child->m_pid || (!WIFEXITED(status) && !WIFSIGNALED(status)))
        {
            child->m_failed = true;
            return -1;
        }
        child->m_reaped = true;
        child->m_code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    }
    exitCode = child->m_code;
    return 1;
}

void NetGatewayProcessSystem::closeProcessMonitor(uint64_t& monitor)
{
    if (monitor == 0)
    {
        return;
    }
    int32_t code = 0;
    if (pollProcessMonitor(monitor, code) != 1)
    {
        return;
    }
    delete reinterpret_cast<NetGatewayFixtureChild*>(static_cast<uintptr_t>(monitor));
    monitor = 0;
}
#endif