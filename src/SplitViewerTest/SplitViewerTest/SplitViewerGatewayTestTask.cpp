#include "SplitViewerGatewayTestTask.h"
#include "../../SplitViewer/SplitViewer/SplitViewerRetireTask.h"
#include "SplitViewerDeviceInitTask.h"
#include "../../SplitViewer/SplitViewer/SplitViewerDeviceHelper.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include "CSystem/CSystemAPI.h"
#include <QDir>
#include <QFile>
#include <QLockFile>
#include <QProcess>
#include <QTextStream>

SplitViewerGatewayTestTask::SplitViewerGatewayTestTask(int32_t id, const QString& directory,
    int32_t gatewayPid, const QString& control) :
m_passed(false),
m_done(false),
m_id(id),
m_directory(directory),
m_gatewayPid(gatewayPid),
m_control(control),
m_exit(false)
{
    m_config.m_deviceHex = "1234567890abcdef1234567890abcdef";
    m_config.m_gatewayPid = gatewayPid;
}

void SplitViewerGatewayTestTask::stopTask()
{
    m_exit.store(true);
}

bool SplitViewerGatewayTestTask::wait(const std::function<bool()>& condition, uint32_t timeoutMs)
{
    const uint32_t start = CSystem::GetTickCount();
    while (!m_exit.load())
    {
        if (!m_first.state().m_stopped)
        {
            m_first.poll();
        }
        if (!m_second.state().m_stopped)
        {
            m_second.poll();
        }
        if (condition())
        {
            return true;
        }
        if (static_cast<uint32_t>(CSystem::GetTickCount() - start) >= timeoutMs)
        {
            break;
        }
        CSystem::sleepPrecise(g_gatewayTestConfig.m_stepMs);
    }
    return false;
}

bool SplitViewerGatewayTestTask::config()
{
    SplitViewerCoreGatewayConfig value;
    if (value.isValid())
    {
        return false;
    }
    value.m_deviceHex = m_config.m_deviceHex;
    if (!value.isValid())
    {
        return false;
    }
    value.m_maxChunk = 1024;
    value.m_maxRequests = 1;
    value.m_requestTimeoutMs = 1;
    if (!value.isValid())
    {
        return false;
    }
    value.m_maxChunk = 65536;
    value.m_maxRequests = 128;
    value.m_requestTimeoutMs = 60000;
    if (!value.isValid())
    {
        return false;
    }
    const uint32_t chunks[] = {0, 1023, 65537, 1048576};
    for (uint32_t chunk : chunks)
    {
        SplitViewerCoreGatewayConfig invalid = value;
        invalid.m_maxChunk = chunk;
        if (invalid.isValid())
        {
            return false;
        }
    }
    SplitViewerCoreGatewayConfig invalid = value;
    invalid.m_maxRequests = 129;
    if (invalid.isValid())
    {
        return false;
    }
    invalid = value;
    invalid.m_gatewayPid = -1;
    if (invalid.isValid())
    {
        return false;
    }
    invalid = value;
    invalid.m_prepareRetryMs = invalid.m_prepareTimeoutMs + 1;
    if (invalid.isValid())
    {
        return false;
    }
    const uint32_t invalidTimeouts[] = {0, 60001};
    for (uint32_t timeout : invalidTimeouts)
    {
        invalid = value;
        invalid.m_requestTimeoutMs = timeout;
        if (invalid.isValid())
        {
            return false;
        }
        invalid = value;
        invalid.m_closeTimeoutMs = timeout;
        if (invalid.isValid())
        {
            return false;
        }
    }
    invalid = value;
    invalid.m_handshakeTimeoutMs = 99;
    if (invalid.isValid())
    {
        return false;
    }
    invalid = value;
    invalid.m_productId = 0;
    if (invalid.isValid())
    {
        return false;
    }
    const std::string identities[] = {"", std::string(32, '0'), std::string(32, 'G'),
        "1234567890abcdef1234567890abcde", "1234567890ABCDEF1234567890ABCDEF"};
    for (const auto& identity : identities)
    {
        invalid = value;
        invalid.m_deviceHex = identity;
        if (invalid.isValid())
        {
            return false;
        }
    }
    return true;
}

bool SplitViewerGatewayTestTask::release(SplitViewerCoreGatewayClient& client)
{
    client.close();
    const uint32_t start = CSystem::GetTickCount();
    // 收尾不重置取消标志，停止请求也不能跳过已取得资源
    while (!client.uninit() &&
        static_cast<uint32_t>(CSystem::GetTickCount() - start) < m_config.m_closeTimeoutMs)
    {
        client.poll();
        CSystem::sleepPrecise(g_gatewayTestConfig.m_stepMs);
    }
    return client.uninit();
}

bool SplitViewerGatewayTestTask::lifecycle()
{
    uint64_t request = 9;
    const uint8_t byte = 1;
    if (m_first.poll() != NI_INVALID_STATE || m_first.begin(40002, 100, request) != NI_INVALID_STATE ||
        request != 0 || m_first.post(1, &byte, 1) != NI_INVALID_STATE || !m_first.uninit())
    {
        return false;
    }
    m_config.m_gatewayPid = INT32_MAX;
    for (uint32_t round = 0; round < 4; ++round)
    {
        if (m_first.init(m_config, m_firstProbe.callbacks()) != NI_OK ||
            m_first.init(m_config, m_firstProbe.callbacks()) != NI_INVALID_STATE)
        {
            return false;
        }
        m_first.poll();
        if (!release(m_first) || m_first.state().m_ready || !m_first.state().m_stopped)
        {
            return false;
        }
    }
    return !m_firstProbe.m_bad.load();
}

bool SplitViewerGatewayTestTask::connect(SplitViewerCoreGatewayClient& client, SplitViewerGatewayTestProbe& probe)
{
    if (client.init(m_config, probe.callbacks()) != NI_OK)
    {
        return false;
    }
    return wait(
        /** 必须实际完成目标TLS及应用握手
        @return 真实ready且无错误回调为true
        */
        [&client, &probe]()
        {
            return client.state().m_ready && probe.m_generation.load() != 0;
        },
        g_gatewayTestConfig.m_timeoutMs) && !probe.m_bad.load();
}

bool SplitViewerGatewayTestTask::echo(SplitViewerCoreGatewayClient& client,
    SplitViewerGatewayTestProbe& probe, uint8_t marker)
{
    uint64_t request = 0;
    if (client.begin(ACCOUNT_QUERY_CHANNELS, 5000, request) != NI_OK)
    {
        return false;
    }
    std::vector<uint8_t> input(g_gatewayTestConfig.m_bodyBytes);
    for (size_t index = 0; index < input.size(); ++index)
    {
        input[index] = static_cast<uint8_t>((index * 17 + request) % 251);
    }
    input[0] = marker;
    const auto expected = input;
    const uint64_t generation = client.state().m_generation;
    if (client.post(request, input.data(), static_cast<uint32_t>(input.size())) != NI_OK)
    {
        return false;
    }
    input.assign(input.size(), 0);
    SplitViewerGatewayTestReply reply;
    return wait(
        /** 取本次原号唯一终态，不能用最近错误码代替
        @return 本号实际到达为true
        */
        [&probe, request, &reply]()
        {
            return probe.take(request, reply);
        }, g_gatewayTestConfig.m_timeoutMs) &&
        reply.m_request == request && reply.m_generation == generation && reply.m_product == 102 &&
        reply.m_operation == ACCOUNT_QUERY_CHANNELS && reply.m_status == NI_RPC_SUCCESS &&
        reply.m_bytes == expected && !probe.m_bad.load();
}

bool SplitViewerGatewayTestTask::cancel()
{
    if (!connect(m_first, m_firstProbe))
    {
        return false;
    }
    for (uint32_t round = 0; round < g_gatewayTestConfig.m_cancelRounds; ++round)
    {
        for (uint32_t mode = 0; mode < 2; ++mode)
        {
            uint64_t request = 0;
            const uint8_t input[] = {0xdd, static_cast<uint8_t>(round), static_cast<uint8_t>(mode)};
            if (m_first.begin(ACCOUNT_QUERY_CHANNELS, mode == 0 ? 5000 : 80, request) != NI_OK ||
                m_first.post(request, input, sizeof(input)) != NI_OK ||
                (mode == 0 && m_first.cancel(request) != NI_OK))
            {
                return false;
            }
            SplitViewerGatewayTestReply reply;
            if (!wait(
                /** 等指定取消/期限的实际终态
                @return 本号已完成为true
                */
                [this, request, &reply]()
                {
                    return m_firstProbe.take(request, reply);
                },
                g_gatewayTestConfig.m_timeoutMs) || reply.m_status != (mode == 0 ? NI_RPC_CANCELLED : NI_RPC_TIMEOUT))
            {
                return false;
            }
        }
        if (!echo(m_first, m_firstProbe, static_cast<uint8_t>(round)))
        {
            return false;
        }
    }
    // 完整观察迟到回复窗口；持续推进以确认旧结果不会再次交付
    const uint32_t observed = CSystem::GetTickCount();
    return wait(
        /** 工具最大延后700毫秒，观察到1000毫秒后结束
        @return 完整迟到窗口已结束为true
        */
        [observed]()
        {
            return static_cast<uint32_t>(CSystem::GetTickCount() - observed) >= 1000;
        }, 2000) &&
        !m_firstProbe.m_bad.load();
}

bool SplitViewerGatewayTestTask::recovery()
{
    if (m_control.isEmpty() || !connect(m_first, m_firstProbe) || !echo(m_first, m_firstProbe, 1))
    {
        return false;
    }
    const uint64_t generation = m_first.state().m_generation;
    uint64_t request = 0;
    const uint8_t bytes[] = {0xee, 1, 2};
    if (m_first.begin(ACCOUNT_QUERY_CHANNELS, 10000, request) != NI_OK ||
        m_first.post(request, bytes, sizeof(bytes)) != NI_OK)
    {
        return false;
    }
    // 给真实待发链一次推进，不以它证明远端已经执行
    m_first.poll();
    QFile restart(QDir(m_control).filePath(QStringLiteral("restart.request")));
    if (restart.exists() || !restart.open(QIODevice::WriteOnly) || restart.write("102") != 3)
    {
        return false;
    }
    restart.close();
    SplitViewerGatewayTestReply reply;
    if (!wait(
        /** 原号必须真实失败并且新的握手完成，传输恢复不能算旧业务成功
        @return 新代ready为true
        */
        [this, generation]()
        {
            return m_first.state().m_ready && m_first.state().m_generation > generation;
        },
        g_gatewayTestConfig.m_recoveryTimeoutMs) || !m_firstProbe.take(request, reply) ||
        reply.m_status == NI_RPC_SUCCESS || m_firstProbe.m_closed.load() == 0)
    {
        return false;
    }
    return echo(m_first, m_firstProbe, 2) && !m_firstProbe.m_bad.load();
}

bool SplitViewerGatewayTestTask::checkRegistration(bool bound) const
{
    const uint32_t pid = CSystem::currentProcessPid();
    uint64_t birth = 0;
    if (!CSystem::processIdentity(pid, birth))
    {
        return false;
    }
    const QDir hosts(QString::fromLocal8Bit(qgetenv("GATEWAY_TEST_HOSTS")));
    QString guard = hosts.absoluteFilePath(QStringLiteral("NetClientManagerGuard1.2"));
#ifdef Q_OS_WIN
    guard += QStringLiteral(".exe");
#endif
    QProcess query;
    query.start(guard, QStringList() << QStringLiteral("--ticket") <<
        QStringLiteral("--business-pid=%1").arg(pid) << QStringLiteral("--business-identity=%1").arg(birth));
    if (!query.waitForFinished(g_gatewayTestConfig.m_timeoutMs) || query.exitStatus() != QProcess::NormalExit)
    {
        return false;
    }
    const QByteArray receipt = query.readAllStandardOutput().trimmed();
    const QByteArray prefix("CLIENT_GATEWAY_TICKET ticket=");
    bool valid = false;
    const qulonglong ticket = receipt.mid(prefix.size()).toULongLong(&valid);
    return bound ? query.exitCode() == 0 && receipt.startsWith(prefix) && valid && ticket > 0 :
        query.exitCode() == 1 && receipt.isEmpty();
}

bool SplitViewerGatewayTestTask::isolation()
{
    const QString deviceFile = QDir(m_directory).absoluteFilePath(QStringLiteral("device.ini"));
    uint32_t ids[2] = {0, 0};
    const std::shared_ptr<SplitViewerDeviceInitTask> tasks[] = {
        std::make_shared<SplitViewerDeviceInitTask>(deviceFile), std::make_shared<SplitViewerDeviceInitTask>(deviceFile)};
    bool prepared = true;
    try
    {
        for (size_t index = 0; index < 2; ++index)
        {
            ids[index] = CTaskThreadManager::instance().init();
            const auto executor = CTaskThreadManager::instance().getThreadInterface(ids[index]);
            if (!executor)
            {
                prepared = false;
                break;
            }
            if (!executor->tryPostTaskResult(tasks[index]).m_committed)
            {
                prepared = false;
                break;
            }
        }
        prepared = prepared && wait(
            /** 两个真实CTask并发初始化同一自产设备文件
            @return 全部完成为true
            */
            [&tasks]()
            {
                return tasks[0]->m_done.load() && tasks[1]->m_done.load();
            }, 4000);
    }
    catch (...)
    {
        prepared = false;
    }
    for (size_t index = 0; index < 2; ++index)
    {
        tasks[index]->stopTask();
        if (ids[index] != 0)
        {
            SplitViewerRetireTask::retireThread(ids[index], g_gatewayTestConfig.m_stepMs);
        }
    }
    if (!prepared || !tasks[0]->m_passed || !tasks[1]->m_passed || tasks[0]->m_device != tasks[1]->m_device ||
        !SplitViewerCoreGatewayConfig::isDeviceValid(tasks[0]->m_device))
    {
        return false;
    }
    QLockFile lock(deviceFile + QStringLiteral(".lock"));
    std::string output = "unchanged";
    QString error;
    if (!lock.tryLock(0) || !SplitViewerDeviceHelper::loadOrCreate(deviceFile, output, error) || output != tasks[0]->m_device)
    {
        return false;
    }
    lock.unlock();
    output = "unchanged";
    QFile damaged(deviceFile);
    if (!damaged.open(QIODevice::WriteOnly | QIODevice::Truncate) || damaged.write("[device]\nid=invalid\n") != 20)
    {
        return false;
    }
    damaged.close();
    if (SplitViewerDeviceHelper::loadOrCreate(deviceFile, output, error) || output != "unchanged" ||
        !damaged.open(QIODevice::ReadOnly) || damaged.readAll() != QByteArray("[device]\nid=invalid\n"))
    {
        return false;
    }
    damaged.close();
    // 已有普通文件不能成为父目录，失败不能替换调用者设备标识
    if (SplitViewerDeviceHelper::loadOrCreate(deviceFile + QStringLiteral("/child.ini"), output, error) ||
        output != "unchanged" || error.isEmpty())
    {
        return false;
    }
    if (!connect(m_first, m_firstProbe))
    {
        return false;
    }
    m_config.m_deviceHex = "abcdef1234567890abcdef1234567890";
    if (!connect(m_second, m_secondProbe))
    {
        return false;
    }
    for (uint32_t round = 0; round < g_gatewayTestConfig.m_requests; ++round)
    {
        if (!echo(m_first, m_firstProbe, 3) || !echo(m_second, m_secondProbe, 4))
        {
            return false;
        }
    }
    if (!release(m_first) || !m_second.state().m_ready || !echo(m_second, m_secondProbe, 5))
    {
        return false;
    }
    return m_gatewayPid != 0 || (checkRegistration(true) && release(m_second) && checkRegistration(false));
}

void SplitViewerGatewayTestTask::doTask()
{
    try
    {
        if (m_id == 235)
        {
            m_passed = config();
        }
        else if (m_id == 236)
        {
            m_passed = lifecycle();
        }
        else if (m_id == 237)
        {
            m_passed = connect(m_first, m_firstProbe);
            if (m_passed)
            {
                // 超过产品预算仍小于协议预算；只能拒绝本请求，不能断开整项服务
                const uint64_t generation = m_first.state().m_generation;
                uint64_t request = 0;
                const std::vector<uint8_t> oversized(9000, 0x41);
                SplitViewerGatewayTestReply reply;
                m_passed = m_first.begin(ACCOUNT_QUERY_CHANNELS, 5000, request) == NI_OK &&
                    m_first.post(request, oversized.data(), static_cast<uint32_t>(oversized.size())) == NI_OK &&
                    wait(
                        /** 等本号明确拒绝，随后仍须保持同一健康代次
                        @return 本号真实终态到达为true
                        */
                        [this, request, &reply]()
                        {
                            return m_firstProbe.take(request, reply);
                        },
                        g_gatewayTestConfig.m_timeoutMs) && reply.m_status == NI_RPC_FAILED && reply.m_bytes.empty() &&
                    m_first.state().m_ready && m_first.state().m_generation == generation;
            }
            for (uint32_t round = 0; m_passed && round < g_gatewayTestConfig.m_requests; ++round)
            {
                m_passed = echo(m_first, m_firstProbe, static_cast<uint8_t>(round));
            }
        }
        else if (m_id == 238)
        {
            m_passed = cancel();
        }
        else if (m_id == 239)
        {
            m_passed = recovery();
        }
        else if (m_id == 240)
        {
            m_passed = isolation();
        }
    }
    catch (...)
    {
        m_passed = false;
    }
    // 测试失败也回收实际句柄，不能因短路跳过第二实例
    const bool first = release(m_first);
    const bool second = release(m_second);
    m_passed = m_passed && first && second && !m_firstProbe.m_bad.load() && !m_secondProbe.m_bad.load();
    QFile evidence(QDir(m_directory).filePath(QStringLiteral("gateway-result.txt")));
    if (evidence.open(QIODevice::WriteOnly | QIODevice::Text))
    {
        QTextStream stream(&evidence);
        stream << "case=" << m_id << " pass=" << m_passed << " fixturePid=" << m_gatewayPid << "\n";
        stream << "closed=" << m_firstProbe.m_closed.load() << "," << m_secondProbe.m_closed.load() << "\n";
        stream << "AccountServer=NOT_RUN\n";
    }
    else
    {
        m_passed = false;
    }
    m_done.store(true);
}
