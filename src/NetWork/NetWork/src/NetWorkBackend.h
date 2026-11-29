#pragma once
#include "NetWorkMacro.h"
#include "NetInterface/NetInterfaceAPI.h"

class NetWorkSenderState;
struct NetPeerConfig;

// 提供方专属的启动和连接配置；无业务状态，不代替NetSender收发入口
class NetWorkAPI NetWorkBackend
{
public:
    /** 在创建连接之前一次性登记借用的网络宿主；调用方负责宿主上下文寿命
    线程：唯一初始化执行者串行调用，不与已有连接并发更换
    @param [in] functions 完整 v1 表，库复制表项。宿主须保证 context 及其引用在所有宿主调用结束前有效，包括最后一个套接字释放后的 randomBytes 和新实例创建
    @return NI_OK 表示配置完成。原生端先登记字节宿主，再按需登记文件工厂；后一步失败时返回其错误，已登记的字节宿主继续生效
    */
    static int32_t configureHost(const NetHostFunctions& functions);

    /** 在首次连接前准备指定客户端。
    @param [in] client 由本提供方创建的未准备状态
    @param [in] config 运输和会话初始化参数
    @return NI_OK 或配置、生命周期、资源错误
    */
    static int32_t prepareGateway(NetWorkSenderState* client, const NetPeerConfig& config);

    /** 配置备用网关及公开目录缓存，不创建连接
    线程：唯一生命周期owner在已prepare且静止时调用，不与配置、连接、释放并发；回调内拒绝
    @param [in] client 本提供方创建且已准备的客户端
    @param [in] seeds 网关列表，可空清除；调用时复制，最多4096字节
    @param [in] cachePath 公开目录缓存路径，可空禁用；调用时复制，最多4096字节
    @return NI_OK或参数、状态错误；失败不启动网络
    */
    static int32_t configureGateways(NetWorkSenderState* client, const char* seeds, const char* cachePath);

    /** 启动前登记原生文件后端；保留已由宿主显式配置的工厂
    @return 原生NI_OK或错误；Wasm为NI_NOT_SUPPORTED，文件能力须另配宿主。不能与执行者启动并发
    */
    static int32_t configureNativeFileIo();
};