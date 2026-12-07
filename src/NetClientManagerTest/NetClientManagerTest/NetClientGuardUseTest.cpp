#include "NetClientGuardUseTest.h"
#include "../../NetGatewayTest/NetGatewayTest/NetGatewayVerifiedLaunch.h"
#include "NetClientSenderLaunchTest.h"
#ifdef _WIN32
#include "NetClientSupervisorTest.h"
#include "../../NetSender/NetSender/src/NetSenderGatewayRegistry.h"
#endif
#include "../../NetGatewayTest/NetGatewayTest/NetTestTlsCertificateData.h"
#include "NetSender/NetSenderAPI.h"
#include "../../NetGatewayTest/NetGatewayTest/NetSenderControlTest.h"
#include "../../NetGatewayTest/NetGatewayTest/NetGatewayProcessSystem.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <map>
#include <stdexcept>
#include "LibuvTcp/LibuvTcpAPI.h"
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#ifdef __APPLE__
#include <libproc.h>
#endif
#include <unistd.h>
#endif

/** 设置或恢复本测试的环境作用域，只有串行测试入口修改它
@param [in] value 空串删除变量，其余原样设置
@return 系统环境更新成功时true
*/
static bool GuardUseEnvironment(const std::string& value)
{
#ifdef _WIN32
    return _putenv_s("NET_GATEWAY_TEST_SCOPE", value.c_str()) == 0;
#else
    return (value.empty() ? unsetenv("NET_GATEWAY_TEST_SCOPE") :
        setenv("NET_GATEWAY_TEST_SCOPE", value.c_str(), 1)) == 0;
#endif
}

/** 设置实际控制页的测试根目录；只由串行测试owner调用
@param [in] value 测试独占根，空串删除环境项
@return 成功true
*/
static bool GuardUseRoot(const std::string& value)
{
#ifdef _WIN32
    return _putenv_s("NET_GATEWAY_TEST_CONTROL_ROOT", value.c_str()) == 0;
#else
    return (value.empty() ? unsetenv("NET_GATEWAY_TEST_CONTROL_ROOT") :
        setenv("NET_GATEWAY_TEST_CONTROL_ROOT", value.c_str(), 1)) == 0;
#endif
}

/** 严格解析完整十进制身份，拒绝空串、符号和溢出
@param [in] text 原始ASCII数字串
@param [out] value 成功写入完整64位整数，失败保持原值
@return 输入为非零uint64整数时true
*/
static bool GuardUseNumber(const std::string& text, uint64_t& value)
{
    if (text.empty() || text.size() > 20)
    {
        return false;
    }
    uint64_t parsed = 0;
    for (char byte : text)
    {
        if (byte < '0' || byte > '9' ||
            parsed > ((std::numeric_limits<uint64_t>::max)() - (byte - '0')) / 10)
        {
            return false;
        }
        parsed = parsed * 10 + byte - '0';
    }
    if (parsed == 0)
    {
        return false;
    }
    value = parsed;
    return true;
}

/** 解析本命令唯一的完整登记回执，不接受截短行或重复字段
@param [in] output 本次代办的全部输出
@param [out] fields 完整回执中的字段，失败保持原值
@return 恰好一个完整回执且字段不重复时true
*/
static bool GuardUseReceipt(const std::string& output, std::map<std::string, std::string>& fields)
{
    const std::string prefix = "CLIENT_GATEWAY_BOUND ";
    size_t offset = 0;
    bool found = false;
    std::map<std::string, std::string> parsed;
    while (offset < output.size())
    {
        const size_t end = output.find('\n', offset);
        if (end == std::string::npos)
        {
            return false;
        }
        std::string line = output.substr(offset, end - offset);
        if (!line.empty() && line.back() == '\r')
        {
            line.pop_back();
        }
        offset = end + 1;
        if (line.compare(0, prefix.size(), prefix) != 0)
        {
            continue;
        }
        if (found)
        {
            return false;
        }
        found = true;
        size_t field = prefix.size();
        while (field < line.size())
        {
            const size_t space = line.find(' ', field);
            const size_t limit = space == std::string::npos ? line.size() : space;
            const size_t equal = line.find('=', field);
            if (equal == std::string::npos || equal == field || equal >= limit - 1 ||
                !parsed.insert(std::make_pair(line.substr(field, equal - field),
                    line.substr(equal + 1, limit - equal - 1))).second)
            {
                return false;
            }
            field = limit + 1;
        }
    }
    if (!found || parsed.size() != 6)
    {
        return false;
    }
    fields.swap(parsed);
    return true;
}

NetClientGuardUseTicket::NetClientGuardUseTicket() :
m_pid(0),
m_identity(0)
{

}

NetClientGuardUseTest::NetClientGuardUseTest() :
m_previousScope(CSystem::GetEnvironment("NET_GATEWAY_TEST_SCOPE")),
m_previousRoot(CSystem::GetEnvironment("NET_GATEWAY_TEST_CONTROL_ROOT")),
m_environmentChanged(false),
m_expectBusinessB(true),
m_sender(false),
m_guardPid(0),
m_managerPid(0),
m_guardIdentity(0),
m_managerIdentity(0)
{
    std::memset(m_senderOperations, 0, sizeof(m_senderOperations));
}

NetClientGuardUseTest::~NetClientGuardUseTest()
{
    if (!cleanup())
    {
        std::fputs("Guard use fixture cleanup incomplete\n", stderr);
    }
}

bool NetClientGuardUseTest::prepare(bool sender, bool actors)
{
    if (sender && !NetClientSenderLaunchSystem::staticSdk())
    {
        std::fputs("Isolated SDK launch requires the matching static NetSender SDK for this fixture.\n", stderr);
        return false;
    }
    m_sender = sender;
    m_scope = CSystem::uuid(0);
    m_scope.erase(std::remove(m_scope.begin(), m_scope.end(), '-'), m_scope.end());
    if (m_scope.size() != 32 || m_scope.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
    {
        return false;
    }
    const std::string bin = CSystem::GetEnvironment("NET_CLIENT_GUARD_TEST_BIN");
    if (bin.empty())
    {
        std::fputs("NET_CLIENT_GUARD_TEST_BIN must name the isolated fixture directory\n", stderr);
        return false;
    }
    const std::string absoluteBin = CSystem::canonicalPathUtf8(bin, false, true);
    if (absoluteBin.empty())
    {
        return false;
    }
    m_guard = CSystem::joinPath(absoluteBin, "NetClientManagerGuard1.2");
#ifdef _WIN32
    m_guard += ".exe";
#endif
    const std::string directory = CSystem::joinPath(CSystem::canonicalPathUtf8(".", false, true),
        "NetClientGuardUse-" + m_scope);
#ifdef _WIN32
    if (!CreateDirectoryW(CStringManager::Utf8ToUnicode(directory).c_str(), nullptr))
#else
    if (mkdir(directory.c_str(), 0700) != 0)
#endif
    {
        return false;
    }
    m_directory = directory;
    if (!GuardUseEnvironment(m_scope))
    {
        return false;
    }
    m_environmentChanged = true;
    if (!GuardUseRoot(m_directory)) { return false; }
    if (!NetGatewayVerifiedLaunch::verifyClientPair(m_guard, m_directory))
    {
        // 没有隔离自检确认时，绝不继续提交start/stop/destroy。
        std::fputs("Guard use fixture isolation self-check failed\n", stderr);
        return false;
    }
    return !actors || (startBusiness(m_a) && startBusiness(m_b));
}

bool NetClientGuardUseTest::startBusiness(NetClientGuardUseTicket& ticket)
{
    std::unique_ptr<NetTestProcess> process(new NetTestProcess);
    const std::string log = CSystem::joinPath(m_directory,
        CStringManager::Format("business-%u.log", static_cast<unsigned>(m_businesses.size())));
    m_files.push_back(log);
    m_businesses.push_back(std::move(process));
    NetTestProcess& child = *m_businesses.back();
    std::vector<std::string> arguments = {"--guard-use-business", std::to_string(CSystem::currentProcessPid())};
    if (m_sender)
    {
        arguments[0] = "--sender-use-business";
        arguments.push_back(m_directory);
        arguments.push_back(std::to_string(m_businesses.size() - 1));
    }
    if (!child.start(CSystem::currentExecutablePathUtf8(), arguments, log))
    {
        return false;
    }
    ticket.m_pid = child.pid();
    ticket.m_request = CSystem::uuid(0);
    int32_t code = -1;
    return !ticket.m_request.empty() && child.poll(code) == 0 &&
        CSystem::processIdentity(ticket.m_pid, ticket.m_identity) && ticket.m_identity != 0;
}

bool NetClientGuardUseTest::beginCommand(const std::vector<std::string>& options, size_t& index)
{
    std::unique_ptr<NetTestProcess> process(new NetTestProcess);
    const std::string log = CSystem::joinPath(m_directory,
        CStringManager::Format("command-%u.log", static_cast<unsigned>(m_commands.size())));
    m_files.push_back(log);
    m_commands.push_back(std::move(process));
    if (!m_commands.back()->start(m_guard, options, log))
    {
        return false;
    }
    index = m_commands.size() - 1;
    return true;
}

bool NetClientGuardUseTest::completeCommand(size_t index, std::string& output)
{
    if (index >= m_commands.size())
    {
        return false;
    }
    NetTestProcess& child = *m_commands[index];
    int32_t code = -1;
    const bool complete = child.wait(10000, code) == 1;
    const bool read = child.output(output);
    if (!complete || code != 0 || !read)
    {
        std::fprintf(stderr, "Guard command failed: completed=%d code=%d\n%s",
            complete ? 1 : 0, code, output.c_str());
        return false;
    }
    return true;
}

bool NetClientGuardUseTest::command(const std::vector<std::string>& options, std::string& output)
{
    size_t index = 0;
    return beginCommand(options, index) && completeCommand(index, output);
}

std::vector<std::string> NetClientGuardUseTest::attachArguments(const NetClientGuardUseTicket& ticket, bool replace)
{
    const std::string cache = CSystem::joinPath(m_directory, "nodes.cache");
    if (std::find(m_files.begin(), m_files.end(), cache) == m_files.end())
    {
        m_files.push_back(cache);
    }
    std::vector<std::string> arguments = {"--business-pid=" + std::to_string(ticket.m_pid),
        "--business-identity=" + std::to_string(ticket.m_identity), "--request-id=" + ticket.m_request,
        "--protocol=3", "--address=127.0.0.1", "--port=1", "--seeds=127.0.0.1:1",
        "--cache-file=" + cache};
    if (replace)
    {
        arguments.push_back("--replace");
    }
    return arguments;
}

bool NetClientGuardUseTest::attach(NetClientGuardUseTicket& ticket)
{
    std::string output;
    return command(attachArguments(ticket, false), output) && acceptReceipt(ticket, output, false);
}

#ifndef _WIN32
/** 观察指定测试后代的可执行文件、出生身份和进程组；不按观察到的PID发信号。
@param [in] pid 来自本批隔离控制页或回执的进程号
@param [in] birth 与回执配对的操作系统出生身份
@param [in] image 本批夹具可执行文件路径
@return 身份及文件节点均匹配时返回进程组，失败返回负值
*/
static pid_t GuardUseImageGroup(uint32_t pid, uint64_t birth, const std::string& image)
{
    if (pid == 0 || pid > INT32_MAX || !birth || CSystem::processInstanceState(pid, birth) != 1) { return -1; }
    struct stat actual = {}, expected = {};
#ifdef __APPLE__
    char path[PROC_PIDPATHINFO_MAXSIZE] = {};
    if (proc_pidpath(static_cast<int>(pid), path, sizeof(path)) <= 0 || stat(path, &actual) != 0) { return -1; }
#else
    const std::string path = "/proc/" + std::to_string(pid) + "/exe";
    if (stat(path.c_str(), &actual) != 0) { return -1; }
#endif
    if (stat(image.c_str(), &expected) != 0 || expected.st_dev != actual.st_dev || expected.st_ino != actual.st_ino) { return -1; }
    const pid_t group = getpgid(static_cast<pid_t>(pid));
    return CSystem::processInstanceState(pid, birth) == 1 ? group : -1;
}
#endif

bool NetClientGuardUseTest::ownsRuntime()
{
#ifdef _WIN32
    std::string manager = CSystem::joinPath(CSystem::parentDirectoryUtf8(m_guard), "NetClientManager1.2.exe");
    uint32_t guards = 0, managers = 0;
    for (size_t index = 0; index < m_commands.size() + m_businesses.size(); ++index)
    {
        const NetTestProcess* process = index < m_commands.size() ? m_commands[index].get() :
            m_businesses[index - m_commands.size()].get();
        std::vector<uint32_t> owned;
        if (!process->ownedProcesses(m_guard, owned))
        {
            return false;
        }
        guards += static_cast<uint32_t>(std::count(owned.begin(), owned.end(), m_guardPid));
        if (!process->ownedProcesses(manager, owned))
        {
            return false;
        }
        // 不能只统计回执里的PID；同一树中额外创建的Manager也必须使测试失败。
        if (std::find_if(owned.begin(), owned.end(), [&](uint32_t pid) {
            // pid 为本次作业实际列出的Manager；返回true表示不允许的第二实例。
            return pid != m_managerPid;
        }) != owned.end())
        {
            return false;
        }
        managers += static_cast<uint32_t>(owned.size());
    }
    return guards == 1 && managers == 1;
#else
    const std::string manager = CSystem::joinPath(CSystem::parentDirectoryUtf8(m_guard), "NetClientManager1.2");
    const pid_t guardGroup = GuardUseImageGroup(m_guardPid, m_guardIdentity, m_guard);
    const pid_t managerGroup = GuardUseImageGroup(m_managerPid, m_managerIdentity, manager);
    if (guardGroup <= 0 || managerGroup != guardGroup) { return false; }
    for (size_t index = 0; index < m_commands.size() + m_businesses.size(); ++index)
    {
        NetTestProcess* owner = index < m_commands.size() ? m_commands[index].get() :
            m_businesses[index - m_commands.size()].get();
        if (owner->pid() == static_cast<uint32_t>(guardGroup) && owner->waitTree(0) == 0) { return true; }
    }
    return false;
#endif
}

bool NetClientGuardUseTest::acceptReceipt(NetClientGuardUseTicket& ticket, const std::string& output, bool replacement)
{
    std::map<std::string, std::string> fields;
    uint64_t business = 0, identity = 0, guard = 0, manager = 0, launch = 0;
    if (!GuardUseReceipt(output, fields) || !GuardUseNumber(fields["business"], business) ||
        !GuardUseNumber(fields["identity"], identity) || !GuardUseNumber(fields["guard"], guard) ||
        !GuardUseNumber(fields["manager"], manager) || !GuardUseNumber(fields["launch"], launch) || fields["ticket"].empty() ||
        business != ticket.m_pid || identity != ticket.m_identity || guard > INT32_MAX ||
        manager > INT32_MAX || guard == manager || guard == ticket.m_pid || manager == ticket.m_pid)
    {
        return false;
    }
    uint64_t guardIdentity = 0, managerIdentity = 0;
    if (!CSystem::processIdentity(static_cast<uint32_t>(guard), guardIdentity) ||
        !CSystem::processIdentity(static_cast<uint32_t>(manager), managerIdentity))
    {
        return false;
    }
    if (m_guardPid != 0 && !replacement && (guard != m_guardPid || manager != m_managerPid ||
        guardIdentity != m_guardIdentity || managerIdentity != m_managerIdentity))
    {
        return false;
    }
    if (replacement && ((guard == m_guardPid && guardIdentity == m_guardIdentity) ||
        (manager == m_managerPid && managerIdentity == m_managerIdentity) ||
        CSystem::processInstanceState(m_guardPid, m_guardIdentity) != 0 || CSystem::processInstanceState(m_managerPid, m_managerIdentity) != 0))
    {
        return false;
    }
    m_guardPid = static_cast<uint32_t>(guard);
    m_managerPid = static_cast<uint32_t>(manager);
    m_guardIdentity = guardIdentity;
    m_managerIdentity = managerIdentity;
    ticket.m_registration = fields["ticket"];
    return CSystem::processInstanceState(ticket.m_pid, ticket.m_identity) == 1 && ownsRuntime() &&
        CSystem::processInstanceState(m_guardPid, m_guardIdentity) == 1 && CSystem::processInstanceState(m_managerPid, m_managerIdentity) == 1;
}

bool NetClientGuardUseTest::release(const NetClientGuardUseTicket& ticket, bool stop)
{
    std::string output;
    return command({stop ? "--stop" : "--detach", "--business-pid=" + std::to_string(ticket.m_pid),
        "--business-identity=" + std::to_string(ticket.m_identity),
        "--registration=" + ticket.m_registration}, output);
}

bool NetClientGuardUseTest::retained()
{
    const uint64_t until = CSystem::monotonicMilliseconds() + 500;
    do
    {
        if (CSystem::processInstanceState(m_guardPid, m_guardIdentity) != 1 ||
            CSystem::processInstanceState(m_managerPid, m_managerIdentity) != 1 ||
            CSystem::processInstanceState(m_a.m_pid, m_a.m_identity) != 1 || CSystem::processInstanceState(m_b.m_pid, m_b.m_identity) != (m_expectBusinessB ? 1 : 0))
        {
            return false;
        }
        CSystem::Sleep(1);
    } while (CSystem::monotonicMilliseconds() < until);
    return true;
}

bool NetClientGuardUseTest::stopped()
{
    const uint64_t until = CSystem::monotonicMilliseconds() + 10000;
    do
    {
        const int32_t guard = CSystem::processInstanceState(m_guardPid, m_guardIdentity);
        const int32_t manager = CSystem::processInstanceState(m_managerPid, m_managerIdentity);
        if (guard < 0 || manager < 0 || CSystem::processInstanceState(m_a.m_pid, m_a.m_identity) != 1 ||
            CSystem::processInstanceState(m_b.m_pid, m_b.m_identity) != (m_expectBusinessB ? 1 : 0))
        {
            return false;
        }
        if (guard == 0 && manager == 0)
        {
            return CSystem::monotonicMilliseconds() < until;
        }
        CSystem::Sleep(1);
    } while (CSystem::monotonicMilliseconds() < until);
    return false;
}

bool NetClientGuardUseTest::finish()
{
    bool passed = true;
    if (m_sender)
    {
        for (uint32_t actor = 0; actor < m_businesses.size(); ++actor)
        {
            int32_t code = -1;
            const bool normal = senderControl(actor, 99) && m_businesses[actor]->wait(5000, code) == 1 &&
                code == 0 && m_businesses[actor]->waitTree(1000) == 1;
            passed = normal && passed;
        }
    }
    for (const std::unique_ptr<NetTestProcess>& process : m_commands)
    {
        // 正常关闭须涵盖整个客户端树，强制兜底不得替代此判据。
        passed = process->waitTree(1000) == 1 && passed;
    }
    return cleanup() && passed;
}

bool NetClientGuardUseTest::cleanup()
{
    bool passed = true;
    for (const std::unique_ptr<NetTestProcess>& process : m_commands)
    {
        passed = process->terminateTree() && passed;
    }
    for (const std::unique_ptr<NetTestProcess>& process : m_businesses)
    {
        passed = process->terminateTree() && passed;
    }
    if (!passed)
    {
        return false;
    }
    m_commands.clear();
    m_businesses.clear();
    if (!m_scope.empty())
    {
        passed = NetGatewayProcessSystem::cleanupScope(m_scope) && passed;
    }
    for (const std::string& file : m_files)
    {
        passed = (!CSystem::DirOrFileExist(file) || CSystem::deleteFile(file.c_str())) && passed;
    }
    if (passed)
    {
        m_files.clear();
    }
    if (!m_directory.empty() && passed)
    {
        const std::vector<std::string> files = CSystem::findFilePath(m_directory, 3);
        for (const std::string& file : files)
        {
            passed = CSystem::deleteFile(CStringManager::Utf8ToUnicode(file)) && passed;
        }
        std::string boot;
        passed = CSystem::systemBootIdentity(boot) && passed;
        const std::string vendor = CSystem::joinPath(m_directory, "xueyelingshuang");
        const std::string clientRole = CSystem::joinPath(vendor, "NetClientManager");
        const std::string serverRole = CSystem::joinPath(vendor, "NetServerManager");
        // 同一隔离根下的服务端租约也必须在实际子进程退出后删除空目录。
        for (const std::string& directory : {CSystem::joinPath(clientRole, boot), clientRole,
            CSystem::joinPath(serverRole, boot), serverRole, vendor})
        {
            const int32_t exists = CSystem::pathEntryStateUtf8(directory);
            if (exists == 0) { continue; }
#ifdef _WIN32
            passed = exists == 1 && RemoveDirectoryW(CStringManager::Utf8ToUnicode(directory).c_str()) && passed;
#else
            passed = exists == 1 && rmdir(directory.c_str()) == 0 && passed;
#endif
        }
    }
    if (!m_directory.empty() && passed)
    {
#ifdef _WIN32
        passed = RemoveDirectoryW(CStringManager::Utf8ToUnicode(m_directory).c_str()) != FALSE;
#else
        passed = rmdir(m_directory.c_str()) == 0;
#endif
        if (passed)
        {
            m_directory.clear();
        }
    }
    if (m_environmentChanged)
    {
        const bool rootRestored = GuardUseRoot(m_previousRoot);
        const bool restored = GuardUseEnvironment(m_previousScope) && rootRestored;
        m_environmentChanged = !restored;
        passed = restored && passed;
    }
    return passed;
}

int NetClientGuardUseTest::stopThenDetach()
{
    NetClientGuardUseTest fixture;
    bool passed = fixture.prepare() && fixture.attach(fixture.m_a) && fixture.attach(fixture.m_b) &&
        fixture.release(fixture.m_a, true) && fixture.retained() &&
        fixture.release(fixture.m_b, false) && fixture.retained() &&
        fixture.release(fixture.m_a, true) && fixture.retained();
    if (passed)
    {
        fixture.m_a.m_request = CSystem::uuid(0);
        passed = fixture.attach(fixture.m_a) && fixture.release(fixture.m_a, true) && fixture.stopped();
    }
    return fixture.finish() && passed ? 0 : 1;
}

int NetClientGuardUseTest::detachThenStop()
{
    NetClientGuardUseTest fixture;
    const bool passed = fixture.prepare() && fixture.attach(fixture.m_a) && fixture.attach(fixture.m_b) &&
        fixture.release(fixture.m_a, false) && fixture.retained() &&
        fixture.release(fixture.m_b, true) && fixture.stopped();
    return fixture.finish() && passed ? 0 : 1;
}

int NetClientGuardUseTest::bothDetach()
{
    NetClientGuardUseTest fixture;
    bool passed = fixture.prepare() && fixture.attach(fixture.m_a) && fixture.attach(fixture.m_b) &&
        fixture.release(fixture.m_a, false) && fixture.release(fixture.m_b, false) && fixture.retained() &&
        fixture.release(fixture.m_a, true) && fixture.release(fixture.m_b, true) && fixture.retained();
    if (passed)
    {
        fixture.m_a.m_request = CSystem::uuid(0);
        passed = fixture.attach(fixture.m_a) && fixture.release(fixture.m_a, true) && fixture.stopped();
    }
    return fixture.finish() && passed ? 0 : 1;
}

int NetClientGuardUseTest::bothStop()
{
    NetClientGuardUseTest fixture;
    const bool passed = fixture.prepare() && fixture.attach(fixture.m_a) && fixture.attach(fixture.m_b) &&
        fixture.release(fixture.m_a, true) && fixture.retained() &&
        fixture.release(fixture.m_b, true) && fixture.stopped();
    return fixture.finish() && passed ? 0 : 1;
}

int NetClientGuardUseTest::lateRelease()
{
    NetClientGuardUseTest fixture;
    bool passed = fixture.prepare() && fixture.attach(fixture.m_a);
    const NetClientGuardUseTicket old = fixture.m_a;
    passed = passed && fixture.attach(fixture.m_a) && fixture.m_a.m_registration == old.m_registration &&
        fixture.release(fixture.m_a, false) && fixture.retained();
    if (passed)
    {
        fixture.m_a.m_request = CSystem::uuid(0);
        passed = fixture.attach(fixture.m_a) && fixture.m_a.m_registration != old.m_registration &&
            fixture.release(old, true) && fixture.release(old, false) && fixture.retained() &&
            fixture.release(fixture.m_a, true) && fixture.stopped();
    }
    return fixture.finish() && passed ? 0 : 1;
}

int NetClientGuardUseTest::concurrentRegistration()
{
    NetClientGuardUseTest fixture;
    bool passed = fixture.prepare();
    NetClientGuardUseTicket tickets[4] = {fixture.m_a, fixture.m_b, fixture.m_a, fixture.m_b};
    tickets[2].m_request = CSystem::uuid(0);
    tickets[3].m_request = CSystem::uuid(0);
    size_t commands[4] = {};
    for (size_t i = 0; passed && i != 4; ++i)
    {
        passed = fixture.beginCommand(fixture.attachArguments(tickets[i], false), commands[i]);
    }
    for (size_t i = 0; passed && i != 4; ++i)
    {
        std::string output;
        passed = fixture.completeCommand(commands[i], output) && fixture.acceptReceipt(tickets[i], output, false);
    }
    passed = passed && tickets[0].m_registration == tickets[2].m_registration &&
        tickets[1].m_registration == tickets[3].m_registration &&
        tickets[0].m_registration != tickets[1].m_registration &&
        fixture.release(tickets[0], true) && fixture.retained() &&
        fixture.release(tickets[2], true) && fixture.retained() &&
        fixture.release(tickets[1], true) && fixture.stopped();
    return fixture.finish() && passed ? 0 : 1;
}

int NetClientGuardUseTest::businessExit()
{
    NetClientGuardUseTest fixture;
    bool passed = fixture.prepare() && fixture.attach(fixture.m_a) && fixture.attach(fixture.m_b) &&
        fixture.release(fixture.m_a, true) && fixture.retained();
    if (passed)
    {
        // 仅让本批直接创建的B异常退出；不得把进程消失当作stop命令。
        passed = fixture.m_businesses[1]->terminate();
        fixture.m_expectBusinessB = false;
        passed = passed && fixture.retained();
    }
    if (passed)
    {
        fixture.m_a.m_request = CSystem::uuid(0);
        passed = fixture.attach(fixture.m_a) && fixture.retained() &&
            fixture.release(fixture.m_a, true) && fixture.stopped();
    }
    return fixture.finish() && passed ? 0 : 1;
}

int NetClientGuardUseTest::replacementBindings()
{
    NetClientGuardUseTest fixture;
    bool passed = fixture.prepare() && fixture.attach(fixture.m_a) && fixture.attach(fixture.m_b);
    const std::string registration = fixture.m_a.m_registration;
    if (passed)
    {
        fixture.m_a.m_request = CSystem::uuid(0);
        std::string output;
        passed = fixture.command(fixture.attachArguments(fixture.m_a, true), output) &&
            fixture.acceptReceipt(fixture.m_a, output, true) && fixture.m_a.m_registration == registration &&
            fixture.release(fixture.m_a, true) && fixture.retained() &&
            fixture.release(fixture.m_b, true) && fixture.stopped();
    }
    return fixture.finish() && passed ? 0 : 1;
}


int NetClientGuardUseTest::concurrentReplacement()
{
    NetClientGuardUseTest fixture;
    bool passed = fixture.prepare() && fixture.attach(fixture.m_a) && fixture.attach(fixture.m_b);
    const std::string registration = fixture.m_a.m_registration;
    NetClientGuardUseTicket tickets[3] = {fixture.m_a, fixture.m_a, fixture.m_a};
    size_t commands[3] = {};
    std::string receipts[3];
    uint64_t guards[3] = {}, managers[3] = {}, launches[3] = {};
    for (size_t i = 0; passed && i != 3; ++i)
    {
        tickets[i].m_request = CSystem::uuid(0);
        passed = fixture.beginCommand(fixture.attachArguments(tickets[i], true), commands[i]);
    }
    for (size_t i = 0; i != 3 && commands[i] != 0; ++i)
    {
        // 先收齐所有命令；较早完成的实例允许已被后一个覆盖，不能强求仍然存活。
        const bool complete = fixture.completeCommand(commands[i], receipts[i]);
        std::map<std::string, std::string> fields;
        uint64_t business = 0, identity = 0;
        const bool valid = complete && GuardUseReceipt(receipts[i], fields) &&
            GuardUseNumber(fields["business"], business) && GuardUseNumber(fields["identity"], identity) &&
            GuardUseNumber(fields["guard"], guards[i]) && GuardUseNumber(fields["manager"], managers[i]) &&
            GuardUseNumber(fields["launch"], launches[i]) &&
            business == tickets[i].m_pid && identity == tickets[i].m_identity &&
            fields["ticket"] == registration && guards[i] <= INT32_MAX && managers[i] <= INT32_MAX &&
            guards[i] != managers[i];
        std::printf("cover command=%u complete=%u valid=%u guard=%llu manager=%llu\n",
            static_cast<unsigned>(i), complete ? 1u : 0u, valid ? 1u : 0u,
            static_cast<unsigned long long>(guards[i]), static_cast<unsigned long long>(managers[i]));
        passed = valid && passed;
    }
    for (size_t i = 0; passed && i != 3; ++i)
    {
        for (size_t j = 0; j != i; ++j)
        {
            // 单调子代号区分真正的三次启动，不能把OS合法复用PID误判为重复回执。
            passed = launches[i] != launches[j] && passed;
        }
    }
    if (passed)
    {
        // 当前完整控制快照必须只对应一份启动回执；随后核对真实进程身份及唯一实际实例。
        NetSenderGatewaySupervisor observer;
        NetSenderGatewayRuntime runtime = {};
        passed = observer.open(false) == NI_OK && observer.query(runtime) == NI_OK && runtime.m_phase == 2;
        size_t alive = 0, last = 0;
        for (size_t i = 0; i != 3; ++i)
        {
            if (runtime.m_launch == launches[i] && runtime.m_guardPid == guards[i] &&
                runtime.m_managerPid == managers[i])
            {
                ++alive;
                last = i;
            }
        }
        passed = passed && alive == 1 && fixture.acceptReceipt(fixture.m_a, receipts[last], true) &&
            fixture.m_a.m_registration == registration && fixture.retained() &&
            fixture.release(fixture.m_a, true) && fixture.retained() &&
            fixture.release(fixture.m_b, true) && fixture.stopped();
    }
    return fixture.finish() && passed ? 0 : 1;
}

int NetClientGuardUseTest::destroyInUse()
{
    NetClientGuardUseTest fixture;
    std::string output;
    bool passed = fixture.prepare() && fixture.attach(fixture.m_a) && fixture.attach(fixture.m_b);
    size_t first = 0, second = 0;
    passed = passed && fixture.beginCommand({"--destroy"}, first) && fixture.beginCommand({"--destroy"}, second) &&
        fixture.completeCommand(first, output) && fixture.completeCommand(second, output) &&
        fixture.stopped() && fixture.command({"--destroy"}, output) && fixture.stopped();
    return fixture.finish() && passed ? 0 : 1;
}

int NetClientGuardUseTest::business(uint32_t parent)
{
    uint64_t identity = 0;
    if (parent == 0 || !CSystem::processIdentity(parent, identity))
    {
        return 2;
    }
    const uint64_t until = CSystem::monotonicMilliseconds() + 120000;
    while (CSystem::monotonicMilliseconds() < until)
    {
        if (CSystem::processInstanceState(parent, identity) == 0)
        {
            return 0;
        }
        CSystem::Sleep(10);
    }
    return 1;
}

/** 排他发布测试请求或结果；失败不以已有文件假冒本次写入
@param [in] path 本次独占目录中的尚不存在文件
@param [in] text 完整UTF8内容，含结尾换行
@return 创建、完整写入及关闭均成功时true
*/
static bool GuardUseWrite(const std::string& path, const std::string& text)
{
    intptr_t handle = CSystem::openFileHandle(path.c_str(), 2);
    if (handle == -1)
    {
        return false;
    }
    const bool written = CSystem::writeFileHandle(handle, 0,
        reinterpret_cast<const uint8_t*>(text.data()), static_cast<uint32_t>(text.size()));
    const bool closed = CSystem::closeFileHandle(&handle);
    return written && closed;
}

bool NetClientGuardUseTest::senderControl(uint32_t actor, int32_t action, NetClientGuardColdUpstream* upstream)
{
    if (!m_sender || actor >= m_businesses.size() || actor >= 2 || m_senderOperations[actor] >= 64)
    {
        return false;
    }
    const uint32_t sequence = ++m_senderOperations[actor];
    const std::string stem = CSystem::joinPath(m_directory,
        CStringManager::Format("sender-%u-%u", actor, sequence));
    m_files.push_back(stem + ".request");
    m_files.push_back(stem + ".result");
    if (!GuardUseWrite(stem + ".request", CStringManager::Format("%d\n", action)))
    {
        return false;
    }
    const NetClientGuardUseTicket& ticket = actor == 0 ? m_a : m_b;
    const std::string expected = CStringManager::Format("SDK_RESULT %u %u %s 0\n",
        sequence, ticket.m_pid, std::to_string(ticket.m_identity).c_str());
    const uint64_t until = CSystem::monotonicMilliseconds() + 10000;
    do
    {
        if (upstream != nullptr) { upstream->poll(); }
        std::vector<uint8_t> bytes;
        if (CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(stem + ".result"), 512, bytes))
        {
            const std::string text(bytes.begin(), bytes.end());
            if (!text.empty() && text.back() == '\n')
            {
                if (text != expected)
                {
                    std::fprintf(stderr, "SDK business command failed: %s", text.c_str());
                }
                return text == expected && CSystem::monotonicMilliseconds() < until;
            }
        }
        int32_t code = -1;
        if (m_businesses[actor]->poll(code) != 0)
        {
            return false;
        }
        CSystem::Sleep(1);
    } while (CSystem::monotonicMilliseconds() < until);
    return false;
}

bool NetClientGuardUseTest::observeSenderRuntime()
{
    NetSenderGatewaySupervisor control;
    if (control.open(false) != NI_OK) { return false; }
#ifdef _WIN32
    const std::string manager = CSystem::joinPath(CSystem::parentDirectoryUtf8(m_guard), "NetClientManager1.2.exe");
#endif
    const uint64_t begin = CSystem::monotonicMilliseconds();
    while (CSystem::monotonicMilliseconds() - begin < 10000)
    {
        NetSenderGatewayRuntime runtime = {};
        if (control.query(runtime) != NI_OK) { return false; }
#ifdef _WIN32
        std::vector<uint32_t> guards, managers;
        for (const std::unique_ptr<NetTestProcess>& business : m_businesses)
        {
            std::vector<uint32_t> owned;
            if (!business->ownedProcesses(m_guard, owned)) { return false; }
            guards.insert(guards.end(), owned.begin(), owned.end());
            if (!business->ownedProcesses(manager, owned)) { return false; }
            managers.insert(managers.end(), owned.begin(), owned.end());
        }
        // 两个Guard候选可以短暂竞争；任何时刻出现两个真实Manager都必须失败。
        if (managers.size() > 1) { return false; }
        const bool identities = guards.size() == 1 && managers.size() == 1 && guards[0] != managers[0] &&
            runtime.m_guardPid == guards[0] && runtime.m_managerPid == managers[0];
#else
        const bool identities = runtime.m_guardPid && runtime.m_managerPid && runtime.m_guardPid != runtime.m_managerPid;
#endif
        if (identities && runtime.m_phase == 2 && (runtime.m_flags & 4) != 0)
        {
            m_guardPid = runtime.m_guardPid; m_managerPid = runtime.m_managerPid;
            return CSystem::processIdentity(m_guardPid, m_guardIdentity) &&
                CSystem::processIdentity(m_managerPid, m_managerIdentity) &&
                m_guardIdentity == runtime.m_guardBirth && m_managerIdentity == runtime.m_managerBirth && ownsRuntime();
        }
        CSystem::Sleep(1);
    }
    return false;
}

bool NetClientGuardUseTest::checkManualLifecycle()
{
    std::string started, present;
    NetSenderGatewaySupervisor observer;
    NetSenderGatewayRuntime runtime = {};
    bool passed = command({}, started) &&
        observer.open(false) == NI_OK && observer.query(runtime) == NI_OK &&
        runtime.m_phase == 2 && (runtime.m_flags & 4) != 0 && runtime.m_launch != 0;
    m_guardPid = runtime.m_guardPid;
    m_managerPid = runtime.m_managerPid;
    m_guardIdentity = runtime.m_guardBirth;
    m_managerIdentity = runtime.m_managerBirth;
    const std::string ids = " guard=" + std::to_string(runtime.m_guardPid) +
        " manager=" + std::to_string(runtime.m_managerPid);
    const std::string first = "CLIENT_GATEWAY_STARTED" + ids + " launch=" + std::to_string(runtime.m_launch);
    const std::string again = "CLIENT_GATEWAY_PRESENT" + ids + " phase=2";
    passed = passed && (started == first + "\n" || started == first + "\r\n") &&
        ownsRuntime() && command({}, present) &&
        (present == again + "\n" || present == again + "\r\n");
    uint64_t a = 0, b = 0, current = 0;
    passed = passed && senderControl(0, NET_SENDER_GATEWAY_START) &&
        senderControl(1, NET_SENDER_GATEWAY_START) &&
        observer.ticket(m_a.m_pid, m_a.m_identity, a) == NI_OK && a != 0 &&
        observer.ticket(m_b.m_pid, m_b.m_identity, b) == NI_OK && b != 0 &&
        senderControl(0, NET_SENDER_GATEWAY_STOP) &&
        observer.ticket(m_a.m_pid, m_a.m_identity, current) == NI_NOT_FOUND &&
        observer.ticket(m_b.m_pid, m_b.m_identity, current) == NI_OK && current == b &&
        retained() && senderControl(1, NET_SENDER_GATEWAY_DETACH) &&
        observer.ticket(m_b.m_pid, m_b.m_identity, current) == NI_NOT_FOUND &&
        retained() && ownsRuntime();
    passed = passed && senderControl(0, NET_SENDER_GATEWAY_START) &&
        observer.ticket(m_a.m_pid, m_a.m_identity, current) == NI_OK && current != a &&
        ownsRuntime() && senderControl(0, NET_SENDER_GATEWAY_STOP) && stopped();
    // 手工启动的整棵树退出后，业务 B 单独通过 SDK 冷启动，再测试最后一个业务先解绑的顺序。
    const uint64_t firstLaunch = runtime.m_launch;
    passed = passed && senderControl(1, NET_SENDER_GATEWAY_START) && observeSenderRuntime() &&
        observer.query(runtime) == NI_OK && runtime.m_launch > firstLaunch &&
        senderControl(1, NET_SENDER_GATEWAY_DETACH) &&
        observer.ticket(m_b.m_pid, m_b.m_identity, current) == NI_NOT_FOUND && retained() &&
        senderControl(0, NET_SENDER_GATEWAY_START) && ownsRuntime() &&
        senderControl(0, NET_SENDER_GATEWAY_STOP) && stopped();
    return passed;
}

#ifdef _WIN32
int NetClientGuardUseTest::externalSnapshotRestart()
{
    NetClientGuardUseTest fixture;
    std::string boot;
    bool passed = fixture.prepare(true) && CSystem::systemBootIdentity(boot);
    const std::string dir = CSystem::joinPath(fixture.m_directory, "xueyelingshuang/NetClientManager/" + boot);
    std::vector<uint64_t> words;
    NetSenderGatewayRegistry writer;
    NetSenderGatewayRegistryState idle;
    std::vector<uint8_t> saved;
    uint64_t expected = 0, head = 0;
    const std::string previous = CSystem::joinPath(dir, "snapshot-63.bin");
    passed = passed && CSystem::createDirectoriesUtf8(dir) && writer.open(dir) &&
        CSystem::openSharedAtomicFile(CSystem::joinPath(dir, "coordinator.bin"), 2, words, false) &&
        CSystem::compareExchangeSharedAtomicFile(words, 0, expected, 62) == 1 &&
        writer.publish(0, idle, head) == 1 && head == 63;
    expected = 63;
    passed = passed && CSystem::compareExchangeSharedAtomicFile(words, 0, expected, 77) == 1;
    NetClientSupervisorTestSystem::m_failNextSnapshotFlush = true;
    passed = passed && writer.publish(63, idle, head) == 1 && head == 78 &&
        !NetClientSupervisorTestSystem::m_failNextSnapshotFlush &&
        CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(previous), 1024, saved);
    NetClientSupervisorTestSystem::m_failNextSnapshotFlush = false;
    // 写者全部关闭前，仅在独占夹具中还原重启读到的两个字。业务进程尚未提交任何命令。
    expected = 78;
    passed = passed && CSystem::compareExchangeSharedAtomicFile(words, 0, expected, 63) == 1;
    expected = 78;
    passed = passed && CSystem::compareExchangeSharedAtomicFile(words, 1, expected, 63) == 1;
    const bool closed = CSystem::closeSharedAtomicFile(words);
    passed = writer.close() && closed && passed;
    // 复现旧现场：缺少63时，外部命令报错，不能采信未被指向的78或遗留任何进程。
    size_t command = 0;
    int32_t code = -1;
    std::string output;
    passed = passed && CSystem::deleteFile(CStringManager::Utf8ToUnicode(previous)) &&
        fixture.beginCommand({}, command) && fixture.m_commands[command]->wait(5000, code) == 1 && code == 1 &&
        fixture.m_commands[command]->output(output) && output.find("CLIENT_GATEWAY_STARTED") == std::string::npos &&
        output.find("CLIENT_GATEWAY_PRESENT") == std::string::npos && fixture.m_commands[command]->waitTree(1000) == 1;
    // 恢复新实现保留的63正文，父业务从同一目录启动，期间不替换控制页。
    if (passed)
    {
        intptr_t file = CSystem::openFileHandle(previous.c_str(), 2);
        passed = file != -1 && CSystem::writeFileHandle(file, 0, saved.data(), static_cast<uint32_t>(saved.size()));
        passed = CSystem::closeFileHandle(&file) && passed;
    }
    // 占住回退后即将分配的64，要求启动跳过遗留候选，不伪报启动失败。
    if (passed)
    {
        intptr_t orphan = CSystem::openFileHandle(CSystem::joinPath(dir, "snapshot-64.bin").c_str(), 2);
        passed = orphan != -1 && CSystem::closeFileHandle(&orphan);
    }
    passed = passed && fixture.checkManualLifecycle();
    return fixture.finish() && passed ? 0 : 1;
}
#endif

int NetClientGuardUseTest::externalManualLifecycle()
{
    NetClientGuardUseTest fixture;
    const bool passed = fixture.prepare(true) && fixture.checkManualLifecycle();
    return fixture.finish() && passed ? 0 : 1;
}

int NetClientGuardUseTest::senderLifecycle(bool detachFirst)
{
    NetClientGuardUseTest fixture;
    bool passed = fixture.prepare(true) && fixture.senderControl(0, 0) &&
        fixture.senderControl(1, 0) && fixture.observeSenderRuntime() && fixture.retained();
    passed = passed && fixture.senderControl(0, detachFirst ? 3 : 2) && fixture.retained() &&
        fixture.senderControl(1, detachFirst ? 2 : 3);
    if (passed && !detachFirst)
    {
        // A非最后stop的意图不能在B.detach后继续生效；只显式destroy才关闭。
        passed = fixture.retained() && fixture.senderControl(0, 4);
    }
    passed = passed && fixture.stopped();
    return fixture.finish() && passed ? 0 : 1;
}

int NetClientGuardUseTest::senderBusiness(uint32_t parent, const std::string& directory, uint32_t actor)
{
    uint64_t parentIdentity = 0, identity = 0;
    const uint32_t pid = CSystem::currentProcessPid();
    if (actor > 1 || parent == 0 || directory.empty() || NetGatewayProcessSystem::scope().empty() ||
        !CSystem::processIdentity(parent, parentIdentity) || !CSystem::processIdentity(pid, identity))
    {
        return 2;
    }
    const uint64_t until = CSystem::monotonicMilliseconds() + 120000;
    NetClientGuardSenderConnection connection;
    uint32_t sequence = 1;
    while (sequence <= 64 && CSystem::monotonicMilliseconds() < until && CSystem::processInstanceState(parent, parentIdentity) == 1)
    {
        if (!connection.onlyClientPoll() && NetSenderControlTest::progress(NetSender::instance(), 0) < NI_OK)
        {
            return 1;
        }
        connection.poll();
        const std::string stem = CSystem::joinPath(directory,
            CStringManager::Format("sender-%u-%u", actor, sequence));
        std::vector<uint8_t> bytes;
        if (!CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(stem + ".request"), 16, bytes) ||
            bytes.empty() || bytes.back() != '\n')
        {
            CSystem::Sleep(1);
            continue;
        }
        const std::string operation(bytes.begin(), bytes.end());
        int32_t action = -1;
        for (int32_t candidate = 0; candidate != 44; ++candidate)
        {
            if (operation == CStringManager::Format("%d\n", candidate))
            {
                action = candidate;
                break;
            }
        }
        const bool exit = operation == "99\n";
        const int32_t result = exit ? connection.shutdown() : action < 0 ? NI_INVALID_ARGUMENT :
            (action < 5 ? NetSenderControlTest::invoke(NetSender::instance(), action, 0) : connection.execute(action));
        const std::string output = CStringManager::Format("SDK_RESULT %u %u %s %d\n",
            sequence, pid, std::to_string(identity).c_str(), result);
        if (!GuardUseWrite(stem + ".result", output))
        {
            return 1;
        }
        if (exit)
        {
            return result == NI_OK ? 0 : 1;
        }
        ++sequence;
    }
    return 1;
}

NetClientGuardSenderConnection::NetClientGuardSenderConnection() :
m_client(nullptr), m_generation(0), m_ready(0), m_closed(0), m_reason(NI_OK), m_failed(false), m_success(false), m_request(0), m_results(0), m_body(), m_limited(false)
{
}

NetClientGuardSenderConnection::~NetClientGuardSenderConnection()
{
    if (m_client) { (void)shutdown(); }
}

int32_t NetClientGuardSenderConnection::shutdown()
{
    NetSender& api = NetSender::instance();
    const uint64_t until = CSystem::monotonicMilliseconds() + 5000;
    if (m_client)
    {
        api.closeGateway(m_client, NI_CANCELLED);
        int32_t state = NI_READY;
        while ((state = api.pollGateway(m_client)) == NI_READY && CSystem::monotonicMilliseconds() < until) { CSystem::Sleep(1); }
        if (state != NI_OK) { return NI_INVALID_STATE; }
        const int32_t released = api.destroyClient(m_client);
        if (released != NI_OK || m_client) { return NI_INVALID_STATE; }
    }
    int32_t state = NI_READY;
    while ((state = api.pollGatewayControl()) == NI_READY && CSystem::monotonicMilliseconds() < until) { CSystem::Sleep(1); }
    return state == NI_READY ? NI_INVALID_STATE : state;
}

bool NetClientGuardSenderConnection::onlyClientPoll() const
{
    return m_success && m_closed == 0;
}

void NetClientGuardSenderConnection::poll()
{
    NetSender& api = NetSender::instance();
    if (m_client != nullptr && api.pollGateway(m_client) < NI_OK) { m_failed = true; }
    if (m_success && m_ready == 1 && m_closed == 0 && m_request == 0 && !m_failed)
    {
        if (api.beginRequest(m_client, 1, 0x7345, 5000, m_request) != NI_OK ||
            api.postRequest(m_client, m_request, m_body.data(), static_cast<uint32_t>(m_body.size())) != NI_OK)
        {
            m_failed = true;
        }
    }
}

int32_t NetClientGuardSenderConnection::execute(int32_t action)
{
    NetSender& api = NetSender::instance();
    if (m_failed) { return NI_PROTOCOL_ERROR; }
    if (action == 30) { return rawShutdown(); }
    if (action == 42 || action == 43)
    {
        const uint64_t until = CSystem::monotonicMilliseconds() + 8000;
        while (!m_failed && CSystem::monotonicMilliseconds() < until &&
            (action == 42 ? m_results == 0 : m_closed == 0))
        {
            poll();
            CSystem::Sleep(1);
        }
        return !m_failed && m_success && m_ready == 1 && m_results == 1 &&
            (action == 42 ? m_closed == 0 : m_closed == 1 && m_reason == NI_CANCELLED) ? NI_OK : NI_INVALID_STATE;
    }
    if (action == 20)
    {
        std::printf("SDK_WAIT generation=%s ready=%u closed=%u reason=%d\n",
            std::to_string(m_generation).c_str(), m_ready, m_closed, m_reason);
        std::fflush(stdout);
        return m_generation != 0 && m_ready == 0 && m_closed == 0 ? NI_OK : NI_INVALID_STATE;
    }
    if (action == 22 || action == 23)
    {
        const int32_t reason = action == 22 ? NI_CANCELLED : NI_TIMEOUT;
        return m_generation != 0 && m_ready == 0 && m_closed == 1 && m_reason == reason ? NI_OK : NI_INVALID_STATE;
    }
    if (action == 24)
    {
        if (m_client == nullptr) { return NI_INVALID_STATE; }
        api.closeGateway(m_client, NI_CANCELLED);
        api.closeGateway(m_client, NI_TIMEOUT);
        return NI_OK;
    }
    if (action != 10 && action != 11 && action != 15 && action != 16 && action != 40 && action != 41) { return NI_INVALID_ARGUMENT; }
    if (m_client != nullptr) { return NI_INVALID_STATE; }
    const bool service = action == 11 || action == 16 || action == 41;
    const bool limited = action == 15 || action == 16;
    m_success = action == 40 || action == 41;
    if (m_success)
    {
        m_body.resize(1024);
        for (uint32_t i = 0; i < m_body.size(); ++i) { m_body[i] = static_cast<uint8_t>(i * 17 + 29); }
    }
    m_limited = limited;
    NetSenderDesktopConfig config;
    // 只有短期限场景收紧实际逻辑恢复总预算，避免每次物理失败延长等待。
    config.m_context = &m_limited;
    config.m_configure = [](void* context, NetClientSession& session, NetSenderDispatch&, NetSenderLocalInbox&) -> int32_t {
        return session.configureRecovery(*static_cast<bool*>(context) ? 1000 : 10000, 10, 100);
    };
    int32_t result = api.backend().createClient(m_client, config);
    if (result != NI_OK) { return result; }
    result = api.prepareGateway(m_client);
    if (result != NI_OK) { return result; }
    static const uint8_t ca[] = TEST_CA_CRT_RSA_SHA256_PEM;
    NetSenderGatewayOptions options = {};
    options.m_network.structSize = sizeof(NetWorkClientOptions);
    options.m_network.version = 1;
    options.m_network.platform = 1;
    options.m_network.capabilities = 3;
    options.m_network.maxRequests = 4;
    options.m_network.maxChunk = 4096;
    options.m_network.handshakeTimeoutMs = m_success ? 5000 : 1000;
    options.m_network.device[0] = 1;
    options.m_network.tls.authority = ca;
    options.m_network.tls.authoritySize = sizeof(ca);
    options.m_network.tls.hostname = "localhost";
    options.m_network.tls.handshakeTimeoutMs = limited ? 1000 : 10000;
    const uint64_t began = CSystem::monotonicMilliseconds();
    result = service ? api.connectServiceGateway(m_client, m_success ? 1 : 7, options, this) : api.connectGateway(m_client, options, this);
    const uint64_t elapsed = CSystem::monotonicMilliseconds() - began;
    if (result != NI_OK) { return result; }
    m_generation = api.gatewayGeneration(m_client);
    std::printf("SDK_CONNECT accepted service=%d generation=%s elapsed_ms=%s ready=%u closed=%u\n",
        service ? 1 : 0, std::to_string(m_generation).c_str(), std::to_string(elapsed).c_str(), m_ready, m_closed);
    return m_generation != 0 && !m_ready && !m_closed && elapsed < 800 ? NI_OK : NI_INVALID_STATE;
}

void NetClientGuardSenderConnection::onSessionReady(uint64_t generation, uint32_t requests, uint32_t chunk)
{
    ++m_ready;
    if (generation != m_generation || m_closed != 0 || m_ready != 1 || requests == 0 || chunk == 0) { m_failed = true; }
}

void NetClientGuardSenderConnection::onSessionResult(uint64_t generation, uint64_t request, uint32_t product,
    uint32_t type, uint32_t status, const uint8_t* bytes, uint32_t size)
{
    if (!m_success || generation != m_generation || request != m_request || product != 1 || type != 0x7345 ||
        status != NI_RPC_SUCCESS || size != m_body.size() || bytes == nullptr ||
        std::memcmp(bytes, m_body.data(), size) != 0 || m_results != 0 || m_closed != 0)
    {
        m_failed = true;
        return;
    }
    ++m_results;
    std::printf("SDK_COLD_RPC bytes=%u generation=%s request=%s count=%u\n", size,
        std::to_string(generation).c_str(), std::to_string(request).c_str(), m_results);
}

bool NetClientGuardSenderConnection::onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame)
{
    (void)generation; (void)frame; m_failed = true; return true;
}

void NetClientGuardSenderConnection::onSessionClosed(uint64_t generation, int32_t reason, int32_t detail)
{
    (void)detail;
    ++m_closed; m_reason = reason;
    if (generation != m_generation || m_closed != 1) { m_failed = true; }
    std::printf("SDK_CONNECT closed generation=%s reason=%d count=%u ready=%u\n",
        std::to_string(generation).c_str(), reason, m_closed, m_ready);
}

/** 删除本批创建的普通屏障文件，不枚举或删除其他目录
@param [in] path 本批固定路径
@return 删除成功为true
*/
static bool GuardUseRemoveBarrier(const std::string& path)
{
#ifdef _WIN32
    return DeleteFileW(CStringManager::Utf8ToUnicode(path).c_str()) != FALSE;
#else
    return std::remove(path.c_str()) == 0;
#endif
}

int NetClientGuardUseTest::senderWaiting(bool service, uint32_t mode)
{
    NetClientGuardUseTest fixture;
    bool passed = mode <= 3 && fixture.prepare(true);
    const std::string barrier = CSystem::joinPath(fixture.m_directory, "hold-started");
    fixture.m_files.push_back(barrier);
    passed = passed && GuardUseWrite(barrier, "hold\n");
    const int32_t connect = mode == 3 ? 30 : mode == 1 ? (service ? 16 : 15) : (service ? 11 : 10);
    passed = passed && fixture.senderControl(0, connect) && (mode == 3 || fixture.senderControl(0, 20));
    std::unique_ptr<NetSenderGatewaySupervisor> control(new NetSenderGatewaySupervisor);
    passed = passed && control->open(false) == NI_OK;
    bool observed = false;
    const uint64_t startupLimit = CSystem::monotonicMilliseconds() + 5000;
    while (passed && !observed && CSystem::monotonicMilliseconds() < startupLimit)
    {
        NetSenderGatewayRuntime runtime = {};
        passed = control->query(runtime) == NI_OK;
        if (passed && runtime.m_phase == 1 && runtime.m_managerPid != 0 && (runtime.m_flags & 4) == 0)
        {
            fixture.m_guardPid = runtime.m_guardPid; fixture.m_guardIdentity = runtime.m_guardBirth;
            fixture.m_managerPid = runtime.m_managerPid; fixture.m_managerIdentity = runtime.m_managerBirth;
            observed = fixture.ownsRuntime();
        }
        if (!observed) { CSystem::Sleep(1); }
    }
    passed = passed && observed;
    control.reset();
    if (passed && mode == 0) { passed = fixture.senderControl(0, 24); }
    if (passed && mode == 2) { passed = fixture.senderControl(1, 4); }
    const uint64_t wait = CSystem::monotonicMilliseconds() + (mode == 1 ? 1300 : 80);
    while (CSystem::monotonicMilliseconds() < wait) { CSystem::Sleep(1); }
    passed = passed && (mode == 3 || fixture.senderControl(0, mode == 1 ? 23 : 22));
    // 即使前面的断言失败也释放自有屏障，使真实Manager能走其授权拒绝或优雅退出路径。
    passed = GuardUseRemoveBarrier(barrier) && passed;
    if (passed && mode == 2) { passed = fixture.stopped(); }
    passed = passed && fixture.senderControl(1, 0) && fixture.observeSenderRuntime() &&
        (mode == 3 || fixture.senderControl(0, mode == 1 ? 23 : 22)) && fixture.senderControl(1, 4) && fixture.stopped();
    if (!passed)
    {
        for (const std::string& file : fixture.m_files)
        {
            if (file.size() > 4 && file.substr(file.size() - 4) == ".log")
            {
                std::vector<uint8_t> bytes;
                if (CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(file), 65536, bytes))
                {
                    std::fprintf(stderr, "SDK_WAIT diagnostic %s\n%.*s\n", file.c_str(), static_cast<int>(bytes.size()),
                        bytes.empty() ? "" : reinterpret_cast<const char*>(bytes.data()));
                }
            }
        }
    }
    const bool cleaned = fixture.finish();
    std::printf("SDK_WAIT service=%d mode=%u passed=%d cleaned=%d\n", service ? 1 : 0, mode, passed ? 1 : 0, cleaned ? 1 : 0);
    return passed && cleaned ? 0 : 1;
}

NetClientGuardThrowListener::NetClientGuardThrowListener() : m_unexpected(0), m_closed(0) {}
void NetClientGuardThrowListener::onReady(uint64_t peer) { (void)peer; ++m_unexpected; }
bool NetClientGuardThrowListener::onFrame(uint64_t peer, const NetInterfaceFrame& frame)
{
    (void)peer; (void)frame; ++m_unexpected; return true;
}
void NetClientGuardThrowListener::onClosed(uint64_t peer, int32_t reason, int32_t detail)
{
    ++m_closed;
    if (peer != m_closed || reason != NI_CANCELLED || detail != 0)
    {
        ++m_unexpected;
    }
    throw std::runtime_error("test-only closed callback");
}

int32_t NetClientGuardSenderConnection::rawShutdown()
{
    NetSenderLocalInbox inbox;
    ProcessWork& receiver = NetSender::backend().processWork();
    if (!receiver.addProcessReceiveCallback(&inbox)) { return NI_INVALID_STATE; }
    // 先收敛实际回调再销毁借用的inbox；任何检查失败仍执行此回收。
    const auto stop = [](ProcessWork* work) { work->uninitReceive(); };
    std::unique_ptr<ProcessWork, decltype(stop)> owner(&receiver, stop);
    if (!receiver.initReceive(16452, 4)) { return NI_INVALID_STATE; }
    NetClientGuardThrowListener events;
    NetSenderClientChannel channel(inbox, 0);
    static const uint8_t ca[] = TEST_CA_CRT_RSA_SHA256_PEM;
    NetInterfaceTlsOptions options = {};
    options.authority = ca; options.authoritySize = sizeof(ca); options.hostname = "localhost";
    options.handshakeTimeoutMs = 10000;
    for (uint32_t index = 0; index != 2; ++index)
    {
        uint64_t peer = 0;
        const int32_t result = channel.connect("local", 1, options, &events, peer);
        if (result != NI_OK || peer != index + 1) { return NI_INVALID_STATE; }
        bool escaped = false;
        try
        {
            channel.shutdown();
        }
        catch (...)
        {
            escaped = true;
        }
        if (escaped || events.m_closed != index + 1 || events.m_unexpected != 0 || inbox.active())
        {
            return NI_INVALID_STATE;
        }
    }
    return NI_OK;
}

NetClientGuardColdUpstream::NetClientGuardColdUpstream() :
m_peer(0), m_allow(false), m_hello(false), m_failed(false), m_echoes(0)
{
}

NetClientGuardColdUpstream::~NetClientGuardColdUpstream()
{
    if (m_transport) { m_transport->shutdown(); }
}

int32_t NetClientGuardColdUpstream::start()
{
    NetHostFunctions host = {};
    host.structSize = sizeof(host); host.version = 1;
    host.create = LibuvTcp::hostCreate;
    host.listen = LibuvTcp::hostListen;
    host.connect = LibuvTcp::hostConnect;
    host.poll = LibuvTcp::hostPoll;
    host.write = LibuvTcp::post;
    host.pauseRead = LibuvTcp::hostPauseRead;
    host.close = LibuvTcp::hostClose;
    host.shutdown = LibuvTcp::hostShutdown;
    host.destroy = LibuvTcp::hostDestroy;
    host.localPort = LibuvTcp::hostLocalPort;
    host.peerCount = LibuvTcp::hostPeerCount;
    host.entropy = CSystem::secureRandomBytesCallback;
    const int32_t configured = NetWork::configureHost(host);
    if (configured != NI_OK) { return configured; }
    m_transport.reset(new NetTransport);
    static const uint8_t cert[] = TEST_SRV_CRT_RSA_SHA256_PEM;
    static const uint8_t key[] = TEST_SRV_KEY_RSA_PEM;
    NetInterfaceTlsOptions tls = {};
    tls.server = 1; tls.certificate = cert; tls.certificateSize = sizeof(cert);
    tls.privateKey = key; tls.privateKeySize = sizeof(key);
    tls.handshakeTimeoutMs = 5000;
    return m_transport->listen("127.0.0.1", 0, tls, this, 1);
}

void NetClientGuardColdUpstream::poll()
{
    if (!m_transport || !m_transport->poll()) { m_failed = true; }
}

void NetClientGuardColdUpstream::onReady(uint64_t peer)
{
    if (m_peer != 0 || peer == 0) { m_failed = true; return; }
    m_peer = peer;
    NetInterfaceHandshakeOptions options = {};
    options.m_server = 1; options.m_capabilities = 3;
    options.m_maxRequests = 4; options.m_maxChunk = 4096; options.m_timeoutMs = 5000;
    if (NetTransport::randomBytes(options.m_nonce, 16) != NI_OK) { m_failed = true; return; }
    m_handshake.reset(new NetInterfaceHandshake(options, NetInterface::monotonicMilliseconds()));
}

bool NetClientGuardColdUpstream::onFrame(uint64_t peer, const NetInterfaceFrame& frame)
{
    if (peer != m_peer || !m_handshake || m_failed) { m_failed = true; return true; }
    if (frame.m_kind == NI_HELLO)
    {
        m_hello = true;
        if (!m_allow) { return false; }
        if (m_handshake->accept(frame, NetInterface::monotonicMilliseconds()) < 0) { m_failed = true; return true; }
        NetInterfaceFrame reply = {};
        if (m_handshake->peekOutput(reply) != NI_READY || m_transport->send(peer, reply) != NI_OK)
        {
            m_failed = true; return true;
        }
        m_handshake->consumeOutput();
        return true;
    }
    NetInterfaceRpcView rpc = {};
    if (frame.m_kind != NI_REQUEST || frame.m_productId != 1 || frame.m_messageType != 0x7345 ||
        frame.m_requestId == 0 || NetInterfaceRpc::parse(frame, rpc) != NI_OK ||
        rpc.m_size != 1024 || m_echoes != 0)
    {
        m_failed = true; return true;
    }
    for (uint32_t i = 0; i < rpc.m_size; ++i)
    {
        if (rpc.m_data[i] != static_cast<uint8_t>(i * 17 + 29)) { m_failed = true; return true; }
    }
    std::vector<uint8_t> body(rpc.m_size + 16);
    NetInterfaceFrame reply = frame;
    reply.m_kind = NI_RESPONSE;
    reply.m_payload = body.data();
    if (NetInterfaceRpc::encode(NI_RESPONSE, NI_RPC_SUCCESS, 0, rpc.m_data, rpc.m_size,
        body.data(), static_cast<uint32_t>(body.size()), reply.m_payloadSize) != NI_OK ||
        m_transport->send(peer, reply) != NI_OK)
    {
        m_failed = true; return true;
    }
    ++m_echoes;
    return true;
}

void NetClientGuardColdUpstream::onClosed(uint64_t peer, int32_t reason, int32_t detail)
{
    (void)reason; (void)detail;
    if (peer != m_peer || m_echoes != 1) { m_failed = true; }
}

/** 串行夹具保存和恢复指定测试环境项
@param [in] name 仅使用固定测试项
@param [in] value 空串删除，其余原样设置
@return 系统调用成功为 true
*/
static bool GuardColdEnvironment(const char* name, const std::string& value)
{
#ifdef _WIN32
    return _putenv_s(name, value.c_str()) == 0;
#else
    return (value.empty() ? unsetenv(name) : setenv(name, value.c_str(), 1)) == 0;
#endif
}

int NetClientGuardUseTest::senderColdDirect()
{
    NetClientGuardColdUpstream upstream;
    if (upstream.start() != NI_OK || upstream.m_transport->localPort() == 0) { return 1; }
    const std::string oldPort = CSystem::GetEnvironment("NET_GATEWAY_TEST_PORT");
    const std::string oldProtocol = CSystem::GetEnvironment("NET_GATEWAY_TEST_PROTOCOL");
    NetClientGuardUseTest fixture;
    bool passed = GuardColdEnvironment("NET_GATEWAY_TEST_PORT", std::to_string(upstream.m_transport->localPort())) &&
        GuardColdEnvironment("NET_GATEWAY_TEST_PROTOCOL", "2") && fixture.prepare(true);
    if (passed)
    {
        const std::string ca = CSystem::joinPath(fixture.m_directory, "cold-ca.pem");
        const std::string cert = CSystem::joinPath(fixture.m_directory, "cold-cert.pem");
        const std::string key = CSystem::joinPath(fixture.m_directory, "cold-key.pem");
        const std::string device = CSystem::joinPath(fixture.m_directory, "cold-device.bin");
        const std::string barrier = CSystem::joinPath(fixture.m_directory, "hold-started");
        fixture.m_files.insert(fixture.m_files.end(), {ca, cert, key, device, barrier});
        const std::string identity = "01000000000000000000000000000000\n";
        passed = GuardUseWrite(ca, TEST_CA_CRT_RSA_SHA256_PEM) && GuardUseWrite(cert, TEST_SRV_CRT_RSA_SHA256_PEM) &&
            GuardUseWrite(key, TEST_SRV_KEY_RSA_PEM) && GuardUseWrite(device, identity) &&
            GuardUseWrite(barrier, "waiting\n") && fixture.senderControl(0, 40) && fixture.senderControl(0, 20);
        if (passed) { passed = GuardUseRemoveBarrier(barrier); }
        const uint64_t until = CSystem::monotonicMilliseconds() + 8000;
        while (passed && !upstream.m_hello && !upstream.m_failed && CSystem::monotonicMilliseconds() < until)
        {
            upstream.poll();
            CSystem::Sleep(1);
        }
        passed = passed && upstream.m_hello && !upstream.m_failed && upstream.m_echoes == 0;
        upstream.m_allow = true;
        passed = passed && fixture.senderControl(0, 42, &upstream) && upstream.m_echoes == 1 && !upstream.m_failed &&
            fixture.observeSenderRuntime() && fixture.senderControl(0, 24, &upstream) &&
            fixture.senderControl(0, 43, &upstream) && fixture.senderControl(0, 4, &upstream) && fixture.stopped();
    }
    if (!passed)
    {
        std::fprintf(stderr, "cold upstream hello=%u failed=%u echoes=%u\n",
            upstream.m_hello ? 1U : 0U, upstream.m_failed ? 1U : 0U, upstream.m_echoes);
        for (const auto& process : fixture.m_businesses)
        {
            std::string output;
            if (process->output(output)) { std::fprintf(stderr, "%s", output.c_str()); }
        }
    }
    upstream.m_transport->shutdown();
    const bool clean = fixture.finish();
    const bool restoredPort = GuardColdEnvironment("NET_GATEWAY_TEST_PORT", oldPort);
    const bool restoredProtocol = GuardColdEnvironment("NET_GATEWAY_TEST_PROTOCOL", oldProtocol);
    return passed && clean && restoredPort && restoredProtocol ? 0 : 1;
}

/** 等待本例自有进程发布完整行，失败或提前退出均拒绝
@param [in,out] process 自有进程
@param [in] prefix 行首固定标记
@param [out] line 成功时完整行，失败不作为结果
@return 十秒内出现标记且进程仍活时 true
*/
static bool GuardColdLine(NetTestProcess& process, const std::string& prefix, std::string& line)
{
    const uint64_t until = CSystem::monotonicMilliseconds() + 10000;
    do
    {
        std::string text;
        int32_t code = -1;
        if (!process.output(text) || process.poll(code) != 0) { return false; }
        size_t start = 0;
        for (size_t end = text.find('\n'); end != std::string::npos; end = text.find('\n', start))
        {
            if (text.compare(start, prefix.size(), prefix) == 0)
            {
                line = text.substr(start, end - start);
                return true;
            }
            start = end + 1;
        }
        CSystem::Sleep(1);
    } while (CSystem::monotonicMilliseconds() < until);
    return false;
}

/** 从完整标记行读取唯一十进制字段
@param [in] line 已有结尾换行确认的行
@param [in] key 带等号的字段名
@param [out] value 成功写正整数
@return 字段唯一且无溢出为 true
*/
static bool GuardColdField(const std::string& line, const std::string& key, uint64_t& value)
{
    const size_t begin = line.find(key);
    if (begin == std::string::npos || line.find(key, begin + key.size()) != std::string::npos) { return false; }
    const size_t end = line.find_first_of(" \r", begin + key.size());
    return CStringManager::parseUnsigned64(line.substr(begin + key.size(),
        end == std::string::npos ? end : end - begin - key.size()), value) && value != 0;
}

int NetClientGuardUseTest::senderColdService()
{
    return runColdService(false);
}

int NetClientGuardUseTest::serverControlIsolation()
{
    return runColdService(false, false, true);
}

int NetClientGuardUseTest::senderSmallPerformance()
{
    return runColdService(true);
}

int NetClientGuardUseTest::senderWaitPerformance()
{
    return runColdService(true, true);
}

int NetClientGuardUseTest::runColdService(bool performance, bool waitCpu, bool controlIsolation)
{
    NetClientGuardUseTest fixture;
    const std::string oldPort = CSystem::GetEnvironment("NET_GATEWAY_TEST_PORT");
    const std::string oldProtocol = CSystem::GetEnvironment("NET_GATEWAY_TEST_PROTOCOL");
    const std::string oldSummary = CSystem::GetEnvironment("NET_GATEWAY_RPC_SUMMARY");
    bool passed = GuardColdEnvironment("NET_GATEWAY_RPC_SUMMARY", performance ? "1" : "") && GuardColdEnvironment("NET_GATEWAY_TEST_PROTOCOL", "3") && fixture.prepare(true, !performance);
    NetTestProcess* server = nullptr;
    NetTestProcess* service = nullptr;
    NetTestProcess* consumer = nullptr;
    std::string serverStop, serviceStop;
    if (passed)
    {
        const std::string bin = CSystem::parentDirectoryUtf8(fixture.m_guard);
        /** 启动并登记本批具体映像，调用者随后核对真实协议日志及退出
        @param [in] name 固定本例日志名
        @param [in] executable 同一隔离产物目录内的映像
        @param [in] arguments 原始参数向量，不使用shell
        @return 启动成功时借用自有进程，否则空
        */
        const auto launch = [&](const char* name, const char* executable, const std::vector<std::string>& arguments) -> NetTestProcess* {
            std::unique_ptr<NetTestProcess> child(new NetTestProcess);
            const std::string log = CSystem::joinPath(fixture.m_directory, std::string(name) + ".log");
            fixture.m_files.push_back(log);
            fixture.m_commands.push_back(std::move(child));
            std::string path = CSystem::joinPath(bin, executable);
#ifdef _WIN32
            path += ".exe";
#endif
            NetTestProcess* owned = fixture.m_commands.back().get();
            return owned->start(path, arguments, log) ? owned : nullptr;
        };
        NetTestProcess* proof = launch("cold-server-proof", "NetServerManager1.2", {"--fixture-selfcheck"});
        int32_t code = -1;
        std::string output;
        passed = proof != nullptr && proof->wait(5000, code) == 1 && code == 0 && proof->output(output) &&
            (output == "NET_GATEWAY_ISOLATED_FIXTURE Server\n" || output == "NET_GATEWAY_ISOLATED_FIXTURE Server\r\n");
        serverStop = CSystem::joinPath(fixture.m_directory, "cold-server.stop");
        serviceStop = CSystem::joinPath(fixture.m_directory, "cold-service.stop");
        const std::string barrier = CSystem::joinPath(fixture.m_directory, "hold-started");
        fixture.m_files.insert(fixture.m_files.end(), {serverStop, serviceStop, barrier});
        if (passed)
        {
            server = launch("cold-server", "NetServerManager1.2", {"--listen=127.0.0.1", "--advertise=127.0.0.1",
                "--port=0", "--identity-directory=" + fixture.m_directory, "--seeds=127.0.0.1:1",
                "--stop-file=" + serverStop, performance ? "--run-for-ms=180000" : "--run-for-ms=60000"});
            std::string line;
            uint64_t pid = 0, port = 0;
            passed = server != nullptr && GuardColdLine(*server, "GATEWAY_READY ", line) &&
                GuardColdField(line, "pid=", pid) && pid == server->pid() &&
                GuardColdField(line, "port=", port) && port <= 65535 &&
                GuardColdEnvironment("NET_GATEWAY_TEST_PORT", std::to_string(port));
        }
        if (passed)
        {
            service = launch("cold-service", "NetGatewayTest1.0", {"--self-test-service=" + std::to_string(server->pid()),
                "--stop-file=" + serviceStop, performance ? "--run-for-ms=180000" : "--run-for-ms=60000"});
            std::string line;
            uint64_t pid = 0;
            passed = service != nullptr && GuardColdLine(*service, "SERVICE_PROBE_READY ", line) &&
                GuardColdField(line, "pid=", pid) && pid == service->pid();
        }
        if (passed)
        {
            passed = GuardUseWrite(barrier, "waiting\n");
            consumer = passed ? launch("cold-consumer", "NetGatewayTest1.0", {waitCpu ? "--sender-wait-performance" : performance ? "--sender-small-performance" : "--facade-service-client=0"}) : nullptr;
            std::string line;
            passed = consumer != nullptr && GuardColdLine(*consumer, performance ? "SENDER_SMALL_ACCEPTED " : "CPP_SENDER_CONNECT_ACCEPTED automatic=1 ", line) &&
                line.find("ready=0") != std::string::npos;
            if (passed && waitCpu)
            {
                passed = GuardColdLine(*consumer, "SENDER_WAIT_SAMPLES_DONE ", line) &&
                    line.find("ready=0") != std::string::npos;
            }
            if (passed) { passed = GuardUseRemoveBarrier(barrier); }
        }
        if (passed)
        {
            std::string result, echoed;
            passed = consumer->wait(performance ? 150000 : 12000, code) == 1 && code == 0 && consumer->output(result) &&
                result.find(performance ? "SENDER_SMALL_PASS" : "CPP_SENDER_CLIENT_PASS automatic=1") != std::string::npos &&
                service->output(echoed) && (performance || echoed.find("SERVICE_PROBE_ECHO ") != std::string::npos);
            if (performance) { std::printf("%s", result.c_str()); }
            uint64_t serverIdentity = 0;
            passed = passed && CSystem::processIdentity(server->pid(), serverIdentity) && serverIdentity != 0;
            NetSenderGatewaySupervisor control;
            NetSenderGatewayRuntime runtime = {};
            passed = passed && control.open(false) == NI_OK && control.query(runtime) == NI_OK &&
                runtime.m_phase == 2 && (runtime.m_flags & 4) != 0;
            if (passed)
            {
                fixture.m_guardPid = runtime.m_guardPid; fixture.m_guardIdentity = runtime.m_guardBirth;
                fixture.m_managerPid = runtime.m_managerPid; fixture.m_managerIdentity = runtime.m_managerBirth;
                passed = fixture.ownsRuntime() && (!performance ||
                    (fixture.startBusiness(fixture.m_a) && fixture.startBusiness(fixture.m_b))) &&
                    fixture.senderControl(0, 4) && fixture.stopped();
            }
            if (passed && controlIsolation)
            {
                // 前一阶段已destroy；随后分别stop与覆盖，均通过真实业务进程调用SDK。
                for (uint32_t phase = 0; passed && phase < 3; ++phase)
                {
                    if (phase != 0)
                    {
                        passed = fixture.senderControl(0, 0) && fixture.observeSenderRuntime();
                        const uint32_t previousManager = fixture.m_managerPid;
                        const uint64_t previousBirth = fixture.m_managerIdentity;
                        if (passed && phase == 1)
                        {
                            passed = fixture.senderControl(0, 2) && fixture.stopped();
                        }
                        else if (passed)
                        {
                            passed = fixture.senderControl(0, 1) && fixture.observeSenderRuntime() &&
                                (fixture.m_managerPid != previousManager || fixture.m_managerIdentity != previousBirth) &&
                                CSystem::processInstanceState(previousManager, previousBirth) == 0;
                        }
                    }
                    uint64_t observedIdentity = 0;
                    int32_t observedExit = -1;
                    passed = passed && server->poll(observedExit) == 0 && service->poll(observedExit) == 0 &&
                        CSystem::processIdentity(server->pid(), observedIdentity) && observedIdentity == serverIdentity;
                    if (!passed)
                    {
                        break;
                    }
                    const std::string name = "isolation-consumer-" + std::to_string(phase);
                    NetTestProcess* again = launch(name.c_str(), "NetGatewayTest1.0", {"--facade-service-client=0"});
                    std::string after;
                    passed = again != nullptr && again->wait(12000, code) == 1 && code == 0 &&
                        again->output(after) && after.find("CPP_SENDER_CLIENT_PASS automatic=1") != std::string::npos &&
                        server->poll(observedExit) == 0 && service->poll(observedExit) == 0 &&
                        CSystem::processIdentity(server->pid(), observedIdentity) && observedIdentity == serverIdentity &&
                        control.query(runtime) == NI_OK && runtime.m_phase == 2 && (runtime.m_flags & 4) != 0;
                    if (passed)
                    {
                        fixture.m_guardPid = runtime.m_guardPid;
                        fixture.m_guardIdentity = runtime.m_guardBirth;
                        fixture.m_managerPid = runtime.m_managerPid;
                        fixture.m_managerIdentity = runtime.m_managerBirth;
                        passed = fixture.ownsRuntime() && fixture.senderControl(0, 4) && fixture.stopped();
                    }
                    std::printf("SERVER_CONTROL_ISOLATION phase=%u passed=%u\n", phase, passed ? 1 : 0);
                }
            }
        }
    }
    bool stopped = true;
    for (uint32_t index = 0; index < 2; ++index)
    {
        NetTestProcess* process = index == 0 ? service : server;
        if (process != nullptr)
        {
            int32_t code = -1;
            stopped = GuardUseWrite(index == 0 ? serviceStop : serverStop, "stop\n") && stopped;
            stopped = process->wait(10000, code) == 1 && code == 0 && stopped;
        }
    }
    if (passed && stopped && performance)
    {
        std::string clientOutput, serverOutput;
        uint64_t responses = 0, bytes = 0;
        passed = consumer->output(clientOutput) && service->output(serverOutput);
        const size_t begin = clientOutput.find("SENDER_SMALL_TOTAL ");
        const size_t finish = clientOutput.find('\n', begin);
        passed = passed && begin != std::string::npos && finish != std::string::npos &&
            GuardColdField(clientOutput.substr(begin, finish - begin), "responses=", responses) &&
            GuardColdField(clientOutput.substr(begin, finish - begin), "bytes=", bytes) &&
            bytes == responses * 1024 &&
            serverOutput.find("\"responses\":" + std::to_string(responses) + ",\"bodyBytes\":" +
                std::to_string(bytes) + "}") != std::string::npos;
    }
    if (!passed || !stopped)
    {
        for (const auto& process : fixture.m_commands)
        {
            std::string output;
            if (process->output(output)) { std::fprintf(stderr, "%s", output.c_str()); }
        }
    }
    const bool clean = fixture.finish();
    const bool restoredPort = GuardColdEnvironment("NET_GATEWAY_TEST_PORT", oldPort);
    const bool restoredProtocol = GuardColdEnvironment("NET_GATEWAY_TEST_PROTOCOL", oldProtocol);
    const bool restoredSummary = GuardColdEnvironment("NET_GATEWAY_RPC_SUMMARY", oldSummary);
    return passed && stopped && clean && restoredPort && restoredProtocol && restoredSummary ? 0 : 1;
}