#pragma once
#include "BatchPrinterCoreMacro.h"
#include "BatchPrinterCoreAccountTypes.h"

#ifdef __cplusplus
extern "C"
{
#endif
typedef struct BatchPrinterAccountOpaque* BatchPrinterAccountHandle;

/** 在任何原生账号实例启动前登记字节宿主和强随机
@param [in] functions 完整NetHostFunctions v1表，context活到全部实例回收
@return NetInterfaceResult，桌面IPC构建返回NI_NOT_SUPPORTED，0表示配置成功
*/
BatchPrinterCoreAPI int32_t batchPrinterAccountConfigureNetworkHost(const NetHostFunctions* functions);

/** 取得默认配置，不连接网络
@param [out] config 可写完整配置；空指针时不操作，设备号须由宿主启动前填入

*/
BatchPrinterCoreAPI void batchPrinterAccountDefaultConfig(BatchPrinterCoreAccountConfig* config);
/** 创建未启动的独立账号门面，不打开PDF
@return 分配模块拥有的句柄；分配失败返回空，成功后由Destroy回收

*/
BatchPrinterCoreAPI BatchPrinterAccountHandle batchPrinterAccountCreate(void);
/** 复制配置并向进程共用的网络执行者登记独立会话，不等待连接
@param [in] handle 已创建且尚未启动的句柄；生命周期操作由一个宿主串行调用
@param [in] config 调用期间借用的完整启动配置，structSize须精确匹配
@return AccountResult，0仅表示启动已接纳，身份仍需等待服务器验证；共用执行者正切换或登记队列暂满时返回ACCOUNT_BUSY，可稍后重试

*/
BatchPrinterCoreAPI int32_t batchPrinterAccountStart(BatchPrinterAccountHandle handle, const BatchPrinterCoreAccountConfig* config);
/** 有界异步提交，密码不保存到配置或磁盘
@param [in] handle 已启动且尚未销毁的句柄
@param [in] action BatchPrinterAccountAction中的动作
@param [in] login 登录/注册使用的UTF8账号，NUL终止且1..64字节；其他动作可空
@param [in] password 登录/注册使用的UTF8密码，NUL终止且最多128字节；其他动作可空
@param [in] answer 答题使用的十进制文本，NUL终止且1..16字节；其他动作可空
@return AccountResult，0仅表示接纳；真实结果读取快照的busy/result/operation

*/
BatchPrinterCoreAPI int32_t batchPrinterAccountSubmit(BatchPrinterAccountHandle handle, uint32_t action, const char* login,
                                                const char* password, const char* answer);
/** 复制不含凭据的展示快照，不能用作离线授权
@param [in] handle 有效句柄；空句柄时清空尺寸合法的输出，避免残留旧身份
@param [in,out] snapshot 完整可写结构，调用前设置精确structSize；尺寸错误时不写入
@return AccountResult，0表示成功复制

*/
BatchPrinterCoreAPI int32_t batchPrinterAccountSnapshot(BatchPrinterAccountHandle handle,
                                                  BatchPrinterCoreAccountSnapshot* snapshot);
/** 只发停止请求，不等待线程；GUI退出时可调用
@param [in] handle 尚未销毁的句柄，空值安全

*/
BatchPrinterCoreAPI void batchPrinterAccountStop(BatchPrinterAccountHandle handle);
/** 最外层在窗口和事件循环退出后回收线程，禁止在网络回调或GUI交互中等待
@param [in] handle 尚未销毁的句柄；调用时所有提交生产者已停止，空值安全

*/
BatchPrinterCoreAPI void batchPrinterAccountFinish(BatchPrinterAccountHandle handle);
/** 在分配模块销毁句柄，具有与Finish相同的等待及串行前提
@param [in] handle 尚未销毁的句柄；调用后失效，空值安全

*/
BatchPrinterCoreAPI void batchPrinterAccountDestroy(BatchPrinterAccountHandle handle);
#ifdef __cplusplus
}
#endif