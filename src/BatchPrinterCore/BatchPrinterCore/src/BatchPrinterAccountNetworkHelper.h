#pragma once
#include "BatchPrinterNetworkProvider.h"
#include "BatchPrinterCoreAccountTypes.h"
#include <type_traits>

class NetSenderDesktopBackend;
class NetSenderExecutionScope;

/** 选择已编译的网络提供方，宿主由应用入口注入，不在Core选择socket实现
*/
class BatchPrinterAccountNetworkHelper
{
public:
    /** 在任何原生实例启动前登记原始字节宿主及强随机
    @param [in] functions 完整v1表，context须活到所有网络实例释放
    @return NetInterfaceResult，桌面IPC构建返回NI_NOT_SUPPORTED
    */
    static int32_t configureHost(const NetHostFunctions* functions);

    /** 为已静止句柄连接产品106，实际就绪由回调确认
    @param [in] handle 当前提供方创建且尚未连接的句柄
    @param [in] config 已校验的产品启动快照，正PID只用于桌面诊断
    @param [in] options 已填写的v1连接配置，调用期间借用
    @param [in] listener 借用至连接及回调完全收敛
    @return NI_OK表示已接纳连接，其余为错误
    */
    static int32_t connect(NetSenderClient* handle, const BatchPrinterCoreAccountConfig& config,
        const NetWorkClientOptions& options, NetSessionListener* listener);

    /** 当前SDK选中的后端是否使用桌面IPC，不依赖已撤销的提供方宏
    @return 桌面后端为true，进程内后端为false
    */
    static bool desktop();
private:
    /** 桌面后端不接纳进程内宿主表
    @param [in] functions 不使用
    @param [in] tag 桌面类型分派标记
    @return NI_NOT_SUPPORTED
    */
    template<class Backend> static int32_t host(const NetHostFunctions* functions, std::true_type tag);

    /** 进程内后端通过同一SDK的公开配置入口接纳宿主表
    @param [in] functions 初始化期间借用的完整表
    @param [in] tag 进程内类型分派标记
    @return 后端配置结果
    */
    template<class Backend> static int32_t host(const NetHostFunctions* functions, std::false_type tag);

    /** 在桌面后端设置诊断PID
    @param [in] client 已准备的静止客户端
    @param [in] pid 非负PID，0自动发现
    @param [in] tag 桌面类型分派标记
    @return 后端配置结果
    */
    template<class Backend> static int32_t gateway(NetSenderClient* client, int32_t pid, std::true_type tag);

    /** 进程内后端拒绝桌面PID配置
    @param [in] client 不使用
    @param [in] pid 必须为0
    @param [in] tag 进程内类型分派标记
    @return NI_OK或NI_INVALID_ARGUMENT
    */
    template<class Backend> static int32_t gateway(NetSenderClient* client, int32_t pid, std::false_type tag);
};

#include "BatchPrinterAccountNetworkHelper.inl"