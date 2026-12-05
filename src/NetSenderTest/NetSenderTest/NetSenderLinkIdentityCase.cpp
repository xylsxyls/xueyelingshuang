#include "NetSenderLinkIdentityCase.h"
#include "NetSender/NetSenderLinkState.h"
#include "NetSenderServiceWhiteBoxCases.h"
#include <cstring>

/** 检查测试链路持有的私钥副本及相应借用均已清除
@param [in] link 当前测试持有的管理运输
@return 容器、私钥指针及长度均为空时为 true
*/
static bool Clean(NetSenderLink& link)
{
    const NetSenderLinkState& state = NetSenderServiceWhiteBoxCases::linkState(link);
    return state.m_privateKey.empty() && !state.m_options.m_tls.privateKey && !state.m_options.m_tls.privateKeySize;
}

NetSenderLinkIdentityCase::NetSenderLinkIdentityCase() : m_live(nullptr), m_closeCalls(0), m_deferred(false), m_startClean(false) {}

void NetSenderLinkIdentityCase::verifyStarts(NetSenderLink& link, NetSenderLocalInbox& inbox,
    NetInterfaceLinkTestIdentity& identity, int32_t parent)
{
    const NetInterfaceLinkOptions node = identity.options(true);
    if (!NetSenderServiceWhiteBoxCases::defaultLinkPoolFailure(node))
    {
        throw std::runtime_error("default link record pool failure escaped startup");
    }
    const NetSenderLinkState& state = NetSenderServiceWhiteBoxCases::linkState(link);
    if (state.m_privateKey.size() != node.m_tls.privateKeySize || state.m_privateKey.empty() ||
        state.m_options.m_tls.privateKey != state.m_privateKey.data() || state.m_options.m_tls.privateKey == node.m_tls.privateKey ||
        std::memcmp(state.m_privateKey.data(), node.m_tls.privateKey, state.m_privateKey.size()) != 0)
    {
        throw std::runtime_error("listening identity was not copied");
    }
    NetSenderLink failedListen(inbox), failedConnect(inbox);
    NetInterfaceLinkOptions outgoing = node;
    outgoing.m_tls.server = 0;
    outgoing.m_peerRoles = 0;
    uint64_t peer = 0;
    if (failedListen.listen(node, this) != NI_INVALID_STATE || failedConnect.connect(parent, outgoing, this, peer) != NI_INVALID_STATE ||
        peer != 0 || !NetSenderServiceWhiteBoxCases::linkState(failedListen).m_started || !NetSenderServiceWhiteBoxCases::linkState(failedConnect).m_started)
    {
        throw std::runtime_error("inbox did not reject a second start");
    }
    NetSenderLocalInbox otherInbox;
    NetSenderLink connected(otherInbox);
    NetInterfaceLinkOptions invalid = outgoing;
    invalid.m_name = nullptr;
    if (connected.connect(parent, invalid, this, peer) != NI_INVALID_ARGUMENT ||
        connected.connect(parent, outgoing, this, peer) != NI_OK || !peer)
    {
        throw std::runtime_error("fresh outbound identity setup failed");
    }
    const bool acceptedClean = Clean(connected);
    connected.shutdown();
    m_startClean = Clean(failedListen) && Clean(failedConnect) && acceptedClean;
    m_live = &link;
}

void NetSenderLinkIdentityCase::onLinkClosed(uint64_t peer, int32_t reason)
{
    NetSenderLinkOrderCase::onLinkClosed(peer, reason);
    if (!m_live) { return; }
    ++m_closeCalls;
    m_live->shutdown();
    const NetSenderLinkState& state = NetSenderServiceWhiteBoxCases::linkState(*m_live);
    m_deferred = state.m_polling && state.m_stopping && !state.m_privateKey.empty();
    throw std::runtime_error("test close callback");
}

void NetSenderLinkIdentityCase::verifyStop()
{
    if (!m_live) { throw std::runtime_error("missing live listener"); }
    m_live->shutdown();
    m_live->shutdown();
    std::printf("SENDER_LINK_KEY_CLEANUP starts=%d stopped=%d deferred=%d callbacks=%u\n",
        m_startClean, Clean(*m_live), m_deferred, m_closeCalls);
    if (!m_startClean || m_closeCalls != 1 || !m_deferred || !Clean(*m_live)) { throw std::runtime_error("link identity cleanup failed"); }
    m_live = nullptr;
}