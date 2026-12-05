// 租约、服务发现和 connect 位于同一测试程序。只有共享目录由本用例提供。
#include "../../NetSender/NetSender/src/NetSenderMacro.h"
#include "../../NetSender/NetSender/src/NetSenderAPI.h"
#include "../../NetSender/NetSender/src/NetSenderServiceGatewayState.h"
#include "NetSenderServiceConfigCases.h"
#include "CStringManager/CStringManagerAPI.h"
#include "NetSenderTestTemp.h"
#include <cstdio>
#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

#define CSystem SenderLeaseTestSystem
#include "../../NetSender/NetSender/src/NetSenderServerLease.cpp"
#undef CSystem

std::string SenderLeaseTestSystem::m_directory;

std::string SenderLeaseTestSystem::sharedApplicationDataDirectory()
{
    return m_directory;
}

template struct SenderGatewayStateAccess<&NetSenderServiceGateway::m_state>;

#define SENDER_CONFIG_CHECK(expr) do { if (!(expr)) { throw std::runtime_error(#expr); } } while (false)

/** 回收本次排他创建的服务端控制文件，未知目录或删除失败均报告失败
@param [in] root 本轮拥有的绝对目录，全部租约视图已关闭
@return 文件及预期空目录均回收时true
*/
static bool CleanupSenderServerLease(const std::string& root)
{
    bool cleaned = true;
    for (const std::string& file : CSystem::findFilePath(root, 3))
    {
        cleaned = CSystem::deleteFile(CStringManager::Utf8ToUnicode(file)) && cleaned;
    }
    std::string boot;
    if (!CSystem::systemBootIdentity(boot))
    {
        return false;
    }
    const std::string vendor = CSystem::joinPath(root, "xueyelingshuang");
    const std::string role = CSystem::joinPath(vendor, "NetServerManager");
    for (const std::string& directory : {CSystem::joinPath(role, boot), role, vendor, root})
    {
        const int32_t exists = CSystem::pathEntryStateUtf8(directory);
        if (exists == 0)
        {
            continue;
        }
#ifdef _WIN32
        cleaned = exists == 1 && RemoveDirectoryW(CStringManager::Utf8ToUnicode(directory).c_str()) && cleaned;
#else
        cleaned = exists == 1 && rmdir(directory.c_str()) == 0 && cleaned;
#endif
    }
    return cleaned;
}

/** 用当前测试进程的隔离租约令服务生成请求后同步失败，检查本代私钥。
@param [in] directory 系统临时文件的父目录
@return 通过为 0，失败抛出供 main 报告的诊断
*/
static int SenderIdentityCleanup(const std::string& directory)
{
    NetSenderLocalInbox inbox;
    SenderConfigProbe probe;
    NetSenderServiceGateway gateway(inbox);
    const int32_t pid = static_cast<int32_t>(CSystem::currentProcessPid());
    const std::string token = CSystem::uuid(0);
    SENDER_CONFIG_CHECK(!token.empty() && SenderLeaseTestSystem::m_directory.empty());
    const std::string root = CSystem::joinPath(directory, "NetSenderTest-" + token);
#ifdef _WIN32
    SENDER_CONFIG_CHECK(CreateDirectoryW(CStringManager::Utf8ToUnicode(root).c_str(), nullptr) != FALSE);
#else
    SENDER_CONFIG_CHECK(mkdir(root.c_str(), 0700) == 0);
#endif
    NetSenderServerLease lease;
    bool released = false;
    // value借用真实租约；所有返回路径均先关闭视图，再清理本轮独占目录。
    const auto release = [&released, &root](NetSenderServerLease* value)
    {
        try
        {
            released = value->release() && CleanupSenderServerLease(root);
        }
        catch (...)
        {
            released = false;
        }
        SenderLeaseTestSystem::m_directory.clear();
    };
    std::unique_ptr<NetSenderServerLease, decltype(release)> guard(&lease, release);
    SenderLeaseTestSystem::m_directory = root;
    SENDER_CONFIG_CHECK(lease.acquire(false, 0) == 1);
    int32_t found = pid;
    SENDER_CONFIG_CHECK(NetSenderService::findGateway(-1, found) == NI_INVALID_ARGUMENT && found == 0);
    found = pid;
    SENDER_CONFIG_CHECK(NetSenderService::findGateway(pid, found) == NI_NOT_FOUND && found == 0);
    SENDER_CONFIG_CHECK(lease.setReady(true));
    SENDER_CONFIG_CHECK(NetSenderService::findGateway(pid, found) == NI_OK && found == pid);
    SENDER_CONFIG_CHECK(gateway.connect(pid, 5, SenderUnusedProof, nullptr, &probe) == NI_INVALID_ARGUMENT);
    const NetSenderServiceGatewayState* service = gateway.*SenderTestState(SenderGatewayStateMember());
    SENDER_CONFIG_CHECK(service->m_phase == NET_SERVICE_CLOSED && !service->m_request.empty() && !probe.m_events);
    std::printf("SENDER_GATEWAY_KEY_CLEANUP generated_request=1 wiped=%d\n", service->m_key.empty());
    SENDER_CONFIG_CHECK(service->m_key.empty());
    SENDER_CONFIG_CHECK(lease.release());
    SENDER_CONFIG_CHECK(NetSenderService::findGateway(pid, found) == NI_NOT_FOUND && found == 0);
    guard.reset();
    SENDER_CONFIG_CHECK(released);
    return 0;
}

/** 用独立进程隔离测试目录、接收器和租约；失败返回非零供测试运行器报告。
@return 所有发现、私钥清理和租约释放检查通过时返回 0
*/
int main()
{
    try
    {
        const std::string directory = SenderTestTempDirectory();
        if (directory.empty()) { return 2; }
        return SenderIdentityCleanup(directory);
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "Sender identity fixture failed: %s\n", error.what());
    }
    catch (...)
    {
        std::fputs("Sender identity fixture failed with unknown exception\n", stderr);
    }
    return 1;
}