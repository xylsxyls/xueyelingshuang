#include "NetSenderPreparedLinkCase.h"
#include "CStringManager/CStringManagerAPI.h"
#include <algorithm>
#include <functional>

// 身份声明及业务正文分别固定，均含零和最高位，避免字符串比较误通过
static const uint8_t kPreparedClaims[] = {0, 255, 129, 7, 0, 42};
static const uint8_t kPreparedLinkBytes[] = {3, 0, 241, 17, 0, 128, 63};

/** 将失败作为普通可报告异常交给测试宿主
@param [in] condition,message 独立判定与诊断
*/
static void PreparedLinkCheck(bool condition, const char* message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

/** 推进至真实可观察状态；超过十秒只判失败
@param [in] ready,message 带收发推进的谓词与超时诊断
*/
static void PreparedLinkUntil(const std::function<bool()>& ready, const char* message)
{
    const uint64_t start = CSystem::monotonicMilliseconds();
    while (!ready())
    {
        PreparedLinkCheck(CSystem::monotonicMilliseconds() - start < 10000, message);
        CSystem::Sleep(1);
    }
}

/** 生成真实签名NODE的配置；固定声明借用测试常量
@param [in,out] identity 本场景借用身份
@param [in] server true监听，false连接
@return 使用系统随机源的完整配置
*/
static NetInterfaceLinkOptions PreparedLinkOptions(NetInterfaceLinkTestIdentity& identity, bool server)
{
    NetInterfaceLinkOptions options = identity.options(true);
    options.m_tls.server = server ? 1 : 0;
    options.m_peerRoles = server ? 1U << NI_LINK_NODE : 0;
    options.m_claims = kPreparedClaims;
    options.m_claimsSize = sizeof(kPreparedClaims);
    options.m_tls.entropy = CSystem::secureRandomBytesCallback;
    options.m_tls.entropyContext = nullptr;
    return options;
}

/** 生成独立控制帧
@param [in] second 是否为停止后不应再交付的第二条
@return 借用静态正文的帧
*/
static NetInterfaceFrame PreparedLinkControl(bool second = false)
{
    NetInterfaceFrame frame = {};
    frame.m_kind = NI_EVENT;
    frame.m_productId = 0;
    frame.m_messageType = second ? 0x7319 : 0x7318;
    frame.m_requestId = UINT64_C(0x0102030405060708);
    frame.m_payload = kPreparedLinkBytes;
    frame.m_payloadSize = sizeof(kPreparedLinkBytes);
    return frame;
}

/** 生成透明二进制记录
@param [in] second 是否为停止后不应再交付的第二条
@return 借用静态正文的记录
*/
static NetInterfaceTunnelRecord PreparedLinkRecord(bool second = false)
{
    NetInterfaceTunnelRecord record = {};
    record.m_kind = NI_TUNNEL_BYTES;
    record.m_product = 7;
    record.m_channel = second ? UINT64_C(0x0102030405060709) : UINT64_C(0x0102030405060708);
    record.m_data = kPreparedLinkBytes;
    record.m_size = sizeof(kPreparedLinkBytes);
    return record;
}

SenderPreparedLinkProbe::SenderPreparedLinkProbe(const NetInterfaceLinkTestIdentity& identity,
    bool server, uint32_t mode) :
m_identity(&identity), m_link(nullptr), m_transport(nullptr), m_server(server), m_mode(mode),
m_peer(0), m_ready(0), m_controls(0), m_records(0), m_closed(0), m_rejectedClosed(0),
m_inCallback(false), m_failed(false)
{

}

void SenderPreparedLinkProbe::onLinkReady(uint64_t peer, const NetInterfaceLinkPeer& identity)
{
    ++m_ready;
    m_peer = peer;
    // 连接方NODE证明包含claims；监听方身份通过TLS认证，接收的服务器身份不包含反向claims。
    const uint32_t expectedClaims = m_server ? sizeof(kPreparedClaims) : 0;
    m_failed = m_failed || peer == 0 || m_ready != 1 || m_closed != 0 ||
        identity.m_role != NI_LINK_NODE || !identity.m_name || identity.m_name != m_identity->m_name ||
        identity.m_certificateSize != m_identity->m_certificate.size() || !identity.m_certificate ||
        (identity.m_certificate && identity.m_certificateSize == m_identity->m_certificate.size() &&
        std::memcmp(identity.m_certificate, m_identity->m_certificate.data(), identity.m_certificateSize) != 0) ||
        identity.m_claimsSize != expectedClaims || (expectedClaims != 0 && !identity.m_claims) ||
        (expectedClaims != 0 && identity.m_claims && identity.m_claimsSize == sizeof(kPreparedClaims) &&
        std::memcmp(identity.m_claims, kPreparedClaims, sizeof(kPreparedClaims)) != 0);
    if (m_failed)
    {
        std::fprintf(stderr, "PREPARED_LINK_IDENTITY server=%d peer=%llu role=%u name_equal=%d certificate=%u/%u claims=%u/%u\n",
            int(m_server), static_cast<unsigned long long>(peer), identity.m_role,
            int(identity.m_name && identity.m_name == m_identity->m_name), identity.m_certificateSize,
            static_cast<unsigned>(m_identity->m_certificate.size()), identity.m_claimsSize,
            static_cast<unsigned>(expectedClaims));
    }
    if (m_transport && (peer != 1 || m_mode == 1))
    {
        m_failed = m_failed || peer != 1;
        if (m_mode == 1)
        {
            m_inCallback = true;
            stop();
            m_inCallback = false;
        }
    }
    if (m_server && m_link && m_mode == 2)
    {
        m_failed = m_link->sendControl(peer, PreparedLinkControl()) != NI_OK ||
            m_link->sendControl(peer, PreparedLinkControl(true)) != NI_OK || m_failed;
    }
    if (m_server && m_link && m_mode == 3)
    {
        m_failed = m_link->sendRecord(peer, PreparedLinkRecord()) != NI_OK ||
            m_link->sendRecord(peer, PreparedLinkRecord(true)) != NI_OK || m_failed;
    }
}

bool SenderPreparedLinkProbe::onLinkControl(uint64_t peer, const NetInterfaceFrame& frame)
{
    ++m_controls;
    m_failed = m_failed || peer != m_peer || m_ready != 1 || m_closed != 0 || m_controls != 1 ||
        frame.m_kind != NI_EVENT || frame.m_productId != 0 || frame.m_messageType != 0x7318 ||
        frame.m_requestId != UINT64_C(0x0102030405060708) ||
        frame.m_payloadSize != sizeof(kPreparedLinkBytes) || !frame.m_payload ||
        (frame.m_payload && frame.m_payloadSize == sizeof(kPreparedLinkBytes) &&
        std::memcmp(frame.m_payload, kPreparedLinkBytes, sizeof(kPreparedLinkBytes)) != 0);
    if (m_server && m_mode == 0 && m_link)
    {
        m_failed = m_link->sendControl(peer, frame) != NI_OK || m_failed;
    }
    if (m_transport && m_mode == 2)
    {
        m_inCallback = true;
        stop();
        m_inCallback = false;
    }
    return true;
}

bool SenderPreparedLinkProbe::onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& record)
{
    ++m_records;
    m_failed = m_failed || peer != m_peer || m_ready != 1 || m_closed != 0 || m_records != 1 ||
        record.m_kind != NI_TUNNEL_BYTES || record.m_product != 7 ||
        record.m_channel != UINT64_C(0x0102030405060708) ||
        record.m_size != sizeof(kPreparedLinkBytes) || !record.m_data ||
        (record.m_data && record.m_size == sizeof(kPreparedLinkBytes) &&
        std::memcmp(record.m_data, kPreparedLinkBytes, sizeof(kPreparedLinkBytes)) != 0);
    if (m_server && m_mode == 0 && m_link)
    {
        m_failed = m_link->sendRecord(peer, record) != NI_OK || m_failed;
    }
    if (m_transport && m_mode == 3)
    {
        m_inCallback = true;
        stop();
        m_inCallback = false;
    }
    return true;
}

void SenderPreparedLinkProbe::onLinkClosed(uint64_t peer, int32_t reason)
{
    if (m_server && peer != m_peer && m_mode == 0)
    {
        // 认证池零容量可在原始OPEN已发布后撤销；不能将此未认证关闭算业务成功。
        ++m_rejectedClosed;
        m_failed = m_failed || m_rejectedClosed > 1 || reason >= 0;
        return;
    }
    ++m_closed;
    if (!m_server && (m_ready != 1 || (m_transport && reason != NI_CANCELLED)))
    {
        std::fprintf(stderr, "PREPARED_LINK_CLOSE peer=%llu expected=%llu reason=%d ready=%u\n",
            static_cast<unsigned long long>(peer), static_cast<unsigned long long>(m_peer), reason, m_ready);
    }
    m_failed = m_failed || peer != m_peer || m_closed != 1 || m_ready != 1 || m_inCallback;
    if (m_transport)
    {
        m_failed = m_failed || peer != 1 || reason != NI_CANCELLED;
        m_transport->shutdown();
        if (m_mode == 5)
        {
            throw std::runtime_error("prepared gateway close callback");
        }
    }
    else if (!m_server)
    {
        m_failed = m_failed || reason != NI_OK;
    }
}

void SenderPreparedLinkProbe::stop()
{
    if (!m_transport)
    {
        m_failed = true;
        return;
    }
    m_transport->shutdown();
    m_failed = m_failed || m_transport->sendControl(m_peer, PreparedLinkControl()) != NI_INVALID_STATE ||
        m_transport->sendRecord(m_peer, PreparedLinkRecord()) != NI_INVALID_STATE ||
        m_transport->outputState(m_peer) != NI_INVALID_STATE ||
        (m_inCallback && m_closed != 0);
}

void SenderPreparedLinkCase::prepared(NetSenderLocalInbox& inbox,
    NetInterfaceLinkTestIdentity& identity, int32_t parent)
{
    const NetInterfaceLinkOptions original = PreparedLinkOptions(identity, false);
    LockFreeHashMapPoolConfig pool;
    pool.initialCapacity = 0;
    pool.maximumCapacity = 0;
    SenderPreparedLinkProbe rejected(identity, false, 0);
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        NetSenderLink limited(inbox);
        PreparedLinkCheck((slot == 0 ? limited.configurePeerPool(pool) :
            limited.configureRawPeerPool(pool)) == NI_OK, "prepared link zero pool config");
        uint64_t peer = 91;
        PreparedLinkCheck(limited.prepareConnect(original, &rejected) == NI_OK &&
            !inbox.active(), "prepared link should not open raw inbox");
        PreparedLinkCheck(limited.connectPrepared(parent, peer) == NI_LIMIT_EXCEEDED && peer == 0,
            "prepared link zero pool failed physical attempt");
        peer = 91;
        PreparedLinkCheck(limited.connectPrepared(parent, peer) == NI_INVALID_STATE && peer == 0,
            "prepared link rejected attempt consumed once");
        limited.shutdown();
        limited.poll();
        PreparedLinkCheck(!inbox.active() && rejected.m_ready == 0 && rejected.m_closed == 0 &&
            rejected.m_controls == 0 && rejected.m_records == 0, "prepared link rejected callback or retained inbox");
    }
    SenderPreparedLinkProbe observer(identity, false, 0);
    {
        NetSenderLink link(inbox);
        pool.initialCapacity = 1;
        pool.maximumCapacity = 1;
        PreparedLinkCheck(link.configurePeerPool(pool) == NI_OK && link.configureRawPeerPool(pool) == NI_OK,
            "prepared link independent one slot pools");
        uint64_t peer = 91;
        PreparedLinkCheck(link.connectPrepared(parent, peer) == NI_INVALID_STATE && peer == 0,
            "prepared link before prepare");
        {
            std::string name(identity.m_name), certificate(identity.m_certificate), key(identity.m_key);
            std::vector<uint8_t> claims(kPreparedClaims, kPreparedClaims + sizeof(kPreparedClaims));
            NetInterfaceLinkOptions options = original;
            options.m_name = name.c_str();
            options.m_tls.certificate = reinterpret_cast<const uint8_t*>(certificate.c_str());
            options.m_tls.certificateSize = static_cast<uint32_t>(certificate.size() + 1);
            options.m_tls.privateKey = reinterpret_cast<const uint8_t*>(key.c_str());
            options.m_tls.privateKeySize = static_cast<uint32_t>(key.size() + 1);
            options.m_claims = claims.data();
            options.m_claimsSize = static_cast<uint32_t>(claims.size());
            PreparedLinkCheck(link.prepareConnect(options, &observer) == NI_OK &&
                !inbox.active(), "prepared link dynamic identity");
            std::fill(name.begin(), name.end(), 'x');
            std::fill(certificate.begin(), certificate.end(), 'x');
            std::fill(key.begin(), key.end(), 'x');
            std::fill(claims.begin(), claims.end(), uint8_t(0));
        }
        for (int32_t invalid : {-1, 0, static_cast<int32_t>(CSystem::currentProcessPid())})
        {
            peer = 91;
            PreparedLinkCheck(link.connectPrepared(invalid, peer) == NI_INVALID_ARGUMENT && peer == 0 &&
                observer.m_ready == 0 && observer.m_closed == 0, "prepared link invalid pid consumed snapshot");
        }
        PreparedLinkCheck(link.connectPrepared(parent, peer) == NI_OK && peer != 0,
            "prepared link real physical acceptance");
        const uint64_t accepted = peer;
        peer = 91;
        PreparedLinkCheck(link.connectPrepared(parent, peer) == NI_INVALID_STATE && peer == 0,
            "prepared link duplicate physical acceptance");
        // 只有实际认证成功和对端逐字节身份比较可证明原动态输入已被独立持有。
        PreparedLinkUntil([&]() {
            link.poll();
            PreparedLinkCheck(!observer.m_failed && observer.m_closed == 0, "prepared link authentication failed");
            return observer.m_ready == 1;
        }, "prepared link authentication deadline");
        PreparedLinkCheck(observer.m_peer == accepted &&
            link.sendControl(accepted, PreparedLinkControl()) == NI_OK &&
            link.sendRecord(accepted, PreparedLinkRecord()) == NI_OK, "prepared link actual binary queue");
        // 独立核对完整控制和记录，不以send返回值作为交付成功。
        PreparedLinkUntil([&]() {
            link.poll();
            PreparedLinkCheck(!observer.m_failed && observer.m_closed == 0, "prepared link binary echo failed");
            return observer.m_controls == 1 && observer.m_records == 1;
        }, "prepared link binary echo deadline");
        link.close(accepted, NI_OK);
        PreparedLinkUntil([&]() { link.poll(); return observer.m_closed == 1; }, "prepared link close deadline");
        link.shutdown();
        peer = 91;
        PreparedLinkCheck(!observer.m_failed && !inbox.active() &&
            link.connectPrepared(parent, peer) == NI_INVALID_STATE && peer == 0, "prepared link terminal snapshot");
    }
    NetSenderLink reuse(inbox);
    PreparedLinkCheck(reuse.prepareConnect(original, &rejected) == NI_OK, "prepared link inbox reuse");
    reuse.shutdown();
    reuse.poll();
    PreparedLinkCheck(!inbox.active() && rejected.m_ready == 0 && rejected.m_controls == 0 &&
        rejected.m_records == 0 && rejected.m_closed == 0, "prepared link cleanup callbacks");
    std::puts("PREPARED_LINK snapshot=name,certificate,key,claims zero_auth=1 zero_raw=1 one_slot=1 echo=1");
}

void SenderPreparedLinkCase::reentrant(NetSenderLocalInbox& inbox,
    NetInterfaceLinkTestIdentity& identity, int32_t parent, uint32_t mode)
{
    SenderPreparedLinkProbe observer(identity, false, mode);
    NetSenderGatewayTransport transport(inbox, parent);
    observer.m_transport = &transport;
    uint64_t peer = 91;
    PreparedLinkCheck(transport.connect("unused", 1, PreparedLinkOptions(identity, false), &observer, peer) == NI_OK &&
        peer == 1, "prepared gateway transport accepted");
    // ready/control/record回调自身触发停止；外层场景等待真实ready后停止。
    PreparedLinkUntil([&]() {
        const bool alive = transport.poll();
        if (observer.m_failed)
        {
            std::fprintf(stderr, "PREPARED_GATEWAY_CALLBACK mode=%u peer=%llu ready=%u controls=%u records=%u closed=%u in_callback=%d alive=%d\n",
                mode, static_cast<unsigned long long>(observer.m_peer), observer.m_ready, observer.m_controls,
                observer.m_records, observer.m_closed, int(observer.m_inCallback), int(alive));
        }
        PreparedLinkCheck(!observer.m_failed, "prepared gateway callback order or identity");
        if ((mode == 4 || mode == 5) && observer.m_ready == 1 && observer.m_closed == 0)
        {
            observer.stop();
            transport.poll();
        }
        if (mode <= 3 && observer.m_closed != 0)
        {
            PreparedLinkCheck(!alive, "prepared gateway outer poll retained stopped transport");
        }
        return observer.m_closed == 1;
    }, "prepared gateway stop deadline");
    transport.shutdown();
    transport.shutdown();
    PreparedLinkCheck(!transport.poll() && !observer.m_failed && observer.m_ready == 1 &&
        observer.m_closed == 1 && observer.m_controls == (mode == 2 ? 1U : 0U) &&
        observer.m_records == (mode == 3 ? 1U : 0U) && !inbox.active(),
        "prepared gateway unique close and no second delivery");
    peer = 91;
    PreparedLinkCheck(transport.connect("unused", 1, PreparedLinkOptions(identity, false), &observer, peer) ==
        NI_INVALID_STATE && peer == 0, "prepared gateway ended object reused");
    std::printf("PREPARED_GATEWAY mode=%u ready=1 closed=1 no_nested_close=1 no_late_business=1\n", mode);
}

int SenderPreparedLinkCase::child(int32_t parent, const std::string& path, uint32_t mode)
{
    NetInterfaceLinkTestIdentity identity;
    PreparedLinkCheck(parent > 0 && mode <= 5 && identity.loadUtf8(path.c_str()),
        "prepared link child arguments or identity");
    SenderOrderInbox inbox;
    SenderOrderReceiver receiver(inbox);
    if (mode == 0)
    {
        prepared(inbox, identity, parent);
    }
    else
    {
        reentrant(inbox, identity, parent, mode);
    }
    return 0;
}

void SenderPreparedLinkCase::run(NetInterfaceLinkTestIdentity& identity, const std::string& path)
{
    PreparedLinkCheck(NetInterfaceLinkTestPair::authenticationBatch(identity), "authentication coalesced record");
    const std::string file = CSystem::canonicalPathUtf8(path, true, true);
    const std::string directory = CSystem::canonicalPathUtf8(".", true, true);
    PreparedLinkCheck(!file.empty() && !directory.empty(), "prepared link paths");
    SenderOrderInbox inbox;
    SenderOrderReceiver receiver(inbox);
    for (uint32_t mode = 0; mode <= 5; ++mode)
    {
        SenderPreparedLinkProbe observer(identity, true, mode);
        NetSenderLink server(inbox);
        observer.m_link = &server;
        PreparedLinkCheck(server.listen(PreparedLinkOptions(identity, true), &observer, 4) == NI_OK,
            "prepared link parent listening");
        const std::string token = CSystem::uuid(0);
        PreparedLinkCheck(!token.empty(), "prepared link log identity");
        const std::string log = CSystem::joinPath(directory, "PreparedLink-" + token + ".log");
        NetTestProcess process;
        const std::vector<std::string> args = {"--sender-prepared-child",
            std::to_string(CSystem::currentProcessPid()), file, std::to_string(mode + 1)};
        PreparedLinkCheck(process.start(CSystem::currentExecutablePathUtf8(), args, log),
            "prepared link owned child");
        bool passed = false;
        int32_t code = -1;
        try
        {
            // 真实管理认证及完整回包，随后同时观察子进程和远端通道终止。
            PreparedLinkUntil([&]() {
                server.poll();
                PreparedLinkCheck(!observer.m_failed, "prepared link server identity or payload");
                const int32_t status = process.poll(code);
                PreparedLinkCheck(status >= 0 && !(status == 1 && code != 0), "prepared link child failed");
                return status == 1 && observer.m_closed == 1;
            }, "prepared link parent deadline");
            passed = code == 0 && observer.m_ready == 1 && observer.m_closed == 1 &&
                observer.m_controls == (mode == 0 ? 1U : 0U) &&
                observer.m_records == (mode == 0 ? 1U : 0U) &&
                !observer.m_failed && process.waitTree(1000) == 1;
        }
        catch (const std::exception& error)
        {
            std::fprintf(stderr, "PREPARED_LINK mode=%u failure=%s ready=%u control=%u record=%u closed=%u\n",
                mode, error.what(), observer.m_ready, observer.m_controls, observer.m_records, observer.m_closed);
        }
        const bool stopped = process.terminateTree();
        std::string output;
        const bool read = process.output(output);
        if (!output.empty())
        {
            std::fputs(output.c_str(), stderr);
        }
        server.shutdown();
        server.poll();
        const bool removed = CSystem::deleteFile(CStringManager::Utf8ToUnicode(log));
        PreparedLinkCheck(passed && stopped && read && removed && !inbox.active(),
            "prepared link actual child or resource cleanup");
    }
    std::puts("PREPARED_LINK_AND_GATEWAY scenarios=6 actual_IPC_TLS=1 PASS");
}