#define NET_GATEWAY_FIXTURE_SERVER
#include "NetGatewayProcessSystem.h"
#undef NET_GATEWAY_FIXTURE_SERVER
#include "CStringManager/CStringManagerAPI.h"
#include "ProcessWork/ProcessWorkAPI.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>

#include "../../NetServerManager/NetServerManager/NetGatewayNode.h"

// 仅本夹具入口在创建工作线程前设置；工作线程运行期间不再修改。
static bool g_observeCredit = false;

NetFixturePublicListenerTag::Type NetFixturePublicListenerTag::m_value = nullptr;
NetFixtureListenerOwnerTag::Type NetFixtureListenerOwnerTag::m_value = nullptr;
template struct NetFixtureMember<NetFixturePublicListenerTag, &NetGatewayNode::m_publicListener>;
template struct NetFixtureMember<NetFixtureListenerOwnerTag, &NetGatewayNodeListener::m_owner>;

NetFixtureCreditObserver::NetFixtureCreditObserver(NetGatewayNode& node) :
m_listener(node.*NetFixturePublicListenerTag::m_value), m_previous(nullptr)
{
    if (g_observeCredit)
    {
        m_previous = m_listener.*NetFixtureListenerOwnerTag::m_value;
        m_listener.*NetFixtureListenerOwnerTag::m_value = this;
    }
}

NetFixtureCreditObserver::~NetFixtureCreditObserver()
{
    if (m_previous != nullptr) { m_listener.*NetFixtureListenerOwnerTag::m_value = m_previous; }
}

void NetFixtureCreditObserver::onLinkReady(uint64_t peer, const NetInterfaceLinkPeer& identity)
{
    m_previous->onLinkReady(peer, identity);
}

bool NetFixtureCreditObserver::onLinkControl(uint64_t peer, const NetInterfaceFrame& frame)
{
    if (frame.m_kind == NI_EVENT && frame.m_messageType == NI_GATEWAY_CREDIT)
    {
        std::printf("FIXTURE_CREDIT peer=%llu product=%u request=%llu size=%u bytes=",
            static_cast<unsigned long long>(peer), frame.m_productId,
            static_cast<unsigned long long>(frame.m_requestId), frame.m_payloadSize);
        if (frame.m_payload != nullptr && frame.m_payloadSize <= 256)
        {
            for (uint32_t index = 0; index < frame.m_payloadSize; ++index) { std::printf("%02x", frame.m_payload[index]); }
        }
        std::puts("");
        std::fflush(stdout);
    }
    return m_previous->onLinkControl(peer, frame);
}

bool NetFixtureCreditObserver::onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& record)
{
    return m_previous->onLinkRecord(peer, record);
}

void NetFixtureCreditObserver::onLinkClosed(uint64_t peer, int32_t reason)
{
    std::printf("FIXTURE_CLOSED peer=%llu reason=%d\n", static_cast<unsigned long long>(peer), reason);
    std::fflush(stdout);
    m_previous->onLinkClosed(peer, reason);
}

NetFixtureObservedNode::NetFixtureObservedNode(const std::string& name, const std::string& certificate, const std::string& privateKey,
    const NetServerResourceConfig& resources, bool useHostPools) :
NetGatewayNode(name, certificate, privateKey, resources, useHostPools), m_observer(*this)
{

}

NetFixtureObservedNode::~NetFixtureObservedNode()
{

}

// 当前生产执行循环只在本测试TU将栈节点替换为带透明观察器的派生类型。
#define NetGatewayNode NetFixtureObservedNode
#include "../../NetServerManager/NetServerManager/NetGatewayTask.cpp"
#undef NetGatewayNode

// 直接编译当前管理器控制流；系统租约和登录命令落点隔离，额度观察由上方测试节点完成。
#define CSystem NetGatewayProcessSystem
#define main NetGatewayFixtureServerEntry
#include "../../NetServerManager/NetServerManager/NetServerManager.cpp"
#undef main
#undef CSystem

/** 独占测试宿主入口；没有本批次作用域时拒绝运行
@param [in] argc 命令行参数数目，包含程序名
@param [in] argv 生命周期覆盖本次入口调用的参数数组
@return 自检成功为0，隔离配置失败为2，其余返回正式入口退出码
*/
int main(int argc, char** argv)
{
    if (NetGatewayProcessSystem::scope().empty())
    {
        return 2;
    }
    if (argc == 2 && std::strcmp(argv[1], "--fixture-selfcheck") == 0)
    {
        std::puts("NET_GATEWAY_ISOLATED_FIXTURE Server");
        return 0;
    }
    if (!ProcessWork::instance().setReceiveName(NetGatewayProcessSystem::role("NetServerManager")))
    {
        return 2;
    }
    const char* observed = std::getenv("NET_GATEWAY_TEST_CREDIT_AUDIT");
    g_observeCredit = observed != nullptr && std::strcmp(observed, "1") == 0;
    return NetGatewayFixtureServerEntry(argc, argv);
}