#include "NetSenderMacro.h"
#include "NetSenderIpc.h"
#include "NetSender.h"
#include "NetSenderGatewayLaunch.h"
#include "NetSenderLocalHub.h"

NetSender::NetSender()
{

}

NetSender::~NetSender()
{

}

NetSender& NetSender::instance()
{
    static NetSender s_instance;
    return s_instance;
}

int32_t NetSender::pollGatewayControl()
{
    const int32_t process = NetSenderGatewayLaunch::poll();
    const int32_t receiver = NetSenderLocalHub::instance().pollCleanup();
    return process == NI_OK ? receiver : process;
}

int32_t NetSender::controlGateway(NetSenderGatewayControl action)
{
    return NetSenderGatewayLaunch::control(action);
}

int32_t NetSender::createClient(NetSenderGatewayState*& client)
{
    return NetSenderIpc::instance().createClient(client);
}

int32_t NetSender::prepareGateway(NetSenderGatewayState* client)
{
    return NetSenderIpc::instance().prepareGateway(client);
}

int32_t NetSender::prepareGatewayWithMemoryProfile(NetSenderGatewayState* client)
{
    const int32_t result = NetSenderDesktopBackend::configureClientMemory();
    return result == NI_OK ? prepareGateway(client) : result;
}

int32_t NetSender::connectGateway(NetSenderGatewayState* client, const NetSenderGatewayOptions& options, NetSessionListener* listener)
{
    return NetSenderIpc::instance().connectGateway(client, options, listener);
}

int32_t NetSender::connectServiceGateway(NetSenderGatewayState* client, uint32_t product, const NetSenderGatewayOptions& options, NetSessionListener* listener)
{
    return NetSenderIpc::instance().connectServiceGateway(client, product, options, listener);
}

int32_t NetSender::configureConnectionPools(NetSenderGatewayState* client, const NetConnectionPoolConfig& config)
{
    return NetSenderIpc::instance().configureConnectionPools(client, config);
}

int32_t NetSender::configureRequestPool(NetSenderGatewayState* client, const LockFreeHashMapPoolConfig& config)
{
    return NetSenderIpc::instance().configureRequestPool(client, config);
}

int32_t NetSender::configureSubmissionPools(NetSenderGatewayState* client, const NetSenderSubmissionPools& pools)
{
    return NetSenderIpc::instance().configureSubmissionPools(client, pools);
}

int32_t NetSender::configureCompression(NetSenderGatewayState* client, const uint32_t* types, uint32_t count)
{
    return NetSenderIpc::instance().configureCompression(client, types, count);
}

int32_t NetSender::pollGateway(NetSenderGatewayState* client)
{
    return NetSenderIpc::instance().pollGateway(client);
}

int32_t NetSender::beginRequest(NetSenderGatewayState* client, uint32_t product, uint32_t type, uint32_t timeoutMs, uint64_t& requestId)
{
    return NetSenderIpc::instance().beginRequest(client, product, type, timeoutMs, requestId);
}

int32_t NetSender::postRequest(NetSenderGatewayState* client, uint64_t requestId, const uint8_t* bytes, uint32_t size)
{
    return NetSenderIpc::instance().postRequest(client, requestId, bytes, size);
}

int32_t NetSender::cancelRequest(NetSenderGatewayState* client, uint64_t requestId)
{
    return NetSenderIpc::instance().cancelRequest(client, requestId);
}

int32_t NetSender::postData(NetSenderGatewayState* client, const NetInterfaceFrame& frame)
{
    return NetSenderIpc::instance().postData(client, frame);
}

void NetSender::closeGateway(NetSenderGatewayState* client, int32_t reason)
{
    NetSenderIpc::instance().closeGateway(client, reason);
}

void NetSender::uninitGateway(NetSenderGatewayState* client)
{
    NetSenderIpc::instance().uninitGateway(client);
}

int32_t NetSender::destroyClient(NetSenderGatewayState*& client)
{
    return NetSenderIpc::instance().destroyClient(client);
}

bool NetSender::gatewayReady(NetSenderGatewayState* client) const
{
    return NetSenderIpc::instance().gatewayReady(client);
}

uint64_t NetSender::gatewayGeneration(NetSenderGatewayState* client) const
{
    return NetSenderIpc::instance().gatewayGeneration(client);
}

int32_t NetSender::lastGatewayError(NetSenderGatewayState* client) const
{
    return NetSenderIpc::instance().lastGatewayError(client);
}

int32_t NetSender::sendRequest(NetSenderGatewayState* client, uint64_t requestId, const uint8_t* bytes, uint32_t size)
{
    return NetSenderIpc::instance().sendRequest(client, requestId, bytes, size);
}

int32_t NetSender::sendData(NetSenderGatewayState* client, const NetInterfaceFrame& frame)
{
    return NetSenderIpc::instance().sendData(client, frame);
}

int32_t NetSender::gatewayState(NetSenderGatewayState* client, uint64_t& generation, bool& ready)
{
    return NetSenderIpc::instance().gatewayState(client, generation, ready);
}

int32_t NetSender::beginSendRequest(NetSenderGatewayState* client, uint64_t requestId, const uint8_t* bytes, uint32_t size, uint64_t& ticket)
{
    return NetSenderIpc::instance().beginSendRequest(client, requestId, bytes, size, ticket);
}

int32_t NetSender::beginSendData(NetSenderGatewayState* client, const NetInterfaceFrame& frame, uint64_t& ticket)
{
    return NetSenderIpc::instance().beginSendData(client, frame, ticket);
}

int32_t NetSender::sendResult(NetSenderGatewayState* client, uint64_t ticket)
{
    return NetSenderIpc::instance().sendResult(client, ticket);
}

NetFileProtocol& NetSender::fileProtocol()
{
    return NetSenderIpc::instance().fileProtocol();
}

uint32_t NetSender::pointerBytes()
{
    return NetSenderIpc::pointerBytes();
}

int32_t NetSender::randomBytes(uint8_t* output, uint32_t size)
{
    return NetSenderIpc::randomBytes(output, size);
}

NetSenderBackend& NetSender::backend()
{
    return NetSenderIpc::backend();
}

int32_t NetSender::configureWorkers(uint32_t count)
{
    return NetSenderIpc::configureWorkers(count);
}

int32_t NetSender::configureDispatch(NetSenderClient* client, bool parallel)
{
    return NetSenderIpc::instance().configureDispatch(client, parallel);
}

// NETSENDER_DEMO_BEGIN
// #include "NetSender/NetSenderAPI.h"
// #include <cstdio>
// #include <chrono>
// #include <thread>
//
// // 监听对象及所有传给连接的配置内存，应覆盖客户端的整个生命周期。
// class ExampleListener : public NetSessionListener
// {
// public:
//     bool completed = false;
//     bool success = false;
//     void onSessionReady(uint64_t, uint32_t, uint32_t) {}
//     void onSessionResult(uint64_t, uint64_t, uint32_t, uint32_t, uint32_t status, const uint8_t*, uint32_t)
//     {
//         completed = true;
//         success = (status == NI_RPC_SUCCESS);
//         std::printf("RPC status %u\n", static_cast<unsigned>(status));
//     }
//     bool onSessionFrame(uint64_t, const NetInterfaceFrame&) { return true; }
//     void onSessionClosed(uint64_t, int32_t reason, int32_t) { std::printf("closed %d\n", static_cast<int>(reason)); }
// };
//
// // 无参数仅准备/释放IPC；参数0由NetSender启动Guard后连接；正PID用于诊断已部署网关。
// // 参数模式要求产品1、命令1已部署。STARTED不是业务就绪，必须等gatewayState的ready。
// int main(int argc, char** argv)
// {
//     int32_t pid = 0;
//     if (argc > 2) { return 2; }
//     const bool connect = argc == 2;
//     if (connect)
//     {
//         if (argv[1][0] == 0) { return 2; }
//         for (const char* p = argv[1]; *p; ++p)
//         {
//             if (*p < '0' || *p > '9' || pid > (INT32_MAX - (*p - '0')) / 10) { return 2; }
//             pid = pid * 10 + (*p - '0');
//         }
//     }
//     ExampleListener listener;
//     NetSender& sender = NetSender::instance();
//     NetSenderClient* client = nullptr;
//     NetSenderGatewayOptions options = {};
//     options.m_network.structSize = sizeof(options.m_network);
//     options.m_network.version = 1;
//     options.m_network.platform = 1; // Windows、Linux 和 macOS 的桌面角色均为 1
//     options.m_network.capabilities = 7;
//     options.m_network.maxRequests = 4;
//     options.m_network.maxChunk = 4096;
//     options.m_network.handshakeTimeoutMs = 5000;
//     options.m_network.tls.handshakeTimeoutMs = 5000;
//     // 示例创建临时设备标识。正式业务应使用部署时保存的稳定标识。
//     int32_t rc = sender.randomBytes(options.m_network.device, sizeof(options.m_network.device));
//     if (rc == NI_OK) { rc = sender.configureWorkers(1); }
//     if (rc == NI_OK) { rc = sender.createClient(client); }
//     if (rc == NI_OK) { rc = sender.prepareGateway(client); }
//     if (rc == NI_OK) { rc = sender.configureDispatch(client, false); }
//     NetConnectionPoolConfig buffers;
//     LockFreeHashMapPoolConfig requests;
//     NetSenderSubmissionPools submissions;
//     if (rc == NI_OK) { rc = sender.configureConnectionPools(client, buffers); }
//     if (rc == NI_OK) { rc = sender.configureRequestPool(client, requests); }
//     if (rc == NI_OK) { rc = sender.configureSubmissionPools(client, submissions); }
//     if (rc == NI_OK) { rc = sender.configureCompression(client, nullptr, 0); }
//     if (rc == NI_OK && connect)
//     {
//         rc = pid ? sender.backend().configureGateway(client, pid) : sender.controlGateway(NET_SENDER_GATEWAY_START);
//         if (rc == NI_OK) { rc = sender.connectServiceGateway(client, 1, options, &listener); }
//     }
//     uint64_t generation = 0;
//     bool ready = false;
//     uint64_t request = 0;
//     // PID 模式要求网关已经部署产品 1，命令 1 接受此示例正文。
//     if (rc == NI_OK) { rc = sender.gatewayState(client, generation, ready); }
//     const uint64_t start = NetInterface::monotonicMilliseconds();
//     while (rc == NI_OK && connect && !listener.completed)
//     {
//         const int32_t progress = sender.pollGateway(client);
//         if (progress <= NI_OK) { rc = progress < 0 ? progress : NI_TRUNCATED; break; }
//         rc = sender.gatewayState(client, generation, ready);
//         if (rc == NI_OK && ready && request == 0)
//         {
//             rc = sender.beginRequest(client, 1, 1, 1000, request);
//             if (rc == NI_OK)
//             {
//                 const uint8_t body[] = {1, 2, 3};
//                 rc = sender.postRequest(client, request, body, sizeof(body));
//                 if (rc != NI_OK) { sender.cancelRequest(client, request); }
//             }
//         }
//         if (NetInterface::monotonicMilliseconds() - start >= 10000) { rc = NI_TIMEOUT; break; }
//         std::this_thread::sleep_for(std::chrono::milliseconds(1));
//     }
//     if (rc == NI_OK && connect && !listener.success) { rc = NI_INVALID_STATE; }
//     if (client)
//     {
//         if (rc < 0) { std::fprintf(stderr, "result %d, last gateway error %d\n", rc, sender.lastGatewayError(client)); }
//         sender.closeGateway(client, 0);
//         sender.uninitGateway(client);
//         // 本例用 postRequest，没有交付票据。使用 beginSend 的调用方还须逐张调用 sendResult 至终态。
//         while (sender.pollGateway(client) == NI_READY) { std::this_thread::yield(); }
//         const int32_t released = sender.destroyClient(client);
//         if (rc == NI_OK) { rc = released; }
//     }
//     if (connect && pid == 0)
//     {
//         // STOP仅在本次解绑后没有其他业务时关闭；DETACH只解绑，DESTROY要求全体优雅退出。
//         const int32_t stopped = sender.controlGateway(NET_SENDER_GATEWAY_STOP);
//         if (rc == NI_OK) { rc = stopped; }
//     }
//     int32_t control = NI_READY;
//     while ((control = sender.pollGatewayControl()) == NI_READY)
//     {
//         std::this_thread::sleep_for(std::chrono::milliseconds(1));
//     }
//     // 动态模块宿主须处理负数并继续回收，只有NI_OK后可卸载；本例直接返回进程入口。
//     if (rc == NI_OK && control < 0) { rc = control; }
//     return rc < 0 ? 1 : 0;
// }
// NETSENDER_DEMO_END