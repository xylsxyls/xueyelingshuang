#include "NetServerStopTest.h"
#include "../../NetServerManager/NetServerManager/NetGatewayAuthority.h"
#include "../../NetServerManager/NetServerManager/NetGatewayLocalServer.h"
#include "../../NetServerManager/NetServerManager/NetGatewayNode.h"
#include "../../NetGatewayTest/NetGatewayTest/NetTestTlsCertificateData.h"
#include "LibuvTcp/LibuvTcpAPI.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "CSystem/CSystemAPI.h"
#include "PlatformTest/PlatformTestAPI.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <thread>

// 子进程独占真实登记器；增长回调占用操作记录，暂时阻止接收器停止。
ServerStopGate::ServerStopGate() :
m_armed(false), m_open(false), m_entered(0), m_ids()
{

}

ServerStopGate::~ServerStopGate()
{
    release();
    ProcessWork::instance().uninitReceive();
    CTaskThreadManager::instance().uninitAll();
    CTaskThreadManager::instance().configure(CTaskThreadManagerConfig());
}

bool ServerStopGate::configure()
{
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
    config.m_threadMap.nodes.m_onGrowth = [this](size_t count, uint64_t bytes)
    {
        (void)count;
        (void)bytes;
        if (!m_armed.load())
        {
            return;
        }
        m_entered.fetch_add(1);
        while (!m_open.load())
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    };
    return CTaskThreadManager::instance().configure(config).m_status == CTaskThreadOk;
}

bool ServerStopGate::start()
{
    try
    {
        m_armed.store(true);
        for (unsigned index = 0; index < 4; ++index)
        {
            m_threads[index] = std::thread([this, index]()
            {
                m_ids[index] = CTaskThreadManager::instance().init();
            });
        }
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (m_entered.load() != 4 && std::chrono::steady_clock::now() < end)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (m_entered.load() != 4)
        {
            release();
            return false;
        }
        // 仅解除操作记录占用，不替网关停止接收器。
        m_releaser = std::thread([this]()
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            m_open.store(true);
        });
        return true;
    }
    catch (...)
    {
        release();
        throw;
    }
}

void ServerStopGate::release()
{
    m_open.store(true);
    if (m_releaser.joinable())
    {
        m_releaser.join();
    }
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

/** 登记实际Libuv宿主，不开启监听或替换生产生命周期实现。
@return 配置结果。
*/
static int32_t ServerStopHost()
{
    NetHostFunctions f = {};
    f.structSize = sizeof(f);
    f.version = 1;
    f.create = LibuvTcp::hostCreate;
    f.listen = LibuvTcp::hostListen;
    f.connect = LibuvTcp::hostConnect;
    f.poll = LibuvTcp::hostPoll;
    f.write = LibuvTcp::post;
    f.pauseRead = LibuvTcp::hostPauseRead;
    f.close = LibuvTcp::hostClose;
    f.shutdown = LibuvTcp::hostShutdown;
    f.destroy = LibuvTcp::hostDestroy;
    f.localPort = LibuvTcp::hostLocalPort;
    f.peerCount = LibuvTcp::hostPeerCount;
    f.entropy = CSystem::secureRandomBytesCallback;
    return NetWork::configureHost(f, LibuvTcp::hostDialOutputPending, 16U * 1024U * 1024U);
}

/** 仅借用现有公开测试证书，保留真实本机TLS及随机源。
@param [in] server 是否作为本机服务端。
@return TLS配置。
*/
static NetInterfaceTlsOptions ServerStopTls(bool server)
{
    NetInterfaceTlsOptions t = {};
    t.server = server ? 1 : 0; t.hostname = server ? nullptr : "localhost";
    static const uint8_t certificate[] = TEST_SRV_CRT_RSA_SHA256_PEM;
    static const uint8_t key[] = TEST_SRV_KEY_RSA_PEM;
    t.certificate = certificate;
    t.certificateSize = sizeof(certificate);
    t.privateKey = key;
    t.privateKeySize = sizeof(key);
    t.entropy = CSystem::secureRandomBytesCallback;
    t.handshakeTimeoutMs = 5000;
    return t;
}

int NetServerStopTest::child(bool node, bool unwind)
{
    ServerStopGate gate;
    if (!gate.configure() || ServerStopHost() != NI_OK)
    {
        return 1;
    }
    bool injected = false;
    try
    {
        std::unique_ptr<NetGatewayLocalServer> session;
        std::unique_ptr<NetGatewayNode> relay;
        int32_t started = NI_INVALID_STATE;
        if (node)
        {
            const std::string name = "node.0123456789abcdef0123456789abcdef";
            std::string key, request, certificate;
            const auto wipe = [](std::string* value)
            {
                NetInterface::wipe(value->empty() ? nullptr : reinterpret_cast<uint8_t*>(&(*value)[0]),
                    static_cast<uint32_t>(value->size()));
            };
            std::unique_ptr<std::string, decltype(wipe)> privateKey(&key, wipe);
            if (NetInterfaceCertificate::createRequest(name, CSystem::secureRandomBytesCallback, nullptr, key, request) != NI_OK ||
                NetGatewayAuthority::issueLocalIdentity(name, request, CSystem::secureRandomBytesCallback, nullptr, certificate) != NI_OK)
            {
                return 1;
            }
            relay.reset(new NetGatewayNode(name, certificate, key));
            started = relay->listen("127.0.0.1", 0, "127.0.0.1", 1);
        }
        else
        {
            session.reset(new NetGatewayLocalServer);
            NetGatewayServiceCredential credential = {};
            credential.m_product = 9;
            credential.m_secret[0] = 1;
            started = session->startLocal(ServerStopTls(true), std::vector<NetGatewayServiceCredential>(1, credential));
        }
        if (started != NI_OK || ProcessWork::instance().receiveBufferCount() == 0 || !gate.start())
        {
            std::printf("STOP_GATE_START result=%d\n", started);
            return 1;
        }
        if (unwind)
        {
            injected = true;
            throw std::runtime_error("server stop deliberate unwind");
        }
    }
    catch (const std::runtime_error&)
    {
        if (!injected)
        {
            throw;
        }
    }
    // 仅回收同步门自身创建的线程；不替被测析构清理接收器及回调。
    gate.release();
    ProcessWork& work = ProcessWork::instance();
    const bool passed = work.receiveBufferCount() == 0 && work.canStartExclusiveReceive() &&
        CTaskThreadManager::instance().count() == 0 && injected == unwind;
    std::printf("SERVER_STOP node=%d unwind=%d buffers=%d exclusive=%d threads=%d %s\n",
        node ? 1 : 0, unwind ? 1 : 0, work.receiveBufferCount(), work.canStartExclusiveReceive() ? 1 : 0,
        CTaskThreadManager::instance().count(), passed ? "PASS" : "FAIL");
    return passed ? 0 : 1;
}

int NetServerStopTest::run()
{
    bool passed = true;
    for (unsigned mode = 0; mode < 4; ++mode)
    {
        std::string output;
        std::string program = CSystem::currentExecutablePathUtf8();
        if (mode & 1)
        {
            program.erase(program.find_last_of("/\\") + 1);
            program += "NetServerLifetimeHost";
#ifdef _WIN32
            program += ".exe";
#endif
        }
        const std::vector<std::string> command = {program, "--server-stop-child",
            (mode & 1) ? "node" : "local", (mode & 2) ? "unwind" : "normal"};
        const int result = PlatformTest::runDesktopProcess(command, 15, output);
        std::printf("%s", output.c_str());
        passed = result == 0 && passed;
    }
    return passed ? 0 : 1;
}