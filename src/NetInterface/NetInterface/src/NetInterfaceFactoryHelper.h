#pragma once
#include "NetInterfaceRequests.h"
#include "NetInterfaceFileGuard.h"
#include "NetInterfaceTls.h"
#include "NetConnectionPoolConfig.h"
#include "CEncodeDecode/CEncodeDecodeAPI.h"
#include <memory>

// 本模块工厂的输出别名校验与请求表创建，不保存状态或改变输入所有权。
class NetInterfaceFactoryHelper
{
public:
    /** 检查输出槽是否覆盖输入名称的有效字节，包括存在的终止符。
    @param [in] output 输出槽地址，可空
    @param [in] size 输出槽的字节数
    @param [in] name 调用方借用的名称，可空
    @param [in] capacity 协议允许读取的最大字节数，含终止符
    @return 两段存储有交集时为 true
    */
    static bool outputOverlapsName(const void* output, size_t size, const char* name, size_t capacity);

    /** 检查 TLS 工厂的两个输出槽和本次创建借用的输入范围；任何重叠都在写输出之前报告。
    @param [in] handle 句柄输出槽的地址
    @param [in] detail 可空的底层诊断输出槽
    @param [in] options 原始 TLS 配置；服务工厂准备内置配置前可空
    @param [in] pools 连接池配置，可空
    @param [in] limits 密文预算，可空
    @return 输出相互覆盖或覆盖本次调用的配置时为 true
    */
    template<class Handle>
    static bool tlsFactoryOutputsOverlap(Handle* handle, int32_t* detail, const NetInterfaceTlsOptions* options,
        const NetConnectionPoolConfig* pools, const CEncodeDecodeTlsQueueLimits* limits);

    /** 按容量或独立的各池配置创建请求表，初始化失败时不交出所有权
    @param [in] config 请求表构造参数
    @param [out] handle 已验证且清空的输出地址
    @return NI_OK 或底层初始化错误
    */
    template<class Config>
    static int32_t createRequestTable(const Config& config, NetInterfaceRequestsHandle* handle);
};

#include "NetInterfaceFactoryHelper.inl"