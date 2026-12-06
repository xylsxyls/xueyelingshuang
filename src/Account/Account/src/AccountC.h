#pragma once
#include "AccountMacro.h"
#include "AccountTypes.h"
#include <NetInterface/NetInterfaceAPI.h>
#include <stdint.h>

#if defined(__EMSCRIPTEN__) && defined(ACCOUNT_BUILD)
#include <emscripten/emscripten.h>
#define ACCOUNT_C_EXPORT EMSCRIPTEN_KEEPALIVE
#else
#define ACCOUNT_C_EXPORT
#endif

#ifdef __cplusplus
extern "C"
{
#endif

    // 账号库拥有实例；宿主线程顺序调用，内存不跨模块释放。
    typedef struct AccountClientOpaque* AccountClientHandle;

    /** 显式复制上层发送回调；不寻找、拥有或关闭网络，无等待时才可更换，null解除
    @param [in] handle 账号实例，由同一业务owner调用
    @param [in] callbacks 完整v1调用表或null；函数和context借用
    @return NetInterfaceResult
    */
    ACCOUNT_C_EXPORT AccountAPI int32_t accountClientBindSender(AccountClientHandle handle, const AccountSenderCallbacks* callbacks);

    /** 通过上层显式绑定的回调预留、组包及post；未绑定返回NI_INVALID_STATE，不自动重放
    @param [in] handle 已连接并绑定发送器的账号实例
    @param [in] operation 账号命令
    @param [in] parameters protobuf业务参数，0长度可空
    @param [in] size 最多8192字节
    @param [in] timeoutMs 原请求总期限1至60000毫秒
    @param [out] requestId 不可空；预留成功即写原号，失败未预留时0
    @return NI_OK仅表示post接纳，业务结果仍由实际响应结算；失败不自动重放
    */
    ACCOUNT_C_EXPORT AccountAPI int32_t accountClientRequest(AccountClientHandle handle, uint32_t operation,
        const uint8_t* parameters, uint32_t size, uint32_t timeoutMs, uint64_t* requestId);

    /** 创建无Qt账号客户端，初始未连接且不绑定任何网络库，由上层负责调度
@param [in] product 1至INT32_MAX；与宿主的网关服务路由一致
@param [out] handle 不可空，失败清空
@return AccountResult
*/
    ACCOUNT_C_EXPORT AccountAPI int32_t accountClientCreate(uint32_t product, AccountClientHandle* handle);

    /** 销毁客户端，并擦除内存中的会话秘密
@param [in] handle 有效实例或null
*/
    ACCOUNT_C_EXPORT AccountAPI void accountClientDestroy(AccountClientHandle handle);

    /** 新建/丢失网关连接时清除所有等待及在线权益证据，保留令牌供重连校验
@param [in] handle 有效实例
@param [in] generation 0断开；非零为宿主本连接唯一代次，不能重用旧代次
@return AccountResult
*/
    ACCOUNT_C_EXPORT AccountAPI int32_t accountClientSetConnection(AccountClientHandle handle, uint64_t generation);

    /** 编码请求并登记最多16条等待；不足缓冲不登记，不修改原参数
@param [in] handle 客户端实例
@param [in] operation 账号命令
@param [in] requestId 由NetSender分配的唯一非零编号
@param [in] parameters 符合账号协议的protobuf业务参数，最多8192字节；不借用其他Wasm实例
@param [in] size 参数长度，0可空
@param [out] output 输出缓冲
@param [in] capacity 容量，0可空
@param [out] required 不可空
@return NI_OK/NI_BUFFER_TOO_SMALL/NI_LIMIT_EXCEEDED或其他NetInterface错误
*/
    ACCOUNT_C_EXPORT AccountAPI int32_t accountClientBuildRequest(AccountClientHandle handle, uint32_t operation, uint64_t requestId,
                                                 const uint8_t* parameters, uint32_t size, uint8_t* output, uint32_t capacity,
                                                 uint32_t* required);

    /** 只接纳本连接等待的响应；成功解析之后才更新身份
@param [in] handle 客户端实例
@param [in] generation 来自接收回调的连接代次，必须与当前连接一致
@param [in] requestId 当前等待号
@param [in] operation 必须与等待匹配
@param [in] transportOk 0或1，网关错误必须传0
@param [in] response 服务端protobuf，最多8192字节
@param [in] size 输入长度，0可空
@return AccountResult；旧/未知响应返回INVALID，不改变当前身份
*/
    ACCOUNT_C_EXPORT AccountAPI int32_t accountClientApplyResponse(AccountClientHandle handle, uint64_t generation, uint64_t requestId, uint32_t operation,
                                                  int32_t transportOk, const uint8_t* response, uint32_t size);

    /** 取消/超时结算一次等待，旧响应随即失效
@param [in] handle 实例
@param [in] requestId 本轮等待号
@return AccountResult
*/
    ACCOUNT_C_EXPORT AccountAPI int32_t accountClientCancel(AccountClientHandle handle, uint64_t requestId);

    /** 拷贝显示用身份快照；该快照不授权离线VIP，每次VIP业务由服务端校验
@param [in] handle 实例
@param [out] output 同源protobuf输出
@param [in] capacity 容量，0可空
@param [out] required 不可空
@return NetInterfaceResult
*/
    ACCOUNT_C_EXPORT AccountAPI int32_t accountClientCopyState(AccountClientHandle handle, uint8_t* output, uint32_t capacity, uint32_t* required);

    /** 导出最近有效业务响应供订单/渠道展示，令牌、改密凭据、密码及验证码已移除
@param [in] handle 实例
@param [out] output 同源protobuf，可空探测
@param [in] capacity 容量
@param [out] required 不可空
@return NetInterfaceResult；断线后NOT_FOUND
*/
    ACCOUNT_C_EXPORT AccountAPI int32_t accountClientCopyResponse(AccountClientHandle handle, uint8_t* output, uint32_t capacity, uint32_t* required);

    /** 构造发送到业务服务的授权参数，服务端仍须实时验证
@param [in] handle 已在线验证的实例
@param [in] parameters 同源protobuf业务参数，可空
@param [in] size 最大8192
@param [out] output 含秘密，发送后擦除，不打印
@param [in] capacity 容量，0探测
@param [out] required 不可空
@return NetInterfaceResult
*/
    ACCOUNT_C_EXPORT AccountAPI int32_t accountClientBuildAuthorization(AccountClientHandle handle, const uint8_t* parameters, uint32_t size,
                                                       uint8_t* output, uint32_t capacity, uint32_t* required);

    /** 处理可信网关EVENT_SESSION_REPLACED的业务体
@param [in] handle 实例
@param [in] generation 接收源连接代次
@param [in] bytes protobuf
@param [in] size 最大8192
@return AccountResult；迟到通知不会撤销新会话
*/
    ACCOUNT_C_EXPORT AccountAPI int32_t accountClientApplyEvent(AccountClientHandle handle, uint64_t generation, const uint8_t* bytes, uint32_t size);

    /** 固定业务结果的UTF8界面文案，不包含用户数据或内部诊断
@param [in] result AccountResult
@return 静态借用文本，不可释放
*/
    ACCOUNT_C_EXPORT AccountAPI const char* accountResultText(int32_t result);

#ifdef __cplusplus
}
#endif