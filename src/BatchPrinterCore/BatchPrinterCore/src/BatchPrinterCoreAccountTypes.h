#pragma once
#include "BatchPrinterCoreMacro.h"
#include <stdint.h>

// 原生宿主表由平台入口经NetWork公开类型填写，Core只在配置时借用
typedef struct NetHostFunctions NetHostFunctions;

/** 一次已预留账号请求的本地终态，仅供延迟与失败诊断，不含身份秘密
*/
typedef struct BatchPrinterCoreAccountRequestMetric
{
    // 当前完整结构字节数，调用者先核对再读取
    uint32_t m_structSize;
    // 预留时的Account连接代次，重连后不能串入新请求
    uint64_t m_generation;
    // 同一网络句柄分配的原始请求号
    uint64_t m_requestId;
    // CorrespondParam中的Account操作号
    uint32_t m_operation;
    // 真实RPC终态；本地未接纳/断线/停止也明确记录
    uint32_t m_transportStatus;
    // Account业务结果，不以NI_OK代替认证成功
    int32_t m_result;
    // 从调用Account request前至本地终态的单调时钟微秒数
    uint64_t m_elapsedUs;
} BatchPrinterCoreAccountRequestMetric;

/** 在账号CTask上通知诊断终态，必须有界且不抛异常；不得重入/销毁账号
@param [in] context 启动配置借用的调用者上下文，活到Finish完成
@param [in] metric 仅回调期间借用，异步使用须复制
*/
typedef void (*BatchPrinterAccountRequestObserver)(void* context, const BatchPrinterCoreAccountRequestMetric* metric);

/** 产品账号宿主配置；启动时复制，运行中修改调用方数据不影响实例
*/
typedef struct BatchPrinterCoreAccountConfig
{
    // 本结构的精确字节数，供C ABI在访问后续字段前校验
    uint32_t m_structSize;
    // 桌面0自动发现本机网关，正数仅用于隔离诊断；原生进程内必须为0
    int32_t m_gatewayPid;
    // 可信设备类别：1电脑、2手机；iOS/Android默认2。
    uint32_t m_platform;
    // 进程内提供方的网关数值IP；桌面IPC由NetClientManager维护入口，此字段不替换其配置。
    char m_address[64];
    // 进程内提供方的网关端口1..65535；桌面IPC服务发现忽略该地址入口
    uint32_t m_port;
    // 宿主提供并稳定保存的16字节设备标识，不是账号凭据；启动前必须非零。
    uint8_t m_device[16];
    // 单次账号请求总期限，毫秒，100..60000。
    uint32_t m_requestTimeoutMs;
    // 在线身份复核间隔，毫秒，100..60000。
    uint32_t m_refreshMs;
    // 网络任务的有界空闲等待，毫秒，1..100。
    uint32_t m_pollMs;
    // 一轮网关恢复失败后的再次发起间隔，毫秒，100..60000。
    uint32_t m_reconnectMs;
    // 网络回调到账号执行者邮箱的事件上限，1..128，启动时复制
    uint32_t m_callbackLimit;
    // 回调邮箱正文总预算，8192..1048576字节，超限关闭本代而不丢消息继续授权
    uint32_t m_callbackBytes;
    // 关闭超过此毫秒数时记录未收敛诊断，100..60000；不会丢弃仍借用回调的句柄
    uint32_t m_shutdownWarningMs;
    // 可选的逐请求诊断回调；空值不采集，不能在其中执行耗时业务
    BatchPrinterAccountRequestObserver m_requestObserver;
    // 回调借用的宿主对象，由调用者保活至账号Finish/Destroy完成
    void* m_requestObserverContext;
#ifdef __cplusplus
    /** 设置不创建资源的跨平台默认值，设备标识留待宿主传入
    */
    BatchPrinterCoreAPI BatchPrinterCoreAccountConfig();
#endif
} BatchPrinterCoreAccountConfig;

/** 界面可提交的动作，内部映射到Account既有命令，不另建账号协议
*/
typedef enum BatchPrinterAccountAction
{
    // 使用已有账户密码请求服务端验证身份
    BatchPrinterAccountLogin = 1,
    // 复用Account注册并登录，不在产品自行存储密码
    BatchPrinterAccountRegister = 2,
    // 重新查询本项目的在线身份和VIP状态
    BatchPrinterAccountRefresh = 3,
    // 请求服务端撤销当前登录会话
    BatchPrinterAccountLogout = 4,
    // 创建由Account服务端出题的演示订单
    BatchPrinterAccountCreateQuestion = 5,
    // 提交当前订单答案，由服务端判定及履约
    BatchPrinterAccountAnswer = 6,
    // 查询当前订单以核实未知或已完成的结果
    BatchPrinterAccountQueryOrder = 7,
    // 显式在线旋转当前产品会话，令牌继续由Account内部管理
    BatchPrinterAccountRefreshSession = 8
} BatchPrinterAccountAction;

/** 仅用于展示的副本，不含密码/token，不能作为离线或服务端授权凭据
*/
typedef struct BatchPrinterCoreAccountSnapshot
{
    // 本结构的精确字节数，供C ABI在访问后续字段前校验
    uint32_t m_structSize;
    // 当前网关服务通道是否已完成连接，不等同于账号合法
    uint32_t m_connected;
    // AccountServer确认且仍有效的在线身份标志
    uint32_t m_authenticated;
    // 当前已接纳命令、在途请求或后续身份查询是否尚未完成
    uint32_t m_busy;
    // 仅项目106的有效VIP等级；无在线证明或到期时投影为0
    uint32_t m_vipLevel;
    // AccountServer当前公布的数学题演示渠道开关
    uint32_t m_mathEnabled;
    // AccountResult业务错误码；传输不可用对应ACCOUNT_UNAVAILABLE。
    int32_t m_result;
    // 最近处理或返回结果的Account命令编号
    uint32_t m_operation;
    // 共享展示数据变更版本，供GUI避免沿用旧即时错误
    uint64_t m_revision;
    // 服务端证明UTC加单调时钟经过量，仅用于显示倒计时。
    uint64_t m_serverUtc;
    // 服务端会话UTC到期秒数，到期撤销在线证明
    uint64_t m_sessionExpires;
    // 本项目VIP的服务端UTC到期秒数，不修改其他项目权益
    uint64_t m_vipUntil;
    // 当前题目的服务端UTC到期秒数，0表示没有题目
    uint64_t m_questionExpires;
    // 已履约订单返回的最终UTC期限，同单重复提交应保持相同
    uint64_t m_fulfilledUntil;
    // 服务端允许当前题目继续回答的剩余次数
    int32_t m_attemptsLeft;
    // Account当前订单状态，0待回答、1已履约；其余终态沿用库定义
    int32_t m_orderState;
    // 服务端确认的UTF8账号显示名，数组始终NUL终止
    char m_login[257];
    // 服务端下发的题目UTF8文本，客户端不据此自行授权
    char m_question[257];
    // 服务端返回的当前订单号，空串表示没有订单
    char m_orderId[33];
} BatchPrinterCoreAccountSnapshot;