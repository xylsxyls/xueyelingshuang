#pragma once
#include "AccountServiceTypes.h"

#ifdef __cplusplus
extern "C"
{
#endif

    // 仅AccountServer及其测试使用，不属于客户端SDK。
    typedef struct AccountServiceOpaque* AccountServiceHandle;

    // 来自已认证网关的根来源，不能从客户端protobuf字段构造。
    typedef struct AccountOrigin
    {
        uint32_t platform;
        uint64_t endpoint;
        uint8_t device[16];
    } AccountOrigin;

    /** 打开账号服务核心，只在服务端工作执行者调用，手机/Wasm不编译MySQL存储
@param [in] path UTF8绝对MySQL配置INI路径，不带终止零，不接受SQLite文件
@param [in] pathSize 1至4096字节
@param [in] mathEnabled 0或1，示例充值开关
@param [out] handle 不可空，失败清空
@return AccountResult；资源分配异常转换为UNAVAILABLE
*/
    int32_t accountServiceOpen(const uint8_t* path, uint32_t pathSize, int32_t mathEnabled, AccountServiceHandle* handle);

    /** 关闭服务核心和数据库；调用前已停止接纳/执行请求
@param [in] handle 有效实例或null
*/
    void accountServiceClose(AccountServiceHandle handle);

    /** 顺序执行一次可信服务请求，替换本实例上一响应；不在网络或GUI线程执行
@param [in] handle 有效实例
@param [in] operation CorrespondParam ACCOUNT命令
@param [in] origin 网关验证的根来源
@param [in] input 同源ProtoMessage，最多8192字节；字段组固定0
@param [in] size 输入长度，0可空
@return AccountResult；业务失败同样生成明确错误响应，绝不使用客户端时间
*/
    int32_t accountServiceExecute(AccountServiceHandle handle, uint32_t operation, const AccountOrigin* origin,
                                             const uint8_t* input, uint32_t size);

    /** 同一执行核心，在事务提交前检查宿主取消；已提交事务不能撤销
@param [in] handle 服务实例
@param [in] operation 账号命令
@param [in] origin 可信来源
@param [in] input protobuf
@param [in] size 最多8192
@param [in] cancellation 可空的短回调，只在本次调用内借用
@param [in] context 回调上下文，借用至调用返回
@return AccountResult；取消会阻止尚未开始的commit
*/
    int32_t accountServiceExecuteCancellable(AccountServiceHandle handle, uint32_t operation, const AccountOrigin* origin,
                                                        const uint8_t* input, uint32_t size, AccountCancellation cancellation,
                                                        void* context);

    /** 拷贝最近一次响应，不重新执行业务；BUFFER_TOO_SMALL后可安全重试
@param [in] handle 有效实例
@param [out] output 宿主缓冲，capacity0可空
@param [in] capacity 容量
@param [out] required 不可空，实际长度
@return NI_OK、NI_BUFFER_TOO_SMALL或其他NetInterface错误
*/
    int32_t accountServiceCopyResponse(AccountServiceHandle handle, uint8_t* output, uint32_t capacity, uint32_t* required);

    /** 取得最近已提交的身份观察/换设备效果，取消响应不撤销已提交效果
@param [in] handle 服务实例
@param [out] effect 不可空，NOT_FOUND时清零
@return ACCOUNT_OK或ACCOUNT_NOT_FOUND
*/
    int32_t accountServiceCopyEffect(AccountServiceHandle handle, AccountServiceEffect* effect);

    /** 设置服务端短信与第三方官方校验适配，默认为全部关闭
@param [in] handle 服务实例，调用执行者与execute相同
@param [in] options version=1及精确structSize，null清除配置；上下文覆盖服务使用期
@return AccountResult；回调必须返回明确结果，禁止抛异常/重入，不能把客户端声明当作验证
*/
    int32_t accountServiceSetProviders(AccountServiceHandle handle, const AccountProviderOptions* options);

    /** 为同一服务池创建独立连接，共享总认证预算并复制渠道配置
@param [in] owner 已打开服务，配置在创建worker前冻结，创建期间保持有效
@param [out] handle 不可空，成功后由调用方关闭；每个worker只能由一个执行者调用
@return AccountResult
*/
    int32_t accountServiceCreateWorker(AccountServiceHandle owner, AccountServiceHandle* handle);

    /** 配置单产品演示渠道；全局关闭始终优先，仅在服务开始接纳前调用
@param [in] handle 服务实例
@param [in] product 1至INT32_MAX，最多64项覆盖
@param [in] enabled 0或1
@return AccountResult
*/
    int32_t accountServiceSetMathProduct(AccountServiceHandle handle, uint32_t product, int32_t enabled);

#ifdef __cplusplus
}
#endif