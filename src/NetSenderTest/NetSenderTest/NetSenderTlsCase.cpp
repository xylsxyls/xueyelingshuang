#include "NetSenderTlsCase.h"
#include "NetSenderTestReport.h"
#include "NetSenderTest.h"
#include "NetSender/NetSenderLocalState.h"
#include "../../NetGatewayTest/NetGatewayTest/NetTestTlsCertificateData.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "PlatformTest/PlatformTestAPI.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

#define TLS_CHECK SENDER_TEST_CHECK

static const uint32_t kSenderRpcType = 37;
static const uint32_t kSenderBodySize = 4096;
static const uint32_t kSenderCapabilities = 27; // 必选、流、RPC 压缩和紧凑帧
static const uint8_t kSenderStreamBytes[] = {3, 0, 8, 41};
static const uint64_t kSenderProbeFirst = 433;
static const uint64_t kSenderServerPing = 7001;
static const uint64_t kSenderIdleEvent = 430;
static const uint64_t kSenderReplayRequest = 435;
static const char kSenderTlsRole[] = "NetSenderTestTls";

template struct SenderTlsIdentityAccess<&NetSenderLocal::m_state, &NetSenderLocalInbox::m_state>;

/** 检查结束的监听身份已清除，包括传给后续连接的指针和长度。
@param [in] local 刚停止或启动失败的运输
@return 私钥容器、指针和长度是否均已清除
*/
static bool IdentityCleared(const NetSenderLocal& local)
{
    const NetSenderLocalState& state = SenderTestTlsState(local);
    return state.m_privateKey.empty() && !state.m_options.privateKey && state.m_options.privateKeySize == 0;
}

/** 验证收件箱启动失败后的公开恢复路径，再独立核对解除故障注入后的私钥复制和回收
@param [in] active 仍须接受后续真实通道的监听运输
@param [in,out] observer 借给独立运输的监听者
@param [in] options 原测试证书和私钥
@return 全部身份状态和字节符合预期时返回 0
*/
static int CheckListenerRetry(const NetSenderLocal& active, NetSenderLocalListener& observer, const NetInterfaceTlsOptions& options)
{
    NetSenderLocalInbox inbox;
    NetSenderLocal retry(inbox);
    NetInterfaceTlsOptions padded = options;
    std::vector<uint8_t> key(options.privateKey, options.privateKey + options.privateKeySize - 1);
    key.insert(key.end(), 128, '\n');
    key.push_back(0);
    padded.privateKey = key.data();
    padded.privateKeySize = static_cast<uint32_t>(key.size());
    SenderTestTlsInbox(inbox).m_initializationResult = NI_NO_MEMORY;
    TLS_CHECK(retry.listen(padded, &observer, 1) == NI_NO_MEMORY);
    const bool failedClean = IdentityCleared(retry);
    NetSenderLocalInboxPools pools;
    TLS_CHECK(inbox.configurePools(pools) == NI_INVALID_STATE);
    TLS_CHECK(retry.listen(options, &observer, 1) == NI_NO_MEMORY && IdentityCleared(retry));
    {
        NetSenderLocalInbox replacementInbox;
        TLS_CHECK(replacementInbox.configurePools(pools) == NI_OK);
        NetSenderLocal replacement(replacementInbox);
        TLS_CHECK(replacement.listen(options, &observer, 1) == NI_OK);
        replacement.shutdown();
        TLS_CHECK(IdentityCleared(replacement));
    }
    // 仅为验证原运输改用较短 PEM 后的内存状态，在白盒用例内解除注入。
    SenderTestTlsInbox(inbox).m_initializationResult = NI_OK;
    TLS_CHECK(retry.listen(options, &observer, 1) == NI_OK);
    const NetSenderLocalState& state = SenderTestTlsState(retry);
    TLS_CHECK(state.m_privateKey.size() == options.privateKeySize && state.m_options.privateKey == state.m_privateKey.data() &&
        state.m_options.privateKey != options.privateKey && !std::memcmp(state.m_options.privateKey, options.privateKey, options.privateKeySize));
    retry.shutdown();
    const bool stoppedClean = IdentityCleared(retry);
    const NetSenderLocalState& listening = SenderTestTlsState(active);
    TLS_CHECK(listening.m_privateKey.size() == options.privateKeySize && listening.m_options.privateKey == listening.m_privateKey.data() &&
        !std::memcmp(listening.m_options.privateKey, options.privateKey, options.privateKeySize));
    std::printf("local TLS key cleanup failed_start=%d stopped=%d independent=1\n", int(failedClean), int(stoppedClean));
    TLS_CHECK(failedClean && stoppedClean);
    return 0;
}


/** 调用实际准备入口；旧SDK缺少接口时显式失败而不跳过用例
@param [in,out] transport 待准备的真实运输
@param [in] options 本轮借用配置
@param [in] listener 本轮监听者
@return 实际结果；无接口时为NI_NOT_SUPPORTED
*/
template<class T, class O, class L>
static auto SenderPrepare(T& transport, const O& options, L* listener, int)
    -> decltype(transport.prepareConnect(options, listener))
{
    return transport.prepareConnect(options, listener);
}
template<class T, class O, class L>
static int32_t SenderPrepare(T&, const O&, L*, long)
{
    return NI_NOT_SUPPORTED;
}

/** 调用实际延迟连接入口，缺少接口时保留失败的输出契约
@param [in,out] transport 已准备或正在验证误用的真实运输
@param [in] pid 目标地址
@param [out] peer 实际结果
@return 实际结果或缺接口错误
*/
template<class T>
static auto SenderConnectPrepared(T& transport, int32_t pid, uint64_t& peer, int)
    -> decltype(transport.connectPrepared(pid, peer))
{
    return transport.connectPrepared(pid, peer);
}
template<class T>
static int32_t SenderConnectPrepared(T&, int32_t, uint64_t& peer, long)
{
    peer = 0;
    return NI_NOT_SUPPORTED;
}

/** 在已运行的接收宿主上检验准备阶段的所有权、无物理通道和取消后收件箱复用
@param [in] observer 仅借用；无物理peer不应出现回调
@return 全部实际状态符合预期返回0
*/
static int CheckPreparedClient(NetSenderLocalListener& observer)
{
    static const uint8_t authority[] = TEST_CA_CRT_RSA_SHA256_PEM;
    std::vector<uint8_t> copy(authority, authority + sizeof(authority));
    std::string hostname("localhost");
    NetInterfaceTlsOptions options = {};
    options.authority = copy.data();
    options.authoritySize = static_cast<uint32_t>(copy.size());
    options.hostname = hostname.c_str();
    options.entropy = &CSystem::secureRandomBytesCallback;
    NetSenderLocalInbox inbox;
    std::unique_ptr<NetSenderLocal> first(new NetSenderLocal(inbox));
    uint64_t peer = 91;
    TLS_CHECK(SenderConnectPrepared(*first, 0, peer, 0) == NI_INVALID_STATE && peer == 0);
    TLS_CHECK(SenderPrepare(*first, options, &observer, 0) == NI_OK);
    TLS_CHECK(inbox.active() && first->peerCount() == 0);
    TLS_CHECK(SenderPrepare(*first, options, &observer, 0) == NI_INVALID_STATE);
    const NetSenderLocalState& state = SenderTestTlsState(*first);
    TLS_CHECK(state.m_options.authority != options.authority && state.m_options.hostname != options.hostname);
    std::fill(copy.begin(), copy.end(), 0);
    hostname.assign(9, 'x');
    TLS_CHECK(state.m_options.authoritySize == sizeof(authority) &&
        std::memcmp(state.m_options.authority, authority, sizeof(authority)) == 0 &&
        std::strcmp(state.m_options.hostname, "localhost") == 0);
    for (unsigned index = 0; index < 3; ++index)
    {
        TLS_CHECK(first->poll() && first->peerCount() == 0);
    }
    first->shutdown();
    TLS_CHECK(!inbox.active());
    peer = 91;
    TLS_CHECK(SenderConnectPrepared(*first, 1, peer, 0) == NI_INVALID_STATE && peer == 0);
    options.authority = authority;
    options.authoritySize = sizeof(authority);
    options.hostname = "localhost";
    NetSenderLocal second(inbox);
    TLS_CHECK(SenderPrepare(second, options, &observer, 0) == NI_OK && inbox.active());
    first.reset();
    TLS_CHECK(inbox.active() && second.poll() && second.peerCount() == 0);
    {
        NetSenderLocal conflicting(inbox);
        TLS_CHECK(SenderPrepare(conflicting, options, &observer, 0) == NI_INVALID_STATE);
    }
    TLS_CHECK(inbox.active() && second.poll());
    second.shutdown();
    TLS_CHECK(!inbox.active());
    std::puts("prepared local: owned TLS, zero physical peers, single-use, inbox ownership PASS");
    return 0;
}

/** 生成可压缩、含零字节且按位置可独立核对的测试正文
@param [in] index 字节偏移
@return 此位置期望的字节
*/
static uint8_t BodyByte(uint32_t index)
{
    return static_cast<uint8_t>(index % 7);
}

/** 检查完整业务正文
@param [in] bytes,size 回调期间的借用范围及字节数
@return 长度与所有字节均匹配时为 true
*/
static bool MatchesBody(const uint8_t* bytes, uint32_t size)
{
    if (!bytes || size != kSenderBodySize) { return false; }
    for (uint32_t i = 0; i < size; ++i) { if (bytes[i] != BodyByte(i)) { return false; } }
    return true;
}

SenderTlsServer::SenderTlsServer() : m_local(nullptr), m_peer(0), m_submissionPeer(0), m_cleanupPeer(0), m_frames(0), m_sessionPings(0), m_sessionPong(false),
    m_staleSent(false), m_probes(0), m_probePongs(0), m_error(0)
{
    std::fill_n(m_probePeers, 4, uint64_t(0));
    std::fill_n(m_poolPeers, 2, uint64_t(0));
    std::fill_n(m_poolSeen, 2, uint32_t(0));
}

NetInterfaceTlsOptions SenderTlsServer::options()
{
    static const uint8_t cert[] = TEST_SRV_CRT_RSA_SHA256_PEM;
    static const uint8_t key[] = TEST_SRV_KEY_RSA_PEM;
    NetInterfaceTlsOptions tls = {};
    tls.server = 1;
    tls.certificate = cert;
    tls.certificateSize = sizeof(cert);
    tls.privateKey = key;
    tls.privateKeySize = sizeof(key);
    tls.entropy = CSystem::secureRandomBytesCallback;
    return tls;
}

void SenderTlsServer::onLocalReady(uint64_t peer, int32_t pid)
{
    if (!peer || pid <= 0 || peer == m_peer || std::find(m_probePeers, m_probePeers + 4, peer) != m_probePeers + 4) { m_error = NI_PROTOCOL_ERROR; }
    else if (!m_peer) { m_peer = peer; }
    else if (m_staleSent && !m_submissionPeer) { m_submissionPeer = peer; }
    else if (m_staleSent && !m_cleanupPeer)
    {
        m_cleanupPeer = peer;
    }
    else if (m_cleanupPeer && !m_poolPeers[0]) { m_poolPeers[0] = peer; }
    else if (m_cleanupPeer && !m_poolPeers[1]) { m_poolPeers[1] = peer; }
    else if (!m_probePeers[0] && m_frames == 4)
    {
        // 首次直连验证固定帧头，重连验证双方默认的紧凑帧头。
        m_probePeers[0] = peer;
        if (m_local->configureCompact(peer, false) != NI_OK) { m_error = NI_INVALID_STATE; }
    }
    else if (!m_probePeers[1] && m_probes == 1) { m_probePeers[1] = peer; }
    else if (!m_probePeers[2] && m_probePongs == 2)
    {
        m_probePeers[2] = peer;
        NetInterfaceFrame event = {7, kSenderProbeFirst + 2, 19, NI_EVENT, sizeof(kSenderStreamBytes), kSenderStreamBytes};
        if (m_local->send(peer, event) != NI_OK) { m_error = NI_INVALID_STATE; }
    }
    else if (m_probePeers[2] && !m_probePeers[3]) { m_probePeers[3] = peer; }
    else { m_error = NI_PROTOCOL_ERROR; }
}

bool SenderTlsServer::onLocalFrame(uint64_t peer, const NetInterfaceFrame& frame)
{
    if (m_error) { return true; }
    for (uint32_t index = 0; index < 2; ++index)
    {
        if (peer == m_poolPeers[index])
        {
            return onPoolFrame(index, frame);
        }
    }
    const bool submission = peer == m_submissionPeer || peer == m_cleanupPeer;
    if (peer != m_peer && !submission)
    {
        if (m_probePongs >= 2 || peer != m_probePeers[m_probePongs])
        {
            m_error = NI_PROTOCOL_ERROR;
        }
        else if (frame.m_kind == NI_PONG)
        {
            NetInterfaceFrame control = {};
            NetInterfaceFrame echo = {7, kSenderProbeFirst + m_probePongs, 19, NI_EVENT, sizeof(kSenderStreamBytes), kSenderStreamBytes};
            if (m_probes != m_probePongs + 1 || frame.m_requestId != kSenderServerPing + m_probes ||
                NetInterfaceRpc::control(frame, control) != NI_OK || m_local->send(peer, echo) != NI_OK)
            {
                m_error = NI_PROTOCOL_ERROR;
            }
            else { ++m_probePongs; }
        }
        else
        {
            NetInterfaceFrame ping = {};
            ping.m_kind = NI_PING;
            ping.m_requestId = kSenderServerPing + m_probes + 1;
            if (m_probes != m_probePongs || frame.m_kind != NI_EVENT || frame.m_productId != 7 || frame.m_messageType != 19 ||
                frame.m_requestId != kSenderProbeFirst + m_probes || frame.m_payloadSize != sizeof(kSenderStreamBytes) ||
                !frame.m_payload || std::memcmp(frame.m_payload, kSenderStreamBytes, sizeof(kSenderStreamBytes)) ||
                m_local->send(peer, ping) != NI_OK)
            {
                m_error = NI_PROTOCOL_ERROR;
            }
            else { ++m_probes; }
        }
        return true;
    }
    if (peer == m_peer && m_frames && (frame.m_kind == NI_PING || frame.m_kind == NI_PONG))
    {
        NetInterfaceFrame control = {};
        const int32_t parsed = NetInterfaceRpc::control(frame, control);
        if (frame.m_kind == NI_PONG)
        {
            if (parsed != NI_OK || frame.m_requestId != kSenderServerPing || m_sessionPong) { m_error = NI_PROTOCOL_ERROR; }
            else { m_sessionPong = true; }
        }
        else if (parsed != NI_READY || frame.m_requestId != m_sessionPings + 1 || m_local->send(peer, control) != NI_OK)
        {
            m_error = NI_PROTOCOL_ERROR;
        }
        else if (++m_sessionPings == 3)
        {
            // 会话只能在前一 PONG 清除待答编号后发起下一 PING。
            NetInterfaceFrame verified = {7, kSenderIdleEvent, 19, NI_EVENT, sizeof(kSenderStreamBytes), kSenderStreamBytes};
            if (!m_sessionPong || m_local->send(peer, verified) != NI_OK) { m_error = NI_PROTOCOL_ERROR; }
        }
        return true;
    }
    if (m_frames == 0 || submission)
    {
        NetInterfaceHandshakeOptions options = {};
        options.m_server = 1;
        options.m_capabilities = kSenderCapabilities;
        options.m_maxRequests = 4;
        options.m_maxChunk = 4096;
        options.m_timeoutMs = 5000;
        if (!CSystem::secureRandomBytes(options.m_nonce, sizeof(options.m_nonce))) { m_error = NI_INVALID_STATE; return true; }
        const uint64_t now = NetInterface::monotonicMilliseconds();
        NetInterfaceHandshake handshake(options, now);
        NetInterfaceFrame reply = {};
        uint32_t fields[4] = {};
        uint8_t nonce[16] = {}, device[16] = {};
        NetInterfaceFrame ping = {};
        ping.m_kind = NI_PING;
        ping.m_requestId = kSenderServerPing;
        if (handshake.accept(frame, now) != NI_NEED_MORE || handshake.peekOutput(reply) != NI_READY ||
            m_local->send(peer, reply) != NI_OK || handshake.consumeOutput() != NI_READY ||
            handshake.peerInfo(fields, nonce, device) != NI_READY || fields[1] != options.m_capabilities ||
            m_local->configureCompression(peer, &kSenderRpcType, 1, true) != NI_OK ||
            m_local->configureCompact(peer, true) != NI_OK || (peer == m_peer && m_local->send(peer, ping) != NI_OK))
        {
            m_error = NI_PROTOCOL_ERROR;
        }
        if (submission)
        {
            return true;
        }
    }
    else if (m_frames == 1 || m_frames == 2)
    {
        NetInterfaceRpcView rpc = {};
        if (frame.m_kind != NI_REQUEST || frame.m_messageType != kSenderRpcType || frame.m_productId != 7 ||
            NetInterfaceRpc::parse(frame, rpc) != NI_OK || !MatchesBody(rpc.m_data, rpc.m_size))
        {
            m_error = NI_PROTOCOL_ERROR;
            return true;
        }
        uint8_t response[16 + kSenderBodySize] = {};
        uint32_t required = 0;
        if (NetInterfaceRpc::encode(NI_RESPONSE, NI_RPC_SUCCESS, 0, rpc.m_data, rpc.m_size,
            response, sizeof(response), required) != NI_OK)
        {
            m_error = NI_PROTOCOL_ERROR;
            return true;
        }
        NetInterfaceFrame reply = frame;
        reply.m_kind = NI_RESPONSE;
        reply.m_payload = response;
        reply.m_payloadSize = required;
        if (m_local->send(peer, reply) != NI_OK) { m_error = NI_INVALID_STATE; return true; }
        if (m_frames == 1)
        {
            const uint8_t event[] = {5, 0, 9};
            reply.m_kind = NI_EVENT;
            reply.m_messageType = 19;
            reply.m_requestId = 431;
            reply.m_payload = event;
            reply.m_payloadSize = sizeof(event);
            if (m_local->send(peer, reply) != NI_OK) { m_error = NI_INVALID_STATE; }
        }
    }
    else if (m_frames == 3)
    {
        if (frame.m_kind != NI_DATA || frame.m_productId != 7 || frame.m_messageType != 19 || frame.m_requestId != 432 ||
            frame.m_payloadSize != sizeof(kSenderStreamBytes) || !frame.m_payload ||
            std::memcmp(frame.m_payload, kSenderStreamBytes, sizeof(kSenderStreamBytes)))
        {
            m_error = NI_PROTOCOL_ERROR;
            return true;
        }
        NetInterfaceFrame reply = frame;
        reply.m_kind = NI_DATA_ACK;
        if (m_local->send(peer, reply) != NI_OK) { m_error = NI_INVALID_STATE; }
    }
    else if (m_frames == 4 && !m_staleSent && frame.m_kind == NI_DATA && frame.m_productId == 7 &&
        frame.m_messageType == 19 && frame.m_requestId == kSenderReplayRequest && frame.m_payloadSize == sizeof(kSenderStreamBytes) &&
        frame.m_payload && std::memcmp(frame.m_payload, kSenderStreamBytes, sizeof(kSenderStreamBytes)) == 0)
    {
        NetInterfaceFrame stale = {};
        stale.m_kind = NI_PONG;
        stale.m_requestId = 1;
        if (m_sessionPings < 3 || m_local->send(peer, stale) != NI_OK) { m_error = NI_PROTOCOL_ERROR; }
        else { m_staleSent = true; }
        return true;
    }
    else { m_error = NI_PROTOCOL_ERROR; }
    ++m_frames;
    return true;
}

bool SenderTlsServer::onPoolFrame(uint32_t index, const NetInterfaceFrame& frame)
{
    const uint64_t peer = m_poolPeers[index];
    if (frame.m_kind == NI_HELLO)
    {
        NetInterfaceHandshakeOptions options = {};
        options.m_server = 1;
        options.m_capabilities = kSenderCapabilities;
        options.m_maxRequests = 4;
        options.m_maxChunk = 4096;
        options.m_timeoutMs = 5000;
        if (!CSystem::secureRandomBytes(options.m_nonce, sizeof(options.m_nonce)))
        {
            m_error = NI_INVALID_STATE;
            return true;
        }
        const uint64_t now = NetInterface::monotonicMilliseconds();
        NetInterfaceHandshake handshake(options, now);
        NetInterfaceFrame reply = {};
        if (handshake.accept(frame, now) != NI_NEED_MORE || handshake.peekOutput(reply) != NI_READY ||
            m_local->send(peer, reply) != NI_OK || handshake.consumeOutput() != NI_READY ||
            m_local->configureCompression(peer, &kSenderRpcType, 1, true) != NI_OK ||
            m_local->configureCompact(peer, true) != NI_OK)
        {
            m_error = NI_PROTOCOL_ERROR;
        }
        return true;
    }
    NetInterfaceRpcView rpc = {};
    if (frame.m_kind != NI_REQUEST || frame.m_productId != 7 || frame.m_messageType != kSenderRpcType ||
        NetInterfaceRpc::parse(frame, rpc) != NI_OK || rpc.m_size != 3 || rpc.m_data[0] < 1 || rpc.m_data[0] > 2 ||
        rpc.m_data[1] >= rpc.m_data[0] + 1U || rpc.m_data[2] != 0xa7 ||
        (m_poolSeen[rpc.m_data[0] - 1] & (1U << rpc.m_data[1])) != 0)
    {
        m_error = NI_PROTOCOL_ERROR;
        return true;
    }
    m_poolSeen[rpc.m_data[0] - 1] |= 1U << rpc.m_data[1];
    uint8_t payload[19] = {};
    uint32_t required = 0;
    if (NetInterfaceRpc::encode(NI_RESPONSE, NI_RPC_SUCCESS, 0, rpc.m_data, rpc.m_size,
        payload, sizeof(payload), required) != NI_OK)
    {
        m_error = NI_PROTOCOL_ERROR;
        return true;
    }
    NetInterfaceFrame reply = frame;
    reply.m_kind = NI_RESPONSE;
    reply.m_payload = payload;
    reply.m_payloadSize = required;
    if (m_local->send(peer, reply) != NI_OK)
    {
        m_error = NI_INVALID_STATE;
    }
    return true;
}

void SenderTlsServer::onLocalClosed(uint64_t peer, int32_t reason)
{
    if (peer == m_peer && !m_staleSent && !m_error) { m_error = reason < 0 ? reason : NI_PROTOCOL_ERROR; }
    if (peer && peer == m_probePeers[3])
    {
        m_local->shutdown();
        const NetSenderLocalState& state = SenderTestTlsState(*m_local);
        if (!state.m_polling || !state.m_stopping || state.m_privateKey.empty()) { m_error = NI_INVALID_STATE; }
    }
}

SenderTlsClient::SenderTlsClient() : m_request(0), m_ticketRequest(0), m_generation(0), m_ready(0), m_results(0), m_events(0),
    m_dataAcks(0), m_idleVerified(false), m_closeReason(NI_OK), m_error(0)
{
}

void SenderTlsClient::onSessionReady(uint64_t generation, uint32_t requests, uint32_t chunk)
{
    if (!generation || requests != 4 || chunk != 4096 || ++m_ready != 1) { m_error = NI_PROTOCOL_ERROR; }
    m_generation = generation;
}

void SenderTlsClient::onSessionResult(uint64_t generation, uint64_t request, uint32_t product, uint32_t type,
    uint32_t status, const uint8_t* bytes, uint32_t size)
{
    const uint64_t expected = m_results == 0 ? m_request : m_ticketRequest;
    if (generation != m_generation || !request || request != expected || product != 7 || type != kSenderRpcType ||
        status != NI_RPC_SUCCESS || !MatchesBody(bytes, size) || ++m_results > 2) { m_error = NI_PROTOCOL_ERROR; }
}

bool SenderTlsClient::onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame)
{
    const uint8_t expected[] = {5, 0, 9};
    if (frame.m_kind == NI_EVENT && frame.m_requestId == kSenderIdleEvent)
    {
        if (generation != m_generation || m_idleVerified || frame.m_productId != 7 || frame.m_messageType != 19 ||
            frame.m_payloadSize != sizeof(kSenderStreamBytes) || !frame.m_payload ||
            std::memcmp(frame.m_payload, kSenderStreamBytes, sizeof(kSenderStreamBytes)))
        {
            m_error = NI_PROTOCOL_ERROR;
        }
        m_idleVerified = true;
        return true;
    }
    if (frame.m_kind == NI_DATA_ACK)
    {
        if (generation != m_generation || frame.m_productId != 7 || frame.m_messageType != 19 || frame.m_requestId != 432 ||
            frame.m_payloadSize != sizeof(kSenderStreamBytes) || !frame.m_payload ||
            std::memcmp(frame.m_payload, kSenderStreamBytes, sizeof(kSenderStreamBytes)) || ++m_dataAcks != 1)
        {
            m_error = NI_PROTOCOL_ERROR;
        }
        return true;
    }
    if (generation != m_generation || frame.m_kind != NI_EVENT || frame.m_requestId != 431 ||
        frame.m_productId != 7 || frame.m_messageType != 19 || frame.m_payloadSize != sizeof(expected) ||
        !frame.m_payload || std::memcmp(frame.m_payload, expected, sizeof(expected)) || ++m_events != 1)
    {
        m_error = NI_PROTOCOL_ERROR;
    }
    return true;
}

void SenderTlsClient::onSessionClosed(uint64_t, int32_t reason, int32_t detail)
{
    if (m_closeReason != NI_OK || reason != NI_PROTOCOL_ERROR || m_results != 2 || m_events != 1 || m_dataAcks != 1)
    {
        std::fprintf(stderr, "direct TLS closed reason=%d detail=%d\n", reason, detail);
        m_error = reason < 0 ? reason : NI_PROTOCOL_ERROR;
    }
    m_closeReason = reason;
}

void SenderConfigClient::onSessionClosed(uint64_t generation, int32_t reason, int32_t detail)
{
    if (!generation || m_generation || m_ready || m_results || m_events || m_dataAcks || reason != NI_OK || detail != 0)
    {
        m_error = NI_PROTOCOL_ERROR;
    }
    m_generation = generation;
}

void SenderSubmissionCloseClient::onSessionResult(uint64_t generation, uint64_t request, uint32_t product, uint32_t type,
    uint32_t status, const uint8_t*, uint32_t size)
{
    if (generation != m_generation || !request || product != 7 || type != kSenderRpcType || status != NI_RPC_CANCELLED || size)
    {
        m_error = NI_PROTOCOL_ERROR;
    }
    if (request == m_request) { m_request = 0; }
    else if (request == m_ticketRequest) { m_ticketRequest = 0; }
    else { m_error = NI_PROTOCOL_ERROR; }
    ++m_results;
}

void SenderSubmissionCloseClient::onSessionClosed(uint64_t generation, int32_t reason, int32_t detail)
{
    if (generation != m_generation || m_closeReason != NI_OK || reason != NI_CANCELLED || detail || m_results != 2)
    {
        m_error = NI_PROTOCOL_ERROR;
    }
    m_closeReason = reason;
}

/** 在真实就绪会话完成一次 poll 后逐项检查桌面提交和关闭的等待提示。
@param [in] pid 本轮本机测试监听者的进程号
@param [in] options 已验证的测试证书及握手设置
@param [in,out] events 在本函数返回后仍存活的回调观察者
@param [in] leaveActive true 在两张票据仍待结算时退出作用域，false 显式关闭并消费票据
@return 正常完成并核对该场景全部等待值时返回 0
*/
static int CheckSubmissionWait(int32_t pid, const NetSenderGatewayOptions& options,
    SenderSubmissionCloseClient& events, bool leaveActive)
{
    unsigned wakes = 0;
    NetExecution execution;
    NetSenderExecutionScope scope(execution);
    SenderTestClient owner;
    NetSender& api = NetSender::instance();
    NetSenderDesktopConfig config;
    config.m_context = &wakes;
    config.m_configure = [](void* context, NetClientSession&, NetSenderDispatch& dispatch, NetSenderLocalInbox&) -> int32_t {
        NetSenderSubmissionGate gate = {};
        gate.m_context = context;
        gate.m_wake = [](void* counter) { ++*static_cast<unsigned*>(counter); };
        return dispatch.submission().configureGate(gate);
    };
    TLS_CHECK(api.backend().createClient(owner.m_client, config) == NI_OK);
    NetSenderClient* client = owner.m_client;
    std::string failures;
    unsigned checks = 0;
    unsigned previous = wakes;
    // 各调用独立观察，排除同轮读包和其他已接纳工作对等待值的影响。
    const auto check = [&](const char* name, uint32_t wait, unsigned notifications) {
        const uint32_t actual = execution.remainingWaitMs(100);
        const unsigned count = wakes - previous;
        ++checks;
        if (actual != wait || count != notifications)
        {
            failures += CStringManager::Format(" %s(wait=%u/%u gate=%u/%u)", name, actual, wait, count, notifications);
        }
        execution.beginLocal();
        previous = wakes;
    };
    execution.beginLocal();
    api.closeGateway(client, NI_CANCELLED);
    check("inactive-close", 100, 1);
    TLS_CHECK(api.prepareGateway(client) == NI_OK && api.backend().configureGateway(client, pid) == NI_OK);
    // 两张已接纳票据恰好占满物理回执池；失败配置不能悄悄替换原池。
    NetSenderSubmissionPools closePools;
    closePools.m_receipts.initialCapacity = 2;
    closePools.m_receipts.maximumCapacity = 2;
    TLS_CHECK(api.configureSubmissionPools(client, closePools) == NI_OK);
    closePools.m_receipts.initialCapacity = 3;
    TLS_CHECK(api.configureSubmissionPools(client, closePools) == NI_INVALID_ARGUMENT);
    TLS_CHECK(api.connectGateway(client, options, &events) == NI_OK);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!events.m_ready && !events.m_error && std::chrono::steady_clock::now() < deadline)
    {
        TLS_CHECK(api.pollGateway(client) == NI_READY);
        CSystem::Sleep(1);
    }
    TLS_CHECK(events.m_ready == 1 && !events.m_error && api.gatewayReady(client) && std::chrono::steady_clock::now() < deadline);
    execution.beginLocal();
    previous = wakes;
    uint64_t id = 0;
    uint64_t& requestTicket = owner.m_requestTicket;
    uint64_t& dataTicket = owner.m_dataTicket;
    NetInterfaceFrame frame = {7, 894, 19, NI_DATA, sizeof(kSenderStreamBytes), kSenderStreamBytes};
    TLS_CHECK(api.beginRequest(client, 0, kSenderRpcType, 5000, id) == NI_INVALID_ARGUMENT && !id);
    check("begin-rejected", 100, 0);
    TLS_CHECK(api.beginRequest(client, 7, kSenderRpcType, 5000, events.m_request) == NI_OK && events.m_request);
    check("begin", 0, 1);
    TLS_CHECK(api.postRequest(client, events.m_request, kSenderStreamBytes, sizeof(kSenderStreamBytes)) == NI_OK);
    check("post-request", 0, 1);
    TLS_CHECK(api.postRequest(client, events.m_request, kSenderStreamBytes, sizeof(kSenderStreamBytes)) == NI_INVALID_STATE);
    check("post-request-repeat", 100, 0);
    TLS_CHECK(api.beginSendRequest(client, events.m_request, kSenderStreamBytes, sizeof(kSenderStreamBytes), id) == NI_INVALID_STATE && !id);
    check("ticket-request-repeat", 100, 0);
    TLS_CHECK(api.beginRequest(client, 7, kSenderRpcType, 5000, events.m_ticketRequest) == NI_OK && events.m_ticketRequest != events.m_request);
    check("begin-second", 0, 1);
    TLS_CHECK(api.beginSendRequest(client, events.m_ticketRequest, kSenderStreamBytes, sizeof(kSenderStreamBytes), requestTicket) == NI_OK && requestTicket);
    check("ticket-request", 0, 1);
    TLS_CHECK(api.postData(client, frame) == NI_OK);
    check("post-data", 0, 1);
    ++frame.m_requestId;
    TLS_CHECK(api.beginSendData(client, frame, dataTicket) == NI_OK && dataTicket && dataTicket != requestTicket);
    check("ticket-data", 0, 1);
    uint64_t overflowTicket = 99;
    TLS_CHECK(api.beginSendData(client, frame, overflowTicket) == NI_LIMIT_EXCEEDED && overflowTicket == 0);
    check("ticket-pool-full", 100, 0);
    if (leaveActive)
    {
        TLS_CHECK(failures.empty() && api.sendResult(client, requestTicket) == NI_READY &&
            api.sendResult(client, dataTicket) == NI_READY);
        return 0;
    }
    frame.m_kind = NI_REQUEST;
    TLS_CHECK(api.postData(client, frame) == NI_INVALID_ARGUMENT);
    check("post-data-rejected", 100, 0);
    TLS_CHECK(api.beginSendData(client, frame, id) == NI_INVALID_ARGUMENT && !id);
    check("ticket-data-rejected", 100, 0);
    TLS_CHECK(api.cancelRequest(client, events.m_request) == NI_OK);
    check("cancel", 0, 1);
    TLS_CHECK(api.cancelRequest(client, events.m_request) == NI_NOT_FOUND);
    check("cancel-repeat", 100, 0);
    api.closeGateway(client, NI_CANCELLED);
    check("first-close", 0, 1);
    api.uninitGateway(client);
    check("close-repeat", 100, 1);
    TLS_CHECK(!api.gatewayReady(client) && api.beginRequest(client, 7, kSenderRpcType, 5000, id) == NI_INVALID_STATE && !id);
    check("closing-begin", 100, 0);
    while (events.m_closeReason == NI_OK && std::chrono::steady_clock::now() < deadline)
    {
        api.pollGateway(client);
        CSystem::Sleep(1);
    }
    TLS_CHECK(!events.m_error && events.m_closeReason == NI_CANCELLED && !events.m_request && !events.m_ticketRequest &&
        std::chrono::steady_clock::now() < deadline);
    // 关闭回调完成仍不能丢掉两张未领取的票据；保留同一个拥有变量继续领取。
    TLS_CHECK(api.destroyClient(owner.m_client) == NI_INVALID_STATE && owner.m_client == client);
    const int32_t requestResult = api.sendResult(client, requestTicket);
    TLS_CHECK(api.destroyClient(owner.m_client) == NI_INVALID_STATE && owner.m_client == client);
    const int32_t dataResult = api.sendResult(client, dataTicket);
    TLS_CHECK(requestResult < 0 && requestResult != NI_NOT_FOUND && dataResult < 0 && dataResult != NI_NOT_FOUND &&
        api.sendResult(client, requestTicket) == NI_NOT_FOUND && api.sendResult(client, dataTicket) == NI_NOT_FOUND);
    TLS_CHECK(api.destroyClient(owner.m_client) == NI_OK);
    if (!failures.empty()) { throw SenderTestFailure(__FILE__, __LINE__, "SUBMIT_WAIT" + failures); }
    std::printf("SUBMIT_WAIT custom_gate checks=%u first_close=%d cancelled_requests=%u\n", checks, events.m_closeReason, events.m_results);
    return 0;
}

SenderPoolClient::SenderPoolClient() : m_identity(0), m_seen(0), m_closed(0)
{
    std::fill_n(m_ids, 3, uint64_t(0));
}

void SenderPoolClient::onSessionResult(uint64_t generation, uint64_t request, uint32_t product, uint32_t type,
    uint32_t status, const uint8_t* bytes, uint32_t size)
{
    uint32_t index = 0;
    while (index < 3 && m_ids[index] != request)
    {
        ++index;
    }
    if (generation != m_generation || product != 7 || type != kSenderRpcType || status != NI_RPC_SUCCESS ||
        index >= m_identity + 1U || (m_seen & (1U << index)) != 0 || bytes == nullptr || size != 3 ||
        bytes[0] != m_identity || bytes[1] != index || bytes[2] != 0xa7)
    {
        m_error = NI_PROTOCOL_ERROR;
    }
    m_seen |= 1U << index;
    ++m_results;
}

void SenderPoolClient::onSessionClosed(uint64_t generation, int32_t reason, int32_t detail)
{
    (void)detail;
    if (generation != m_generation || reason != NI_OK || ++m_closed != 1)
    {
        m_error = NI_PROTOCOL_ERROR;
    }
}

/** 通过已有父进程 TLS 服务验证两实例真实池配置，失败配置不改变任何实例
@param [in] pid 父进程真实测试租约
@param [in] options 已成功互通的客户端参数
*/
static void CheckFacadePoolIsolation(int32_t pid, const NetSenderGatewayOptions& options)
{
    SenderPoolClient events[2];
    size_t requestGrowth[2] = {};
    size_t submissionGrowth[2] = {};
    SenderTestClient owners[2];
    NetSender& api = NetSender::instance();
    for (uint32_t index = 0; index < 2; ++index)
    {
        events[index].m_identity = static_cast<uint8_t>(index + 1);
        TLS_CHECK(api.createClient(owners[index].m_client) == NI_OK && api.prepareGateway(owners[index].m_client) == NI_OK);
        TLS_CHECK(api.backend().configureGateway(owners[index].m_client, pid) == NI_OK &&
            api.configureCompression(owners[index].m_client, &kSenderRpcType, 1) == NI_OK);
        LockFreeHashMapPoolConfig requests;
        requests.initialCapacity = 0;
        requests.maximumCapacity = index + 2;
        // 桌面公开门面由同一个生命周期执行者推进，真实增长量不跨线程访问。
        requests.m_onGrowth = [&, index](size_t added, uint64_t)
        {
            requestGrowth[index] += added;
        };
        NetSenderSubmissionPools pools;
        pools.m_requests.initialCapacity = 0;
        pools.m_requests.maximumCapacity = index + 2;
        // 初值零使忽略配置的实现无法靠默认预分配冒充真实生效。
        pools.m_requests.m_onGrowth = [&, index](size_t added, uint64_t)
        {
            submissionGrowth[index] += added;
        };
        TLS_CHECK(api.configureRequestPool(owners[index].m_client, requests) == NI_OK &&
            api.configureSubmissionPools(owners[index].m_client, pools) == NI_OK);
    }
    LockFreeHashMapPoolConfig invalid;
    invalid.initialCapacity = 4;
    invalid.maximumCapacity = 1;
    NetSenderSubmissionPools invalidPools;
    invalidPools.m_requests = invalid;
    TLS_CHECK(api.configureRequestPool(owners[0].m_client, invalid) == NI_INVALID_ARGUMENT &&
        api.configureSubmissionPools(owners[0].m_client, invalidPools) == NI_INVALID_ARGUMENT);
    for (uint32_t index = 0; index < 2; ++index)
    {
        TLS_CHECK(api.connectGateway(owners[index].m_client, options, &events[index]) == NI_OK);
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (events[0].m_ready != 1 || events[1].m_ready != 1)
    {
        TLS_CHECK(std::chrono::steady_clock::now() < deadline);
        for (uint32_t index = 0; index < 2; ++index)
        {
            TLS_CHECK(api.pollGateway(owners[index].m_client) == NI_READY && !events[index].m_error);
        }
        CSystem::Sleep(1);
    }
    for (uint32_t slot = 0; slot < 3; ++slot)
    {
        for (uint32_t index = 0; index < 2; ++index)
        {
            if (slot < index + 2)
            {
                TLS_CHECK(api.beginRequest(owners[index].m_client, 7, kSenderRpcType, 5000, events[index].m_ids[slot]) == NI_OK);
            }
        }
    }
    for (uint32_t index = 0; index < 2; ++index)
    {
        uint64_t rejected = 99;
        TLS_CHECK(api.beginRequest(owners[index].m_client, 7, kSenderRpcType, 5000, rejected) == NI_LIMIT_EXCEEDED && rejected == 0);
        TLS_CHECK(submissionGrowth[index] == index + 2 && requestGrowth[index] == 0);
        for (uint32_t slot = 0; slot < index + 2; ++slot)
        {
            const uint8_t body[3] = {static_cast<uint8_t>(index + 1), static_cast<uint8_t>(slot), 0xa7};
            TLS_CHECK(api.postRequest(owners[index].m_client, events[index].m_ids[slot], body, sizeof(body)) == NI_OK);
        }
    }
    while (events[0].m_results != 2 || events[1].m_results != 3)
    {
        TLS_CHECK(std::chrono::steady_clock::now() < deadline);
        for (uint32_t index = 0; index < 2; ++index)
        {
            TLS_CHECK(api.pollGateway(owners[index].m_client) == NI_READY && !events[index].m_error);
        }
        CSystem::Sleep(1);
    }
    TLS_CHECK(requestGrowth[0] == 2 && requestGrowth[1] == 3);
    for (uint32_t index = 0; index < 2; ++index)
    {
        api.closeGateway(owners[index].m_client);
        while (api.pollGateway(owners[index].m_client) == NI_READY)
        {
            TLS_CHECK(std::chrono::steady_clock::now() < deadline);
            CSystem::Sleep(1);
        }
        TLS_CHECK(events[index].m_closed == 1 && !events[index].m_error && api.destroyClient(owners[index].m_client) == NI_OK);
        if (index == 0)
        {
            TLS_CHECK(api.gatewayReady(owners[1].m_client));
        }
    }
    std::printf("FACADE_DESKTOP_POOLS capacities=2,3 requests=5 rollback=1 independent_close=1\n");
}

int SenderTlsChild(const char* pidText)
{
    unsigned pid = 0;
    TLS_CHECK(PlatformTest::caseNumber(pidText, INT32_MAX, pid) && *pidText == 0 && CSystem::isProcessLeaseReady(kSenderTlsRole, pid));
    size_t connectionGrowth = 0, requestGrowth = 0, submissionGrowth = 0;
    uint32_t directConfigurations = 0;
    NetExecution execution;
    SenderTlsClient events;
    SenderTestClient client;
    NetSender& api = NetSender::instance();
    NetSenderDesktopConfig config;
    config.m_context = &directConfigurations;
    config.m_configure = [](void*, NetClientSession& session, NetSenderDispatch&, NetSenderLocalInbox&) -> int32_t {
        NetHeartbeatConfig heartbeat;
        heartbeat.m_pingIntervalMs = 80;
        heartbeat.m_pongTimeoutMs = 2000;
        heartbeat.m_receiveTimeoutMs = 4000;
        return session.configureHeartbeat(heartbeat);
    };
    // context 指向本轮实际直连配置调用次数；无效连接不得到达此资源边界。
    config.m_configureDirect = [](void* context, NetSenderLocal& local) -> int32_t {
        ++*static_cast<uint32_t*>(context);
        NetSenderLocalPolicy policy;
        policy.m_pingIntervalMs = 7;
        policy.m_pongTimeoutMs = 13;
        policy.m_idleTimeoutMs = 25;
        return local.configurePolicy(policy);
    };
    TLS_CHECK(api.backend().createClient(client.m_client, config) == NI_OK && api.prepareGateway(client.m_client) == NI_OK);
    TLS_CHECK(api.backend().configureGateway(client.m_client, static_cast<int32_t>(pid)) == NI_OK &&
        api.configureCompression(client.m_client, &kSenderRpcType, 1) == NI_OK);
    NetConnectionPoolConfig connection;
    connection.m_dataRecords.initialCapacity = 0;
    connection.m_dataRecords.maximumCapacity = 4;
    connection.m_dataRecords.m_onGrowth = [&](size_t added, uint64_t) { connectionGrowth += added; };
    LockFreeHashMapPoolConfig requests;
    requests.initialCapacity = 0;
    requests.maximumCapacity = 4;
    requests.m_onGrowth = [&](size_t added, uint64_t) { requestGrowth += added; };
    NetSenderSubmissionPools submission;
    submission.m_fronts.initialCapacity = 0;
    submission.m_fronts.maximumCapacity = 4;
    submission.m_fronts.m_onGrowth = [&](size_t added, uint64_t) { submissionGrowth += added; };
    TLS_CHECK(api.configureConnectionPools(client.m_client, connection) == NI_OK &&
        api.configureRequestPool(client.m_client, requests) == NI_OK && api.configureSubmissionPools(client.m_client, submission) == NI_OK);
    static const uint8_t ca[] = TEST_CA_CRT_RSA_SHA256_PEM;
    NetSenderGatewayOptions options = {};
    options.m_network.structSize = sizeof(options.m_network);
    options.m_network.version = 1;
    options.m_network.platform = 1;
    options.m_network.capabilities = kSenderCapabilities;
    options.m_network.maxRequests = 4;
    options.m_network.maxChunk = 4096;
    options.m_network.handshakeTimeoutMs = 5000;
    options.m_network.device[0] = 13;
    options.m_network.tls.hostname = "localhost";
    options.m_network.tls.authority = ca;
    options.m_network.tls.authoritySize = sizeof(ca);
    unsigned connectEntropyCalls = 0;
    options.m_network.tls.entropyContext = &connectEntropyCalls;
    // 观察无效连接是否越过随机边界；更正后保留同一真实系统随机源。
    options.m_network.tls.entropy = [](void* context, uint8_t* bytes, uint32_t size) -> int32_t
    {
        ++*static_cast<unsigned*>(context);
        return CSystem::secureRandomBytesCallback(nullptr, bytes, size);
    };
    NetSenderGatewayOptions invalidOptions = options;
    invalidOptions.m_network.maxRequests = 0;
    TLS_CHECK(api.connectGateway(client.m_client, invalidOptions, &events) == NI_INVALID_ARGUMENT &&
        connectEntropyCalls == 0 && directConfigurations == 0 &&
        api.gatewayGeneration(client.m_client) == 0 && events.m_ready == 0);
    const int32_t connected = api.connectGateway(client.m_client, options, &events);
    TLS_CHECK(connected == NI_OK && directConfigurations == 1 && connectEntropyCalls != 0);
    // 普通 RPC 首次提交才应占用三层独立物理槽，在建连接时仍为零。
    TLS_CHECK(connectionGrowth == 0 && requestGrowth == 0 && submissionGrowth == 0);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    uint8_t body[kSenderBodySize];
    for (uint32_t i = 0; i < sizeof(body); ++i) { body[i] = BodyByte(i); }
    uint64_t& requestTicket = client.m_requestTicket;
    uint64_t& dataTicket = client.m_dataTicket;
    bool requestDelivered = false, dataDelivered = false;
    while (!events.m_error && (!dataDelivered || !events.m_dataAcks) && std::chrono::steady_clock::now() < deadline)
    {
        const int32_t progress = api.pollGateway(client.m_client);
        if (progress != NI_READY) { events.m_error = progress < 0 ? progress : NI_INVALID_STATE; break; }
        if (events.m_idleVerified && !events.m_request)
        {
            events.m_error = api.beginRequest(client.m_client, 7, kSenderRpcType, 5000, events.m_request);
            if (!events.m_error) { events.m_error = api.postRequest(client.m_client, events.m_request, body, sizeof(body)); }
        }
        if (events.m_results == 1 && events.m_events == 1 && !events.m_ticketRequest)
        {
            TLS_CHECK(api.beginRequest(client.m_client, 7, kSenderRpcType, 5000, events.m_ticketRequest) == NI_OK &&
                events.m_ticketRequest && events.m_ticketRequest != events.m_request);
            TLS_CHECK(api.beginSendRequest(client.m_client, events.m_ticketRequest, body, sizeof(body), requestTicket) == NI_OK &&
                requestTicket && api.sendResult(client.m_client, requestTicket) == NI_READY);
        }
        if (requestTicket && !requestDelivered)
        {
            const int32_t result = api.sendResult(client.m_client, requestTicket);
            TLS_CHECK(result == NI_READY || result == NI_OK);
            requestDelivered = result == NI_OK;
            if (requestDelivered) { TLS_CHECK(api.sendResult(client.m_client, requestTicket) == NI_NOT_FOUND); }
        }
        if (requestDelivered && events.m_results == 2 && !dataTicket)
        {
            NetInterfaceFrame frame = {7, 432, 19, NI_DATA, sizeof(kSenderStreamBytes), kSenderStreamBytes};
            TLS_CHECK(api.beginSendData(client.m_client, frame, dataTicket) == NI_OK && dataTicket && dataTicket != requestTicket &&
                api.sendResult(client.m_client, dataTicket) == NI_READY);
        }
        if (dataTicket && !dataDelivered)
        {
            const int32_t result = api.sendResult(client.m_client, dataTicket);
            TLS_CHECK(result == NI_READY || result == NI_OK);
            dataDelivered = result == NI_OK;
            if (dataDelivered) { TLS_CHECK(api.sendResult(client.m_client, dataTicket) == NI_NOT_FOUND); }
        }
        CSystem::Sleep(1);
    }
    TLS_CHECK(!events.m_error && events.m_idleVerified && requestDelivered && dataDelivered && events.m_dataAcks == 1 &&
        std::chrono::steady_clock::now() < deadline);
    NetInterfaceFrame replay = {7, kSenderReplayRequest, 19, NI_DATA, sizeof(kSenderStreamBytes), kSenderStreamBytes};
    NetSenderExecutionScope scope(execution);
    execution.beginLocal();
    TLS_CHECK(api.postData(client.m_client, replay) == NI_OK);
    const uint32_t defaultWait = execution.remainingWaitMs(100);
    const auto closing = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (events.m_closeReason == NI_OK && std::chrono::steady_clock::now() < closing)
    {
        api.pollGateway(client.m_client);
        CSystem::Sleep(1);
    }
    TLS_CHECK(events.m_closeReason == NI_PROTOCOL_ERROR && std::chrono::steady_clock::now() < closing);
    execution.beginLocal();
    api.closeGateway(client.m_client);
    const uint32_t terminalWait = execution.remainingWaitMs(100);
    std::printf("SUBMIT_WAIT default_gate post_data=%u/0 closed=%u/100\n", defaultWait, terminalWait);
    TLS_CHECK(api.destroyClient(client.m_client) == NI_OK);
    TLS_CHECK(connectionGrowth > 0 && requestGrowth > 0 && submissionGrowth > 0);
    if (events.m_error || events.m_ready != 1 || events.m_results != 2 || events.m_events != 1 || events.m_dataAcks != 1 ||
        !requestDelivered || !dataDelivered)
    {
        throw SenderTestFailure(__FILE__, __LINE__, CStringManager::Format(
            "client error=%d ready=%u rpc=%u event=%u ack=%u requestDelivered=%d dataDelivered=%d",
            events.m_error, events.m_ready, events.m_results, events.m_events, events.m_dataAcks, int(requestDelivered), int(dataDelivered)));
    }
    SenderSubmissionCloseClient explicitClose, scopeExit;
    TLS_CHECK(CheckSubmissionWait(static_cast<int32_t>(pid), options, explicitClose, false) == 0);
    TLS_CHECK(CheckSubmissionWait(static_cast<int32_t>(pid), options, scopeExit, true) == 0);
    TLS_CHECK(!scopeExit.m_error && scopeExit.m_closeReason == NI_CANCELLED && scopeExit.m_results == 2 &&
        !scopeExit.m_request && !scopeExit.m_ticketRequest && NetSender::backend().processWork().receiveBufferCount() == 0);
    std::printf("SUBMIT_SCOPE_EXIT cancelled=%u receiver_released=1\n", scopeExit.m_results);
    CheckFacadePoolIsolation(static_cast<int32_t>(pid), options);
    TLS_CHECK(defaultWait == 0 && terminalWait == 100);
    return 0;
}

SenderChannelProbe::SenderChannelProbe() : m_expected(0), m_sequence(0), m_ready(0), m_frames(0), m_closed(0),
    m_stopChannel(nullptr), m_stopAtFrame(false), m_inCallback(false), m_failed(false)
{
}

void SenderChannelProbe::onReady(uint64_t peer)
{
    if (peer != m_expected || ++m_ready != 1) { m_failed = true; }
    if (m_stopChannel && !m_stopAtFrame)
    {
        m_inCallback = true;
        m_stopChannel->shutdown();
        m_inCallback = false;
    }
}

bool SenderChannelProbe::onFrame(uint64_t peer, const NetInterfaceFrame& frame)
{
    if (peer != m_expected || frame.m_kind != NI_EVENT || frame.m_requestId != m_sequence ||
        frame.m_productId != 7 || frame.m_messageType != 19 || frame.m_payloadSize != sizeof(kSenderStreamBytes) ||
        !frame.m_payload || std::memcmp(frame.m_payload, kSenderStreamBytes, sizeof(kSenderStreamBytes)) || ++m_frames != 1)
    {
        m_failed = true;
    }
    if (m_stopChannel && m_stopAtFrame)
    {
        m_inCallback = true;
        m_stopChannel->shutdown();
        m_inCallback = false;
    }
    return true;
}

void SenderChannelProbe::onClosed(uint64_t peer, int32_t reason, int32_t detail)
{
    ++m_closed;
    if (peer != m_expected || m_inCallback || m_frames != (m_stopChannel && !m_stopAtFrame ? 0U : 1U) || m_closed != 1 ||
        reason != (m_stopChannel ? NI_CANCELLED : NI_OK) || detail != 0)
    {
        m_failed = true;
    }
}

int SenderChannelChild(const char* pidText)
{
    unsigned pid = 0;
    TLS_CHECK(PlatformTest::caseNumber(pidText, INT32_MAX, pid) && !*pidText && CSystem::isProcessLeaseReady(kSenderTlsRole, pid));
    NetSenderLocalInbox inbox;
    ProcessWork& receiver = NetSender::backend().processWork();
    TLS_CHECK(receiver.addProcessReceiveCallback(&inbox));
    const auto stop = [](ProcessWork* work) { work->uninitReceive(); };
    std::unique_ptr<ProcessWork, decltype(stop)> guard(&receiver, stop);
    TLS_CHECK(receiver.initReceive(16452, 8));
    static const uint8_t authority[] = TEST_CA_CRT_RSA_SHA256_PEM;
    NetInterfaceTlsOptions tls = {};
    tls.hostname = "localhost";
    tls.authority = authority;
    tls.authoritySize = sizeof(authority);
    SenderChannelProbe observer;
    NetSenderClientChannel channel(inbox, static_cast<int32_t>(pid));
    NetConnectionPoolConfig connection;
    TLS_CHECK(channel.configureConnectionPools(connection) == NI_OK);
    connection.m_progressFrameBudget = 0;
    TLS_CHECK(channel.configureConnectionPools(connection) == NI_INVALID_ARGUMENT);
    uint64_t previous = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    for (unsigned i = 0; i < 2; ++i)
    {
        observer.m_ready = observer.m_frames = observer.m_closed = 0;
        observer.m_sequence = kSenderProbeFirst + i;
        TLS_CHECK(channel.connect("local", 1, tls, &observer, observer.m_expected) == NI_OK && observer.m_expected > previous);
        while (!observer.m_failed && !observer.m_ready && std::chrono::steady_clock::now() < deadline && channel.poll()) { CSystem::Sleep(1); }
        TLS_CHECK(!observer.m_failed && observer.m_ready == 1 && std::chrono::steady_clock::now() < deadline);
        NetInterfaceFrame frame = {7, observer.m_sequence, 19, NI_EVENT, sizeof(kSenderStreamBytes), kSenderStreamBytes};
        if (previous)
        {
            channel.close(previous, NI_TIMEOUT);
            TLS_CHECK(channel.send(previous, frame) < 0 && channel.outputState(previous) < 0 &&
                channel.configureCompression(previous, &kSenderRpcType, 1, true) < 0 && channel.configureCompact(previous, true) < 0);
        }
        TLS_CHECK(channel.configureCompression(observer.m_expected, nullptr, 0, false) == NI_OK &&
            channel.configureCompact(observer.m_expected, i != 0) == NI_OK && channel.outputState(observer.m_expected) >= NI_OK &&
            channel.send(observer.m_expected, frame) == NI_OK);
        while (!observer.m_failed && !observer.m_frames && std::chrono::steady_clock::now() < deadline && channel.poll()) { CSystem::Sleep(1); }
        TLS_CHECK(!observer.m_failed && observer.m_frames == 1 && !observer.m_closed && std::chrono::steady_clock::now() < deadline);
        channel.close(observer.m_expected, 0);
        while (!observer.m_failed && !observer.m_closed && std::chrono::steady_clock::now() < deadline && channel.poll()) { CSystem::Sleep(1); }
        TLS_CHECK(!observer.m_failed && observer.m_closed == 1 && !channel.poll() && std::chrono::steady_clock::now() < deadline);
        previous = observer.m_expected;
    }
    observer.m_stopChannel = &channel;
    observer.m_sequence = kSenderProbeFirst + 2;
    for (unsigned i = 0; i < 2; ++i)
    {
        observer.m_stopAtFrame = (i == 0);
        observer.m_ready = observer.m_frames = observer.m_closed = 0;
        TLS_CHECK(channel.connect("local", 1, tls, &observer, observer.m_expected) == NI_OK && observer.m_expected > previous);
        const unsigned& trigger = observer.m_stopAtFrame ? observer.m_frames : observer.m_ready;
        while (!trigger && std::chrono::steady_clock::now() < deadline)
        {
            const bool active = channel.poll();
            if (trigger) { TLS_CHECK(!active); break; }
            TLS_CHECK(active && !observer.m_failed);
            CSystem::Sleep(1);
        }
        TLS_CHECK(!observer.m_failed && trigger == 1 && observer.m_ready == 1 && observer.m_closed == 1 &&
            std::chrono::steady_clock::now() < deadline);
        channel.shutdown();
        TLS_CHECK(!channel.poll() && !observer.m_failed && observer.m_closed == 1);
        previous = observer.m_expected;
    }
    return 0;
}

SenderTlsChildTask::SenderTlsChildTask() : m_status(-1)
{
}

void SenderTlsChildTask::doTask()
{
    try
    {
        std::vector<std::string> args = {CSystem::currentExecutablePathUtf8(), "--tls-fixture", std::to_string(CSystem::currentProcessPid())};
        int result = PlatformTest::runDesktopProcess(args, 15, m_output);
        if (!result)
        {
            args[1] = "--channel-fixture";
            std::string output;
            result = PlatformTest::runDesktopProcess(args, 15, output);
            m_output += output;
        }
        m_status.store(result);
    }
    catch (const std::exception& error) { m_output += error.what(); m_status.store(1); }
    catch (...) { m_output += "Unknown TLS fixture exception"; m_status.store(1); }
}

int SenderTlsNegotiation()
{
    std::vector<uint64_t> lease;
    TLS_CHECK(CSystem::acquireProcessLease(kSenderTlsRole, false, 0, lease, std::to_string(CSystem::currentProcessPid())) == 1);
    bool released = false;
    const std::string leaseScope = std::to_string(CSystem::currentProcessPid());
    const auto release = [&released, &leaseScope](std::vector<uint64_t>* state) {
        released = SenderReleaseTestLease(kSenderTlsRole, leaseScope, *state);
    };
    std::unique_ptr<std::vector<uint64_t>, decltype(release)> leaseGuard(&lease, release);
    NetSenderLocalInbox inbox;
    ProcessWork& receiver = NetSender::backend().processWork();
    TLS_CHECK(receiver.addProcessReceiveCallback(&inbox));
    const auto stop = [](ProcessWork* work) { work->uninitReceive(); };
    std::unique_ptr<ProcessWork, decltype(stop)> receiverGuard(&receiver, stop);
    TLS_CHECK(receiver.initReceive(16452, 8));
    SenderTlsServer server;
    NetSenderLocal local(inbox);
    NetConnectionPoolConfig connection;
    TLS_CHECK(local.configureConnectionPools(connection) == NI_OK);
    connection.m_compressionLevel = 10;
    TLS_CHECK(local.configureConnectionPools(connection) == NI_INVALID_ARGUMENT);
    server.m_local = &local;
    const NetInterfaceTlsOptions options = SenderTlsServer::options();
    TLS_CHECK(local.configureListenerHeartbeat(true) == NI_OK && local.listen(options, &server, 1) == NI_OK &&
        local.configureListenerHeartbeat(false) == NI_INVALID_STATE && CSystem::setProcessLeaseReady(lease, true));
    TLS_CHECK(CheckListenerRetry(local, server, options) == 0);
    TLS_CHECK(CheckPreparedClient(server) == 0);
    std::shared_ptr<SenderTlsChildTask> task(new SenderTlsChildTask);
    CTaskThreadManager& manager = CTaskThreadManager::instance();
    const uint32_t thread = manager.init();
    TLS_CHECK(thread != 0);
    const std::shared_ptr<CTaskThread> worker = manager.getThreadInterface(thread);
    const bool posted = worker && worker->tryPostTask(task, 1, true, false);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(32);
    while (posted && task->m_status.load() == -1 && std::chrono::steady_clock::now() < deadline)
    {
        local.poll();
        CSystem::Sleep(1);
    }
    const bool finished = task->m_status.load() != -1 && std::chrono::steady_clock::now() < deadline;
    TLS_CHECK(manager.waitForEnd(thread).m_status == CTaskThreadOk);
    if (!posted || !finished || task->m_status.load() || server.m_error || server.m_frames != 4 ||
        server.m_sessionPings < 3 || !server.m_sessionPong || !server.m_staleSent || server.m_probes != 2 || server.m_probePongs != 2 ||
        server.m_poolSeen[0] != 3 || server.m_poolSeen[1] != 7)
    {
        throw SenderTestFailure(__FILE__, __LINE__, CStringManager::Format(
            "TLS parent: posted=%d finished=%d child=%d error=%d frames=%u/4 pings=%llu/3+ pong=%d stale=%d probes=%u/2 probePongs=%u/2",
            int(posted), int(finished), task->m_status.load(), server.m_error, server.m_frames,
            static_cast<unsigned long long>(server.m_sessionPings), int(server.m_sessionPong), int(server.m_staleSent), server.m_probes, server.m_probePongs) +
            "\n" + task->m_output);
    }
    if (!task->m_output.empty()) { std::fprintf(stderr, "%s\n", task->m_output.c_str()); }
    while (!SenderTestTlsState(local).m_stopping && std::chrono::steady_clock::now() < deadline)
    {
        local.poll();
        CSystem::Sleep(1);
    }
    TLS_CHECK(SenderTestTlsState(local).m_stopping && IdentityCleared(local) && server.m_error == NI_OK &&
        std::chrono::steady_clock::now() < deadline);
    local.shutdown();
    TLS_CHECK(IdentityCleared(local));
    receiverGuard.reset();
    leaseGuard.reset();
    TLS_CHECK(released);
    std::printf("direct TLS idle pings=%llu server_pong=1 standalone_pongs=%u stale_pong=%d\n",
        static_cast<unsigned long long>(server.m_sessionPings), server.m_probePongs, NI_PROTOCOL_ERROR);
    return 0;
}