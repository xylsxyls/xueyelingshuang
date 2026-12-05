#include "NetSenderHubStopTest.h"
#include "NetTestProcess.h"
#include "NetSender/NetSenderAPI.h"
#include "NetSender/NetSenderLocalHub.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "CSystem/CSystemAPI.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>
#include <stdexcept>

// 本用例独占子进程中的线程管理器，增长回调持有实际操作记录。
NetHubStopGate::NetHubStopGate() :
m_armed(false), m_open(false), m_entered(0), m_ids()
{

}

NetHubStopGate::~NetHubStopGate()
{
    release();
    NetSenderLocalHub::instance().release();
    ProcessWork::instance().uninitReceive();
    CTaskThreadManager::instance().uninitAll();
    CTaskThreadManager::instance().configure(CTaskThreadManagerConfig());
}

bool NetHubStopGate::start()
{
    m_armed.store(true);
    for (unsigned index = 0; index < 4; ++index)
    {
        // 无参数、无返回值；在新线程真实创建任务执行者，并保存到捕获的 index 槽。
        m_threads[index] = std::thread([this, index]()
            {
            m_ids[index] = CTaskThreadManager::instance().init();
        });
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (m_entered.load() != 4 && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return m_entered.load() == 4;
}

void NetHubStopGate::release()
{
    m_open.store(true);
    for (unsigned index = 0; index < 4; ++index)
    {
        if (m_threads[index].joinable())
        {
            m_threads[index].join();
        }
        if (m_ids[index])
        {
            CTaskThreadManager::instance().uninit(m_ids[index]);
            m_ids[index] = 0;
        }
    }
    m_armed.store(false);
}

NetHubPostWitness::NetHubPostWitness() : m_seen(0)
{

}

void NetHubPostWitness::receive(int32_t pid, const char* bytes, int32_t size, MessageType type)
{
    const bool matched = pid == CSystem::currentProcessPid() && type == MessageType::MESSAGE &&
        size == 1 && bytes != nullptr && bytes[0] == 'H';
    m_seen.fetch_add(matched ? 1U : 2U);
}

/** 归还最后一份自管租约后，宿主已登记的接收者和原Post线程仍可配合下一代收件器交付正文
@return 正文只收到一次且宿主自行回收后计数归零
*/
static bool HubHostPostSurvives()
{
    ProcessWork& work = ProcessWork::instance();
    CTaskThreadManager& threads = CTaskThreadManager::instance();
    NetSenderLocalHub& hub = NetSenderLocalHub::instance();
    NetHubPostWitness witness;
    bool ok = work.addProcessReceiveCallback(&witness) && work.initPostThread() && threads.count() == 1;
    if (ok && hub.acquire() == NI_OK)
    {
        hub.release();
        ok = threads.count() == 1 && work.receiveBufferCount() == 0 &&
            work.initReceive(16452, 8, 0, 0, 0, 0);
    }
    else
    {
        ok = false;
    }
    const int32_t pid = CSystem::currentProcessPid();
    if (ok)
    {
        ok = work.prepareSend(pid, -1, true) && work.post(pid, "H", 1);
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (ok && witness.m_seen.load() == 0 && std::chrono::steady_clock::now() < until)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    work.uninitReceive();
    return ok && witness.m_seen.load() == 1 && threads.count() == 0 && work.receiveBufferCount() == 0;
}

int NetSenderHubStopTest::child(bool external, bool partialStart)
{
    NetHubStopGate gate;
    CTaskThreadManager& manager = CTaskThreadManager::instance();
    CTaskThreadManagerConfig config;
    config.m_threadMap.operationRecordLimit = 4;
    config.m_threadMap.nodes.growFreeThreshold = 1000;
    /** 每次只扩一槽，确保实际登记触发增长观察
    @param [in] context 同步借用，测试不读取
    @return 固定一槽
    */
    config.m_threadMap.nodes.grow = [](const LockFreeMapGrowContext& context) -> size_t
    {
        (void)context;
        return 1;
    };
    /** 持有实际登记操作直到本测试放行
    @param [in] count 本次槽数，测试不读取
    @param [in] bytes 本次字节数，测试不读取
    */
    // count/bytes 为新增槽数和字节数，本场景不使用；无返回值，已启用时记录进入并等待测试闸门开放。
    config.m_threadMap.nodes.m_onGrowth = [&gate](size_t count, uint64_t bytes)
    {
        (void)count;
        (void)bytes;
        if (!gate.m_armed.load())
        {
            return;
        }
        gate.m_entered.fetch_add(1);
        while (!gate.m_open.load())
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    };
    NetSenderLocalHub& hub = NetSenderLocalHub::instance();
    ProcessWork& work = ProcessWork::instance();
    if (partialStart)
    {
        // 两个线程已创建后拒绝第一个任务，同时占满登记记录，使启动回滚必须延后。
        bool attempted = false, blocked = false;
        ProcessWorkConfig receive;
        receive.m_receiveThread.m_taskMap.initialCapacity = 0;
        receive.m_receiveThread.m_taskMap.growPolicy = [&](const LockFreeHashMapGrowContext&) -> size_t {
            if (!attempted) { attempted = true; blocked = gate.start(); }
            return 0;
        };
        if (manager.configure(config).m_status != CTaskThreadOk || !work.configure(receive)) { return 1; }
        const int32_t started = hub.acquire();
        const bool retained = started != NI_OK && attempted && blocked && work.receiveBufferCount() != 0 &&
            NetSender::instance().pollGatewayControl() == NI_READY;
        gate.release();
        const bool closed = NetSender::instance().pollGatewayControl() == NI_OK && work.receiveBufferCount() == 0 &&
            manager.count() == 0;
        const bool recovered = work.configure(ProcessWorkConfig()) && hub.acquire() == NI_OK;
        if (recovered) { hub.release(); }
        std::printf("HUB_PARTIAL retained=%d cleaned=%d recovered=%d\n", retained, closed, recovered);
        return retained && closed && recovered && work.receiveBufferCount() == 0 && manager.count() == 0 ? 0 : 1;
    }
    if (manager.configure(config).m_status != CTaskThreadOk || hub.acquire() != NI_OK ||
        work.receiveBufferCount() != 64 || manager.count() != 2 || !gate.start())
    {
        return 1;
    }
    hub.release();
    const bool retained = work.receiveBufferCount() == 64;
    const int32_t busy = external ? hub.prepareExternal() : hub.acquire();
    const bool waiting = NetSender::instance().pollGatewayControl() == NI_READY;
    gate.release();
    const bool finished = NetSender::instance().pollGatewayControl() == NI_OK &&
        work.receiveBufferCount() == 0 && manager.count() == 0;
    const int32_t recovered = external ? hub.prepareExternal() : hub.acquire();
    bool passed = retained && waiting && finished && busy == NI_INVALID_STATE && recovered == NI_OK;
    if (external && recovered == NI_OK)
    {
        passed = work.receiveBufferCount() == 0 && manager.count() == 0 && passed;
        const bool started = work.initReceive(16452, 8, 0, 0, 0, 0);
        passed = started && work.receiveBufferCount() == 8 && passed;
        const int32_t borrowed = started ? hub.acquire() : NI_INVALID_STATE;
        passed = borrowed == NI_OK && passed;
        if (borrowed == NI_OK)
        {
            hub.release();
        }
        passed = work.receiveBufferCount() == 8 && passed;
        work.uninitReceive();
        passed = hub.externalStopped() == NI_OK && passed;
    }
    else if (recovered == NI_OK)
    {
        passed = work.receiveBufferCount() == 64 && manager.count() == 2 && passed;
        hub.release();
    }
    passed = work.receiveBufferCount() == 0 && manager.count() == 0 && passed;
    // 新一代管理租约必须仍可正常启动、归还，旧停止状态不能污染后续生命周期。
    const int32_t next = hub.acquire();
    passed = next == NI_OK && work.receiveBufferCount() == 64 && passed;
    if (next == NI_OK)
    {
        hub.release();
    }
    passed = work.receiveBufferCount() == 0 && manager.count() == 0 && passed;
    passed = HubHostPostSurvives() && passed;
    std::printf("HUB_STOP external=%d busy=%d recovered=%d buffers=%d threads=%d %s\n",
        external ? 1 : 0, busy, recovered, work.receiveBufferCount(), manager.count(),
        passed ? "PASS" : "FAIL");
    return passed ? 0 : 1;
}

void NetSenderHubStopTest::run()
{
#ifdef _WIN32
    const std::string temporary = CSystem::GetEnvironment("TEMP");
#else
    const std::string configured = CSystem::GetEnvironment("TMPDIR");
    const std::string temporary = configured.empty() ? "/tmp" : configured;
#endif
    if (temporary.empty())
    {
        throw std::runtime_error("Missing temporary directory");
    }
    for (unsigned mode = 0; mode < 3; ++mode)
    {
        const std::string log = temporary + "/gateway-hub-stop-" +
            std::to_string(CSystem::currentProcessPid()) + "-" +
            std::to_string(NetInterface::monotonicMilliseconds()) + "-" + std::to_string(mode) + ".log";
        NetTestProcess child;
        if (!child.start(CSystem::currentExecutablePathUtf8(),
            { "--hub-stop-fixture", mode == 0 ? "managed" : mode == 1 ? "external" : "partial" }, log))
        {
            throw std::runtime_error("Hub stop fixture launch failed: " + log);
        }
        int32_t code = -1;
        const bool exited = child.wait(15000, code) == 1;
        const bool cleaned = exited ? child.waitTree(5000) == 1 : child.terminate();
        std::string output;
        const bool read = child.output(output);
        std::fputs(output.c_str(), stdout);
        const bool removed = CSystem::deleteFile(log.c_str());
        if (!exited || code != 0 || !cleaned || !read || !removed)
        {
            throw std::runtime_error("Hub stop recovery fixture failed");
        }
    }

}