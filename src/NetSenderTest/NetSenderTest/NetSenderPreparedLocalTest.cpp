#include "NetSenderPreparedLocalTest.h"
#include "NetSenderTlsCase.h"
#include "../../NetGatewayTest/NetGatewayTest/NetTestTlsCertificateData.h"
#include "CStringManager/CStringManagerAPI.h"
#include <algorithm>
#include <functional>
#include <cstdio>
#include <cstring>
#include <stdexcept>

// 双方独立比较固定二进制内容，含NUL和最高位，不能依赖字符串长度
static const uint8_t kPreparedBytes[] = {0, 128, 255, 0, 42, 19, 7};

/** 普通失败报告，不主动崩溃
@param [in] passed,text 独立判定与诊断
*/
static void PreparedCheck(bool passed, const char* text)
{
    if (!passed) { throw std::runtime_error(text); }
}

/** 推进真实IPC/TLS到可观察结果；等待上限不作为成功条件
@param [in] ready,text 实际观察谓词与超时诊断
*/
static void PreparedUntil(const std::function<bool()>& ready, const char* text)
{
    const uint64_t begin = CSystem::monotonicMilliseconds();
    while (!ready())
    {
        PreparedCheck(CSystem::monotonicMilliseconds() - begin < 10000, text);
        CSystem::Sleep(1);
    }
}

SenderPreparedReceiver::SenderPreparedReceiver(NetSenderLocalInbox& inbox)
{
    ProcessWork& work = NetSender::backend().processWork();
    PreparedCheck(work.addProcessReceiveCallback(&inbox), "prepared register inbox");
    if (!work.initReceive(kNetSenderLocalReceiveBytes, 16))
    {
        work.uninitReceive();
        throw std::runtime_error("prepared start inbox");
    }
}

SenderPreparedReceiver::~SenderPreparedReceiver()
{
    NetSender::backend().processWork().uninitReceive();
}

SenderPreparedLocalProbe::SenderPreparedLocalProbe(int32_t pid) :
m_echo(nullptr), m_pid(pid), m_peer(0), m_ready(0), m_frames(0), m_closed(0), m_failed(false)
{
}
void SenderPreparedLocalProbe::onLocalReady(uint64_t peer, int32_t pid)
{
    m_failed = peer == 0 || pid != m_pid || m_closed != 0 || m_ready != 0 || m_failed;
    m_peer = peer;
    ++m_ready;
}
bool SenderPreparedLocalProbe::onLocalFrame(uint64_t peer, const NetInterfaceFrame& frame)
{
    ++m_frames;
    m_failed = peer != m_peer || m_ready != 1 || m_closed != 0 || m_frames != 1 ||
        frame.m_kind != NI_EVENT || frame.m_productId != 7 || frame.m_messageType != 0x7354 ||
        frame.m_requestId != UINT64_C(0x0102030405060708) || frame.m_payloadSize != sizeof(kPreparedBytes) ||
        frame.m_payload == nullptr || (frame.m_payload && frame.m_payloadSize == sizeof(kPreparedBytes) &&
        std::memcmp(frame.m_payload, kPreparedBytes, sizeof(kPreparedBytes)) != 0) || m_failed;
    if (!m_failed && m_echo && m_echo->send(peer, frame) != NI_OK) { m_failed = true; }
    return true;
}
void SenderPreparedLocalProbe::onLocalClosed(uint64_t peer, int32_t reason)
{
    ++m_closed;
    // Local.close发送IPC的END；并未发送TLS close_notify，远端必须识别为TLS截断。
    const int32_t expectedReason = m_echo ? NET_INTERFACE_TLS_TRUNCATED : NI_OK;
    if (peer != m_peer || reason != expectedReason || m_closed != 1 || m_ready != 1 || m_frames != 1)
    {
        std::fprintf(stderr, "PREPARED_CLOSE peer=%llu expected=%llu reason=%d ready=%u frames=%u closed=%u\n",
            static_cast<unsigned long long>(peer), static_cast<unsigned long long>(m_peer),
            reason, m_ready, m_frames, m_closed);
    }
    m_failed = peer != m_peer || reason != expectedReason || m_closed != 1 || m_ready != 1 || m_frames != 1 || m_failed;
}

int SenderPreparedLocalChild(int32_t parent)
{
    PreparedCheck(parent > 0 && parent != static_cast<int32_t>(CSystem::currentProcessPid()), "prepared child parent");
    NetSenderLocalInbox inbox;
    SenderPreparedReceiver receiver(inbox);
    SenderPreparedLocalProbe untouched(parent);
    const uint8_t authority[] = TEST_CA_CRT_RSA_SHA256_PEM;
    NetInterfaceTlsOptions options = {};
    options.authority = authority; options.authoritySize = sizeof(authority);
    options.hostname = "localhost"; options.entropy = CSystem::secureRandomBytesCallback;
    options.handshakeTimeoutMs = 5000;
    LockFreeHashMapPoolConfig pools;
    pools.initialCapacity = 0; pools.maximumCapacity = 0;
    {
        NetSenderLocal zero(inbox);
        uint64_t peer = 91;
        PreparedCheck(zero.configurePeerPool(pools) == NI_OK &&
            zero.prepareConnect(options, &untouched) == NI_OK, "prepared zero pool accepted");
        PreparedCheck(zero.connectPrepared(parent, peer) == NI_LIMIT_EXCEEDED && peer == 0 &&
            zero.peerCount() == 0, "prepared zero pool physical refusal");
        peer = 91;
        PreparedCheck(zero.connectPrepared(parent, peer) == NI_INVALID_STATE && peer == 0,
            "prepared rejected physical attempt was not consumed");
        zero.poll(); zero.shutdown(); zero.poll();
        PreparedCheck(!inbox.active() && untouched.m_ready == 0 && untouched.m_frames == 0 &&
            untouched.m_closed == 0 && !untouched.m_failed, "prepared rejected attempt notified listener");
    }
    SenderPreparedLocalProbe observer(parent);
    {
        NetSenderLocal local(inbox);
        pools.initialCapacity = 1; pools.maximumCapacity = 1;
        PreparedCheck(local.configurePeerPool(pools) == NI_OK, "prepared single physical slot");
        uint64_t peer = 91;
        PreparedCheck(local.connectPrepared(parent, peer) == NI_INVALID_STATE && peer == 0, "prepared before prepare");
        {
            std::vector<uint8_t> dynamicAuthority(authority, authority + sizeof(authority));
            std::string hostname("localhost");
            options.authority = dynamicAuthority.data();
            options.hostname = hostname.c_str();
            PreparedCheck(local.prepareConnect(options, &observer) == NI_OK && inbox.active() &&
                local.peerCount() == 0, "prepared dynamic TLS");
            std::fill(dynamicAuthority.begin(), dynamicAuthority.end(), uint8_t(0));
            hostname.assign(hostname.size(), 'x');
        }
        // 源容器已销毁；之后TLS握手和证书主机名检查必须只使用准备时的自有副本。
        for (int32_t invalid : {-1, 0, static_cast<int32_t>(CSystem::currentProcessPid())})
        {
            peer = 91;
            PreparedCheck(local.connectPrepared(invalid, peer) == NI_INVALID_ARGUMENT && peer == 0 &&
                local.peerCount() == 0 && observer.m_ready == 0, "prepared invalid pid consumed admission");
        }
        PreparedCheck(local.connectPrepared(parent, peer) == NI_OK && peer != 0, "prepared actual physical connect");
        const uint64_t accepted = peer;
        peer = 91;
        PreparedCheck(local.connectPrepared(parent, peer) == NI_INVALID_STATE && peer == 0,
            "prepared physical connect repeated");
        /** 只以实际TLS就绪通知作为准备副本可用的证明 */
        PreparedUntil([&]() {
            local.poll();
            PreparedCheck(!observer.m_failed && observer.m_closed == 0, "prepared TLS handshake failed");
            return observer.m_ready == 1;
        }, "prepared TLS ready deadline");
        PreparedCheck(observer.m_peer == accepted && local.peerCount() == 1, "prepared actual peer identity");
        const NetInterfaceFrame message = {7, UINT64_C(0x0102030405060708), 0x7354,
            NI_EVENT, sizeof(kPreparedBytes), kPreparedBytes};
        PreparedCheck(local.send(accepted, message) == NI_OK, "prepared binary event send");
        /** 持续推进到逐字节验证过的唯一回显 */
        PreparedUntil([&]() {
            local.poll();
            PreparedCheck(!observer.m_failed && observer.m_closed == 0, "prepared response corrupted");
            return observer.m_frames == 1;
        }, "prepared actual echo deadline");
        local.close(accepted, NI_OK);
        /** 异步关闭以真实唯一通知为终点 */
        PreparedUntil([&]() { local.poll(); return observer.m_closed != 0; }, "prepared close deadline");
        local.shutdown();
        peer = 91;
        PreparedCheck(local.connectPrepared(parent, peer) == NI_INVALID_STATE && peer == 0 &&
            observer.m_closed == 1 && !observer.m_failed && !inbox.active(), "prepared terminal ownership");
    }
    // 同一收件箱可由全新实例接管；失败和完成的旧实例均不能遗留占用。
    options.authority = authority; options.hostname = "localhost";
    NetSenderLocal reuse(inbox);
    PreparedCheck(reuse.prepareConnect(options, &untouched) == NI_OK && inbox.active(), "prepared inbox reusable");
    reuse.shutdown(); reuse.poll();
    PreparedCheck(!inbox.active() && untouched.m_ready == 0 && untouched.m_frames == 0 &&
        untouched.m_closed == 0, "prepared late callback after cleanup");
    std::puts("PREPARED_LOCAL_CHILD zero_pool=1 one_pool=1 dynamic_TLS=1 single_use=1 binary_echo=1");
    return 0;
}

int SenderPreparedLocal()
{
    NetSenderLocalInbox inbox;
    SenderPreparedReceiver receiver(inbox);
    SenderPreparedLocalProbe observer(0);
    NetSenderLocal local(inbox);
    observer.m_echo = &local;
    const NetInterfaceTlsOptions options = SenderTlsServer::options();
    PreparedCheck(local.listen(options, &observer, 1) == NI_OK, "prepared parent TLS listener");
    const std::string directory = CSystem::canonicalPathUtf8(".", true, true);
    const std::string token = CSystem::uuid(0);
    PreparedCheck(!directory.empty() && !token.empty(), "prepared owned log directory");
    const std::string log = CSystem::joinPath(directory, "NetSenderPrepared-" + token + ".log");
    NetTestProcess process;
    PreparedCheck(process.start(CSystem::currentExecutablePathUtf8(),
        {"--prepared-local-child", std::to_string(CSystem::currentProcessPid())}, log), "prepared own child start");
    observer.m_pid = static_cast<int32_t>(process.pid());
    bool passed = false;
    int32_t code = -1;
    try
    {
        /** 监听真实IPC/TLS并观察实际子进程退出，不能以输出文本替代业务回调 */
        PreparedUntil([&]() {
            local.poll();
            PreparedCheck(!observer.m_failed, "prepared parent unexpected peer or binary payload");
            const int status = process.poll(code);
            PreparedCheck(status >= 0, "prepared child monitor failed");
            return status == 1 && observer.m_closed != 0;
        }, "prepared parent child deadline");
        passed = code == 0 && process.waitTree(1000) == 1 && observer.m_ready == 1 &&
            observer.m_frames == 1 && observer.m_closed == 1 && !observer.m_failed;
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "PREPARED_LOCAL failure: %s\n", error.what());
    }
    const bool stopped = process.terminateTree();
    std::string output;
    const bool read = process.output(output);
    if (!output.empty()) { std::fputs(output.c_str(), stderr); }
    local.shutdown(); local.poll();
    const bool removed = CSystem::deleteFile(CStringManager::Utf8ToUnicode(log));
    PreparedCheck(passed && stopped && read && removed, "prepared real process verification or cleanup failed");
    std::puts("PREPARED_LOCAL_PARENT ready=1 binary_frames=1 closed=1");
    return 0;
}