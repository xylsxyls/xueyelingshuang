#include "NetGatewayTaskTest.h"
#include "NetIsolatedTest.h"
#include "../../NetServerManager/NetServerManager/NetGatewayTask.h"
#include "../../NetServerManager/NetServerManager/NetGatewayIdentity.h"
#include <NetWork/NetWorkAPI.h>
#include <LibuvTcp/LibuvTcpAPI.h>
#include <CSystem/CSystemAPI.h>
#include <CStringManager/CStringManagerAPI.h>
#include <atomic>
#include <cstdio>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

/** 将父进程生成的标记限定在可执行文件旁的用例目录内
@param [in] token 本轮用例生成的 32 位小写十六进制标记
@return 子进程独占的绝对路径，标记无效时为空
*/
static std::string TaskTestDirectory(const std::string& token)
{
    if (token.size() != 32 || token.find_first_not_of("0123456789abcdef") != std::string::npos)
    {
        return std::string();
    }
    return CSystem::joinPath(CSystem::GetName(CSystem::currentExecutablePathUtf8(), 4), "manager-test-task-" + token);
}

/** 回收本轮排他目录内的直接文件，包含子进程超时前尚未发布的临时身份和缓存
@param [in] root 父进程创建并独占的 UTF8 目录，子进程已回收
@return 所有文件及目录均已移除时返回 true
*/
static bool RemoveTaskTestDirectory(const std::string& root)
{
#ifdef _WIN32
    const std::wstring directory = CStringManager::Utf8ToUnicode(root);
    WIN32_FIND_DATAW entry = {};
    HANDLE search = FindFirstFileW((directory + L"\\*").c_str(), &entry);
    if (search != INVALID_HANDLE_VALUE)
    {
        do
        {
            if ((entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
            {
                DeleteFileW((directory + L"\\" + entry.cFileName).c_str());
            }
        } while (FindNextFileW(search, &entry));
        FindClose(search);
    }
    return RemoveDirectoryW(directory.c_str()) != 0;
#else
    DIR* directory = opendir(root.c_str());
    if (directory != nullptr)
    {
        while (struct dirent* entry = readdir(directory))
        {
            const std::string leaf(entry->d_name);
            if (leaf != "." && leaf != "..")
            {
                unlink(NetGatewayIdentity::dataPath(root, leaf).c_str());
            }
        }
        closedir(directory);
    }
    return rmdir(root.c_str()) == 0;
#endif
}

int NetGatewayTaskTest::check(const std::string& token)
{
    try
    {
        const std::string root = TaskTestDirectory(token);
        if (root.empty() || CSystem::canonicalPathUtf8(root, true, true).empty())
        {
            return 2;
        }
        // 当前受控宿主故障档，零表示正常执行
        static std::atomic<uint32_t> s_fault(0);
        // 当前任务实际调用宿主poll的次数
        static uint32_t s_calls = 0;
        // 当前故障档是否已经实际触发
        static bool s_injected = false;
        // 是否启用本地端口查询的受控门控
        static std::atomic<bool> s_portGate(false);
        // 工作线程是否已进入受控端口查询
        static std::atomic<bool> s_portEntered(false);
        // 主线程是否允许受控端口查询返回
        static std::atomic<bool> s_portReleased(false);
        NetHostFunctions functions = {};
        functions.structSize = sizeof(functions);
        functions.version = 1;
        functions.create = LibuvTcp::hostCreate;
        functions.listen = LibuvTcp::hostListen;
        functions.connect = LibuvTcp::hostConnect;
        // instance 为借用的真实宿主；正常返回 hostPoll 原结果，第4次起按故障档返回 -1/0 或抛异常，并记录实际注入。
        functions.poll = [](void* instance) -> int32_t
        {
            ++s_calls;
            const uint32_t fault = s_fault.load();
            if (s_calls >= 4 && fault != 0)
            {
                s_injected = true;
                if (fault == 1)
                {
                    return -1;
                }
                if (fault == 2)
                {
                    throw std::runtime_error("test host poll failure");
                }
                return 0;
            }
            return LibuvTcp::hostPoll(instance);
        };
        functions.write = LibuvTcp::post;
        functions.pauseRead = LibuvTcp::hostPauseRead;
        functions.close = LibuvTcp::hostClose;
        functions.shutdown = LibuvTcp::hostShutdown;
        functions.destroy = LibuvTcp::hostDestroy;
        /** 在真实端口查询返回前设闸，安排停止先于runListener发布CAS
        @param [in] instance 真实Libuv监听宿主
        @return 本轮真实监听端口，闸门不伪造端口或ready状态
        */
        functions.localPort = [](void* instance) -> uint32_t
        {
            const uint32_t port = LibuvTcp::hostLocalPort(instance);
            if (s_portGate.exchange(false))
            {
                s_portEntered.store(true);
                while (!s_portReleased.load()) { CSystem::Sleep(1); }
            }
            return port;
        };
        functions.peerCount = LibuvTcp::hostPeerCount;
        functions.entropy = CSystem::secureRandomBytesCallback;
        if (NetWork::configureHost(functions) != NI_OK || NetWork::configureNativeFileIo() != NI_OK)
        {
            return 3;
        }
        NetGatewayIdentity identity;
        if (identity.loadOrCreate(root) != NI_OK)
        {
            return 4;
        }
        uint32_t checks = 0;
        for (uint32_t execution = 0; execution < 2; ++execution)
        for (uint32_t protocol = 2; protocol <= 3; ++protocol)
        {
            for (uint32_t mode = 0; mode < 6; ++mode)
            {
                s_fault.store(0);
                s_calls = 0;
                s_injected = false;
                s_portGate.store(mode == 5);
                s_portEntered.store(false);
                s_portReleased.store(false);
                NetGatewayConfiguration configuration;
                configuration.m_address = "127.0.0.1";
                configuration.m_advertise = "127.0.0.1";
                configuration.m_port = 0;
                configuration.m_protocol = protocol;
                configuration.m_identityDirectory = root;
                configuration.m_nodeName = identity.m_name;
                configuration.m_certificate = identity.m_certificate;
                configuration.m_privateKey = identity.m_privateKey;
                std::shared_ptr<NetGatewayTask> ownedTask(new NetGatewayTask(configuration));
                NetGatewayTask& task = *ownedTask;
                const uint32_t threadCount = CTaskThreadManager::instance().count();
                const bool pending = !task.done() && task.port() == 0 && task.error() == NI_OK;
                if (mode == 4)
                {
                    task.stopTask();
                }
                std::thread worker;
                uint32_t thread = 0;
                if (execution == 0)
                {
                    worker = std::thread(&NetGatewayTask::doTask, &task);
                }
                else
                {
                    thread = CTaskThreadManager::instance().init();
                    std::shared_ptr<CTaskThread> executor = CTaskThreadManager::instance().getThreadInterface(thread);
                    if (!thread || !executor || !executor->tryPostTaskResult(ownedTask, 1, true, false).m_committed)
                    {
                        task.stopTask();
                        if (thread) { CTaskThreadManager::instance().waitForEnd(thread); }
                        return 1;
                    }
                }
                bool gateObserved = true;
                if (mode == 5)
                {
                    const uint64_t gateUntil = NetInterface::monotonicMilliseconds() + 2000;
                    while (!s_portEntered.load() && !task.done() &&
                        NetInterface::monotonicMilliseconds() < gateUntil) { CSystem::Sleep(1); }
                    gateObserved = s_portEntered.load() && task.port() == 0 && !task.done();
                    task.stopTask();
                    gateObserved = gateObserved && task.port() == 0;
                    s_portReleased.store(true);
                }
                const uint64_t readyUntil = NetInterface::monotonicMilliseconds() + 2000;
                uint32_t readyPort = 0;
                while (mode < 4 && !task.done() && NetInterface::monotonicMilliseconds() < readyUntil)
                {
                    readyPort = task.port();
                    if (readyPort != 0)
                    {
                        break;
                    }
                    CSystem::Sleep(1);
                }
                const bool running = readyPort > 0 && readyPort <= 65535 && !task.done() && task.error() == NI_OK &&
                    NetInterface::monotonicMilliseconds() < readyUntil;
                const bool fault = mode >= 1 && mode <= 3;
                if (fault && running)
                {
                    // 先由调用者观察到就绪，才允许宿主执行故障回调。
                    s_fault.store(mode);
                }
                else if (mode < 4)
                {
                    task.stopTask();
                }
                const bool withdrawn = fault || task.port() == 0;
                const uint64_t doneUntil = NetInterface::monotonicMilliseconds() + 2000;
                while (!task.done() && NetInterface::monotonicMilliseconds() < doneUntil)
                {
                    if (mode >= 4)
                    {
                        readyPort = task.port();
                        if (readyPort != 0)
                        {
                            break;
                        }
                    }
                    CSystem::Sleep(1);
                }
                const bool completed = task.done() && NetInterface::monotonicMilliseconds() < doneUntil;
                const bool retired = task.port() == 0;
                const int32_t expected = fault ? NI_INVALID_STATE : NI_OK;
                const bool terminal = task.error() == expected;
                // 无论检查是否通过都请求停止并回收线程，父进程另有整例超时。
                task.stopTask();
                bool reclaimed = true;
                if (execution == 0)
                {
                    worker.join();
                }
                else
                {
                    const CTaskThreadResult joined = CTaskThreadManager::instance().waitForEnd(thread);
                    reclaimed = joined.m_status == CTaskThreadOk &&
                        CTaskThreadManager::instance().count() == threadCount &&
                        !CTaskThreadManager::instance().getThreadInterface(thread);
                }
                const bool passed = gateObserved && reclaimed && pending && (mode >= 4 ? readyPort == 0 : running) && withdrawn && completed && retired && terminal &&
                    s_injected == fault && task.done() && task.port() == 0 && task.error() == expected;
                std::printf("GATEWAY_TASK executor=%u protocol=%u mode=%u polls=%u ready=%u done=%u port=%u error=%d expected=%d %s\n",
                    execution, protocol, mode, s_calls, readyPort, completed ? 1U : 0U, task.port(), task.error(), expected, passed ? "PASS" : "FAIL");
                if (!passed)
                {
                    return 1;
                }
                std::weak_ptr<NetGatewayTask> releasedTask(ownedTask);
                ownedTask.reset();
                if (!releasedTask.expired())
                {
                    return 1;
                }
                ++checks;
            }
        }
        std::printf("GATEWAY_TASK checks=%u PASS\n", checks);
        return 0;
    }
    catch (...)
    {
        std::puts("GATEWAY_TASK unexpected test exception");
        return 1;
    }
}

void NetGatewayTaskTest::run()
{
    const std::string token = CSystem::uuid(0);
    const std::string root = TaskTestDirectory(token);
    if (root.empty())
    {
        throw std::runtime_error("gateway task directory token failed");
    }
    const std::string argument = "--isolated-manager=task-" + token;
#ifdef _WIN32
    const bool created = CreateDirectoryW(CStringManager::Utf8ToUnicode(root).c_str(), nullptr) != 0;
#else
    const bool created = mkdir(root.c_str(), 0700) == 0;
#endif
    if (!created)
    {
        throw std::runtime_error("gateway task directory creation failed");
    }
    int32_t status = 1;
    try
    {
        status = NetIsolatedTest::run(argument.c_str(), 30000);
    }
    catch (...)
    {
        // 与子进程超时走同一条清理路径，只回收本次排他创建的目录。
    }
    if (!RemoveTaskTestDirectory(root) || status != 0)
    {
        throw std::runtime_error("gateway task lifecycle failed");
    }
}