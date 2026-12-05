#include "NetSender/NetSenderAPI.h"
#include "NetClientSenderLaunchTest.h"
#include <cstring>
#include "CStringManager/CStringManagerAPI.h"

#define CLIENT_SDK_TEXT_INNER(value) #value
#define CLIENT_SDK_TEXT(value) CLIENT_SDK_TEXT_INNER(value)
bool NetClientSenderLaunchSystem::staticSdk()
{
    // 安装的静态 SDK 将 NetSenderAPI 展开为空；动态 SDK 使用导入或可见性修饰。
    const char* expansion = CLIENT_SDK_TEXT(NetSenderAPI ClientSdkMarker);
    return std::strcmp(expansion + std::strspn(expansion, " \t"), "ClientSdkMarker") == 0;
}
#undef CLIENT_SDK_TEXT
#undef CLIENT_SDK_TEXT_INNER

std::string NetClientSenderLaunchSystem::currentExecutablePathUtf8()
{
    if (scope().empty())
    {
        return "";
    }
    const std::string bin = CSystem::GetEnvironment("NET_CLIENT_GUARD_TEST_BIN");
    const std::string directory = bin.empty() ? std::string() : CSystem::canonicalPathUtf8(bin, false, true);
    return directory.empty() ? std::string() : CSystem::joinPath(directory, "NetClientTestBusiness");
}

// 该实现由测试程序直接编译，保持公开 SDK 头的导入声明，仅在本单元定义私有启动类。
#include "../../NetSender/NetSender/src/NetSenderMacro.h"
#undef NetSenderAPI
#ifdef _MSC_VER
#define NetSenderAPI
#else
#define NetSenderAPI __attribute__((visibility("hidden")))
#endif
// 只有系统路径和角色边界被测试替换，实际SDK的公开转发及启动控制均照常执行。
#define CSystem NetClientSenderLaunchSystem
#include "../../NetSender/NetSender/src/NetSenderGatewayLaunch.cpp"
#undef CSystem
namespace
{
    typedef std::vector<std::shared_ptr<NetSenderGatewayPendingProcess>> PendingList;
    // 只访问真实启动模块的本进程待回收记录；其他用例的真实子进程不参与注入。
    struct PendingListTag
    {
        typedef PendingList* Type;
        friend Type pendingList(PendingListTag);
    };
    template<class Tag, typename Tag::Type Member>
    struct PendingListAccess
    {
        friend typename Tag::Type pendingList(Tag) { return Member; }
    };
    template struct PendingListAccess<PendingListTag, &NetSenderGatewayLaunch::m_processes>;

    // 模拟监视以本用例专有对象地址标识，记录仍归真实模块的唯一owner管理。
    unsigned closeAttempts = 0;
    unsigned pollAttempts = 0;

    /** 取得本用例专有监视值，其他真实监视继续交给系统夹具。 */
    uint64_t deferredMonitor()
    {
        return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&closeAttempts));
    }
}

int32_t NetClientSenderLaunchSystem::pollProcessMonitor(uint64_t monitor, int32_t& exitCode)
{
    if (monitor != deferredMonitor()) { return NetGatewayProcessSystem::pollProcessMonitor(monitor, exitCode); }
    ++pollAttempts;
    exitCode = 0;
    return -1;
}

void NetClientSenderLaunchSystem::closeProcessMonitor(uint64_t& monitor)
{
    if (monitor != deferredMonitor()) { NetGatewayProcessSystem::closeProcessMonitor(monitor); return; }
    if (++closeAttempts == 2) { monitor = 0; }
}

int NetClientSenderLaunchSystem::deferredMonitorCleanup()
{
    PendingList& records = *pendingList(PendingListTag());
    if (!records.empty()) { return 1; }
    const int32_t states[] = { NI_READY, NI_INVALID_STATE };
    for (size_t index = 0; index < sizeof(states) / sizeof(states[0]); ++index)
    {
        const auto record = std::make_shared<NetSenderGatewayPendingProcess>();
        records.push_back(record);
        closeAttempts = pollAttempts = 0;
        record->m_monitor = deferredMonitor();
        record->m_result = states[index];
        const int32_t first = NetSenderGatewayLaunch::poll();
        const bool retained = records.size() == 1 && record->m_monitor != 0 && closeAttempts == 1;
        const int32_t second = NetSenderGatewayLaunch::poll();
        const bool released = records.empty() && record->m_monitor == 0 && closeAttempts == 2;
        const int32_t third = NetSenderGatewayLaunch::poll();
        const bool ok = retained && released && first == NI_INVALID_STATE && second == NI_INVALID_STATE &&
            third == NI_OK && record->m_result == NI_INVALID_STATE && pollAttempts == (index == 0 ? 1u : 0u);
        record->m_monitor = 0;
        records.clear();
        if (!ok) { return 1; }
    }
    NetSender& sender = NetSender::instance();
    NetSenderClient* client = nullptr;
    if (sender.createClient(client) != NI_OK) { return 1; }
    const auto failed = std::make_shared<NetSenderGatewayPendingProcess>();
    failed->m_result = NI_INVALID_STATE;
    records.push_back(failed);
    if (!staticSdk())
    {
        // 私有表属于夹具EXE；先完成它的错误传递，再通过真实DLL门面验证空闲轮询。
        NetSenderGatewayLaunch::advance();
        if (NetSenderGatewayLaunch::poll() != NI_INVALID_STATE || !records.empty())
        {
            (void)sender.destroyClient(client);
            return 1;
        }
    }
    (void)sender.pollGateway(client);
    const int32_t reported = sender.pollGatewayControl();
    const int32_t quiet = sender.pollGatewayControl();
    const int32_t destroyed = sender.destroyClient(client);
    return reported == (staticSdk() ? NI_INVALID_STATE : NI_OK) && quiet == NI_OK && destroyed == NI_OK ? 0 : 1;
}