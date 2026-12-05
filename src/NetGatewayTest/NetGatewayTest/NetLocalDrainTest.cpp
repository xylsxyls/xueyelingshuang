#include "NetLocalDrainTest.h"
#include "NetLocalDrainFixture.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
#include <cstdio>
#include <stdexcept>

NetLocalDrainEvents::NetLocalDrainEvents() :
m_refuse(true), m_readyCostMs(0), m_bad(false), m_ready(0), m_attempts(0), m_accepted(0), m_closed(0), m_peerLimit(1), m_closedMask(0), m_reason(NI_READY)
{
}
void NetLocalDrainEvents::onLocalReady(uint64_t peer, int32_t pid)
{
    (void)pid;
    m_bad = m_bad || peer != 1 || m_ready != 0 || m_closed != 0;
    ++m_ready;
    NetLocalDrainClock::m_now += m_readyCostMs;
}
bool NetLocalDrainEvents::onLocalFrame(uint64_t peer, const NetInterfaceFrame& frame)
{
    m_bad = m_bad || peer != 1 || m_closed != 0 || frame.m_kind != NI_EVENT || frame.m_productId != 7 ||
        frame.m_messageType != 19 || frame.m_requestId != 23 || frame.m_payloadSize != 1 ||
        !frame.m_payload || frame.m_payload[0] != 0x5a;
    ++m_attempts;
    if (m_refuse)
    {
        return false;
    }
    ++m_accepted;
    return true;
}
void NetLocalDrainEvents::onLocalClosed(uint64_t peer, int32_t reason)
{
    if (peer == 0 || peer > m_peerLimit || peer > 2) { m_bad = true; return; }
    const uint32_t mask = 1U << static_cast<uint32_t>(peer - 1);
    m_bad = m_bad || (m_closedMask & mask) != 0;
    m_closedMask |= mask;
    if (m_closed == 0)
    {
        m_reason = reason;
    }
    ++m_closed;
}
void NetLocalDrainEvents::onRawLocalReady(uint64_t peer, int32_t pid)
{
    onLocalReady(peer, pid);
}
bool NetLocalDrainEvents::onRawLocalRecord(uint64_t peer, const NetInterfaceTunnelRecord& record)
{
    m_bad = m_bad || peer != 1 || m_closed != 0 || record.m_kind != NI_TUNNEL_BYTES ||
        record.m_product != 7 || record.m_channel != 9 || record.m_size != 1 || !record.m_data || record.m_data[0] != 0x5a;
    ++m_attempts;
    if (m_refuse)
    {
        return false;
    }
    ++m_accepted;
    return true;
}
void NetLocalDrainEvents::onRawLocalClosed(uint64_t peer, int32_t reason)
{
    onLocalClosed(peer, reason);
}

/** 搬运真实TLS输出，不制造认证成功状态
@param [in,out] from,to 两个真实协议连接
@return 本轮可用输出均完整转交时true
*/
static bool LocalDrainTransfer(NetInterfaceConnection& from, NetInterfaceConnection& to)
{
    const uint8_t* bytes = nullptr;
    uint32_t size = 0, used = 0;
    if (from.peekOutput(bytes, size) < 0)
    {
        return false;
    }
    return size == 0 || (to.feed(bytes, size, used) >= 0 && used == size && from.consumeOutput(used) >= 0);
}

/** 首条完整输入先被业务拒收，再在排空期限附近重试
@param [in] tls 使用真实TLS连接或透明解码器
@param [in] ended true有序END，false反向运输失效
@param [in] origin 排空起点0或1000
@param [in] elapsed 恢复接纳前经过99/100/101毫秒
@param [in] duringReady 在同轮就绪回调中从截止前一毫秒推进时钟
@return 截止前只消费一次，截止及之后不再回调并按原状态唯一关闭
*/
static bool LocalDrainScenario(bool tls, bool ended, uint64_t origin, uint32_t elapsed, bool duringReady)
{
    NetLocalDrainClock::m_now = origin;
    NetLocalDrainEvents events;
    NetDrainLocalInbox inbox;
    NetDrainLocalState state(inbox);
    state.m_now = origin;
    state.m_policy.m_drainTimeoutMs = 100;
    state.m_policy.m_backpressureMs = 10000;
    state.m_policy.m_pingIntervalMs = 60000;
    state.m_policy.m_idleTimeoutMs = 60000;
    state.m_listenerHeartbeat = true;
    if (state.preparePeers(1) != NI_OK)
    {
        return false;
    }
    NetObjectReference<NetDrainLocalPeer> entry;
    if (state.m_peerPool->create(entry) != NI_OK)
    {
        return false;
    }
    entry->m_pid = state.m_pid;
    state.m_peers.insert(std::make_pair(UINT64_C(1), std::move(entry)));
    NetDrainLocalPeer& peer = *state.m_peers.begin()->second;
    const uint8_t body = 0x5a;
    if (tls)
    {
        state.m_listener = &events;
        peer.m_connection.reset(new NetInterfaceConnection(NetInterfaceTlsTestPair::options(false, "localhost")));
        NetInterfaceConnection remote(NetInterfaceTlsTestPair::options(true, nullptr));
        for (uint32_t step = 0; step < 4096; ++step)
        {
            if (peer.m_connection->progress(origin) < 0 || remote.progress(origin) < 0 ||
                !LocalDrainTransfer(*peer.m_connection, remote) || !LocalDrainTransfer(remote, *peer.m_connection))
            {
                return false;
            }
            if (peer.m_connection->status() == NET_INTERFACE_TLS_READY && remote.status() == NET_INTERFACE_TLS_READY)
            {
                break;
            }
        }
        if (peer.m_connection->status() != NET_INTERFACE_TLS_READY || remote.status() != NET_INTERFACE_TLS_READY)
        {
            return false;
        }
        NetInterfaceFrame frame = {7, 23, 19, NI_EVENT, 1, &body};
        if (remote.send(frame) != NI_OK)
        {
            return false;
        }
        NetInterfaceFrame input = {};
        for (uint32_t step = 0; step < 64 && peer.m_connection->peek(input) != NI_READY; ++step)
        {
            if (remote.progress(origin) < 0 || !LocalDrainTransfer(remote, *peer.m_connection) ||
                peer.m_connection->progress(origin) < 0)
            {
                return false;
            }
        }
        if (peer.m_connection->peek(input) != NI_READY)
        {
            return false;
        }
        if (!duringReady)
        {
            state.pumpTls(1, peer);
        }
    }
    else
    {
        state.m_rawListener = &events;
        peer.m_rawDecoder.reset(new NetInterfaceTunnel());
        uint8_t bytes[64] = {};
        uint32_t size = 0, used = 0;
        NetInterfaceTunnelRecord record = {};
        record.m_kind = NI_TUNNEL_BYTES; record.m_product = 7; record.m_channel = 9;
        record.m_data = &body; record.m_size = 1;
        if (NetInterfaceTunnel::encode(record, bytes, sizeof(bytes), size) != NI_OK ||
            peer.m_rawDecoder->feed(bytes, size, used) < 0 || used != size)
        {
            return false;
        }
        if (!duringReady)
        {
            state.pumpRaw(1, peer);
        }
    }
    if (events.m_bad || events.m_ready != (duringReady ? 0U : 1U) ||
        events.m_attempts != (duringReady ? 0U : 1U) || events.m_accepted != 0 || events.m_closed != 0)
    {
        return false;
    }
    peer.drain(origin, ended);
    events.m_refuse = false;
    events.m_readyCostMs = duringReady ? elapsed - 99 : 0;
    NetLocalDrainClock::m_now = state.m_now = origin + (duringReady ? 99 : elapsed);
    state.pump(1, peer);
    const bool timely = elapsed < 100;
    const bool passed = !events.m_bad && events.m_ready == 1 && events.m_attempts == (duringReady ? 0U : 1U) + (timely ? 1U : 0U) &&
        events.m_accepted == (timely ? 1U : 0U) &&
        (timely || (peer.m_phase == NET_LOCAL_CLOSED && peer.m_reason == (ended ? NI_TIMEOUT : NI_TRUNCATED)));
    std::printf("LOCAL_DRAIN tls=%u ended=%u origin=%llu elapsed=%u duringReady=%u attempts=%u accepted=%u phase=%d reason=%d %s\n",
        tls ? 1U : 0U, ended ? 1U : 0U, static_cast<unsigned long long>(origin), elapsed, duringReady ? 1U : 0U, events.m_attempts,
        events.m_accepted, static_cast<int>(peer.m_phase), peer.m_reason, passed ? "PASS" : "FAIL");
    state.shutdown();
    return passed && !events.m_bad && events.m_closed == 1;
}

// 只有本翻译单元实例化此模板，登记地址不暴露到生产库
LocalDrainStateMember LocalDrainStateSlot::m_value = nullptr;
template struct LocalDrainRegisterMember<&NetDrainLocal::m_state>;

LocalDrainIpcScope::LocalDrainIpcScope()
{
    NetLocalDrainIpc::m_enabled = true;
    NetLocalDrainIpc::m_advance = 0;
    NetLocalDrainIpc::m_writes[0] = NetLocalDrainIpc::m_writes[1] = NetLocalDrainIpc::m_writes[2] = 0;
}

LocalDrainIpcScope::~LocalDrainIpcScope()
{
    NetLocalDrainIpc::m_enabled = false;
}

/** 用真实 Local 队列和 TLS 核对同轮分片及后续通道不得跨原截止发布
@param [in] tls true 使用真实 TLS 输出，false 使用透明 NTW3
@param [in] origin 单调起点，覆盖零和非零
@param [in] scenario 0 截止前全部通过，1/2 首次提交跨界，3/4 轮首已到期
@return 各代次的实际发布次数和原截止保存符合预期时 true
*/
static bool LocalOutputDeadline(bool tls, uint64_t origin, uint32_t scenario)
{
    LocalDrainIpcScope observation;
    NetLocalDrainClock::m_now = origin;
    NetLocalDrainEvents events;
    events.m_peerLimit = 2;
    NetDrainLocalInbox inbox;
    NetDrainLocal local(inbox);
    if (LocalDrainStateSlot::m_value == nullptr) { return false; }
    NetDrainLocalState& state = *(local.*LocalDrainStateSlot::m_value);
    state.m_started = true;
    state.m_listenerHeartbeat = true;
    state.m_policy.m_processCheckMs = 10000;
    state.m_policy.m_ackTimeoutMs = 10000;
    if (tls) { state.m_listener = &events; }
    else { state.m_rawListener = &events; }
    if (state.preparePeers(2) != NI_OK) { return false; }
    std::vector<uint8_t> body(16384, 0x5a);
    for (uint64_t id = 1; id <= 2; ++id)
    {
        NetObjectReference<NetDrainLocalPeer> entry;
        if (state.m_peerPool->create(entry) != NI_OK) { return false; }
        state.m_peers.insert(std::make_pair(id, entry));
        NetDrainLocalPeer& peer = *entry;
        peer.m_pid = state.m_pid;
        peer.m_local[0] = static_cast<uint8_t>(id);
        peer.m_remote[0] = static_cast<uint8_t>(id + 10);
        peer.m_remoteKnown = true;
        peer.m_ready = true;
        if (tls)
        {
            peer.m_connection.reset(new NetInterfaceConnection(NetInterfaceTlsTestPair::options(false, "localhost")));
            NetInterfaceConnection remote(NetInterfaceTlsTestPair::options(true, nullptr));
            for (uint32_t step = 0; step < 4096; ++step)
            {
                if (peer.m_connection->progress(origin) < 0 || remote.progress(origin) < 0 ||
                    !LocalDrainTransfer(*peer.m_connection, remote) || !LocalDrainTransfer(remote, *peer.m_connection))
                {
                    return false;
                }
                if (peer.m_connection->status() == NET_INTERFACE_TLS_READY && remote.status() == NET_INTERFACE_TLS_READY) { break; }
            }
            if (peer.m_connection->status() != NET_INTERFACE_TLS_READY || remote.status() != NET_INTERFACE_TLS_READY) { return false; }
            NetInterfaceFrame frame = {7, 23, 19, NI_EVENT, static_cast<uint32_t>(body.size()), body.data()};
            if (local.send(id, frame) != NI_OK || local.send(id, frame) != NI_OK) { return false; }
        }
        else
        {
            peer.m_rawDecoder.reset(new NetInterfaceTunnel);
            NetInterfaceTunnelRecord record = {};
            record.m_kind = NI_TUNNEL_BYTES; record.m_product = 7; record.m_channel = 9;
            record.m_data = body.data(); record.m_size = static_cast<uint32_t>(body.size());
            if (local.sendRecord(id, record) != NI_OK || local.sendRecord(id, record) != NI_OK) { return false; }
        }
        if (local.limitOutput(id, 0) != NI_INVALID_ARGUMENT ||
            local.limitOutput(id, origin + 200) != NI_OK || local.limitOutput(id, origin + 100) != NI_OK ||
            local.limitOutput(id, origin + 300) != NI_OK || peer.m_outputDeadline != origin + 100)
        {
            return false;
        }
    }
    if (local.limitOutput(3, origin + 100) != NI_INVALID_STATE) { return false; }
    NetLocalDrainClock::m_now = origin + (scenario >= 3 ? 100 + scenario - 3 : 99);
    NetLocalDrainIpc::m_advance = scenario == 1 || scenario == 2 ? scenario : 0;
    local.poll();
    const uint32_t first = NetLocalDrainIpc::m_writes[1], second = NetLocalDrainIpc::m_writes[2];
    const bool passed = scenario == 0 ? first >= 2 && second >= 2 :
        first == (scenario < 3 ? 1U : 0U) && second == 0;
    // 再次推进和显式关闭均不允许恢复原数据发布。
    local.poll();
    local.shutdown();
    std::printf("LOCAL_OUTPUT tls=%u origin=%llu scenario=%u first=%u second=%u %s\n",
        tls ? 1U : 0U, static_cast<unsigned long long>(origin), scenario, first, second, passed ? "PASS" : "FAIL");
    return passed && !events.m_bad && events.m_closed == 2 && (scenario == 0 || events.m_reason == NI_TIMEOUT) &&
        NetLocalDrainIpc::m_writes[1] == first && NetLocalDrainIpc::m_writes[2] == second;
}

void NetLocalDrainTest::run()
{
    uint32_t failures = 0;
    for (bool tls : {false, true})
    {
        for (uint64_t origin : {UINT64_C(0), UINT64_C(1000)})
        {
            for (uint32_t scenario = 0; scenario < 5; ++scenario)
            {
                if (!LocalOutputDeadline(tls, origin, scenario)) { ++failures; }
            }
        }
    }
    for (bool tls : {false, true})
    {
        for (bool ended : {false, true})
        {
            for (uint64_t origin : {UINT64_C(0), UINT64_C(1000)})
            {
                for (uint32_t elapsed = 99; elapsed <= 101; ++elapsed)
                {
                    for (bool duringReady : {false, true})
                    {
                        if (!LocalDrainScenario(tls, ended, origin, elapsed, duringReady))
                        {
                            ++failures;
                        }
                    }
                }
            }
        }
    }
    if (failures != 0)
    {
        throw std::runtime_error("local original drain deadline failed");
    }
}
#endif