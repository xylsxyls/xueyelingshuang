#pragma once
#include "NetSenderMacro.h"
#include <stdint.h>
#include "LockFreeHashMap/LockFreeHashMapAPI.h"
#include "NetInterface/NetInterfaceAPI.h"

// 后端只借用独立客户端，不依赖上层NetSender门面
class NetSenderGatewayState;

class ProcessWork;

// 在桌面提供方所在模块绑定当前线程的协议执行者，退出时恢复上一层绑定
class NetSenderAPI NetSenderExecutionScope
{
public:
    /** 将桌面运输和服务的进展及期限登记到宿主持有的执行者
    @param [in,out] execution 本线程使用的有效执行者，生命周期覆盖整个作用域
    */
    explicit NetSenderExecutionScope(NetExecution& execution);

    /** 在创建本作用域的线程恢复先前的执行者和宿主循环
    */
    ~NetSenderExecutionScope();

private:
    // 构造和析构均由提供方模块执行；其静态链接的协议库也能看到绑定。
    NetExecutionScope m_scope;
};

// 模块自管的共享接收区参数，外部接收器由其宿主直接传给ProcessWork。
struct NetSenderAPI NetSenderReceiverConfig
{
public:
    // 单块总字节数，至少16452，含ProcessWork头
    int32_t m_bytes;
    // 初始块数，默认64
    int32_t m_initial;
    // 触发增长的空闲块数，默认0
    int32_t m_threshold;
    // 每次增长的块数，默认64
    int32_t m_increment;
    // 连续空闲秒数，默认600，0不自动缩容
    int32_t m_idleSeconds;
    // 最大保留增长次数，-1无配置上限，0与零增量配套
    int32_t m_rounds;

public:
    /** 采用桌面接收区的原有初始值和增长策略
    */
    NetSenderReceiverConfig();
    void useLowMemory();
};

class NetClientSession;
class NetSenderDispatch;
class NetSenderLocalInbox;
class NetSenderLocal;
class NetSenderLink;

// 每个客户端独立的配置回调。只能同步配置借入对象，不得启动、释放或保留其引用。
struct NetSenderAPI NetSenderDesktopConfig
{
public:
    // 宿主上下文；运输配置在每次重连前调用，须存活到客户端销毁
    void* m_context;
    // 创建时配置独占会话、分派及收件箱（含提交层、期限、各实际池和队列）
    int32_t (*m_configure)(void* context, NetClientSession& session, NetSenderDispatch& dispatch, NetSenderLocalInbox& inbox);
    // 每次直连配置实际的本机TLS运输；通用会话帧池在此前应用
    int32_t (*m_configureDirect)(void* context, NetSenderLocal& local);
    // 每次服务连接（包括恢复）配置本机管理链路及其下层透明运输
    int32_t (*m_configureService)(void* context, NetSenderLink& link);

public:
    /** 使用默认组件配置，三个回调均为空；回调返回NI_OK或负数
    */
    NetSenderDesktopConfig();
};

// 桌面实际进程参数只放后端，不能放入三端共同业务接口
class NetSenderAPI NetSenderDesktopBackend
{
public:
    /** 在发布客户端前配置其独占组件；调用者随后按正常顺序准备及连接
    @param [in,out] client 初始须为空，成功取得所有权，失败保留原值
    @param [in] config 复制回调表；回调须只设置参数，返回负数取消创建
    @return NI_OK或参数、资源、回调错误，回调正值映射为NI_INVALID_STATE
    */
    static int32_t createClient(NetSenderGatewayState*& client, const NetSenderDesktopConfig& config);

    /** 配置已经准备且尚未连接的桌面目标
    @param [in,out] client 本桌面提供方实例
    @param [in] pid 非负，0按网关租约自动发现，正数仅用于受控目标
    @return OK或明确错误
    */
    static int32_t configureGateway(NetSenderGatewayState* client, int32_t pid);

    /** 接收器停止且没有租约时配置下次自管启动的共享区
    @param [in] config 每个字段采用ProcessWork.initReceive的单位与增长语义
    @return NI_OK或状态、参数错误，失败保留现有配置
    */
    static int32_t configureReceiver(const NetSenderReceiverConfig& config);

    /** 取得本模块实际使用的ProcessWork单例，供启动期配置通知、任务池、内存及目录
    @return 模块生命期的借用引用；配置须遵守ProcessWork独占生命周期契约
    */
    static ProcessWork& processWork();

    // 首次准备本机 IPC 时按可用内存比例选择模式；重复调用复用成功配置。
    static int32_t configureClientMemory();

    /** 特殊宿主在自己的ProcessWork.initReceive之前声明外部接收所有权
    宿主随后调用 initReceive，单块至少 16452 字节；prepareGateway 要求本代有效单包接纳上限至少 16440 字节。createClient 只创建静止对象。
    @return OK仅完成登记；已有未声明接收器为INVALID_STATE，一般业务使用默认自管接收器
    */
    static int32_t prepareExternalReceiver();

    /** 在任何接收租约或接收器启动之前，配置模块内收件箱借用槽的实际池
    @param [in] config 初始化槽数、最大槽数及增长策略；同一模块的所有客户端共用
    @return NI_OK或配置/资源/生命周期错误，失败保留原配置
    */
    static int32_t configureReceiverPool(const LockFreeHashMapPoolConfig& config);

    /** 外部宿主先释放全部Sender，再uninitReceive，最后调用本方法
    @return OK或INVALID_STATE；不停止外部资源
    */
    static int32_t externalReceiverStopped();

    /** 检查可最终释放，不驱动协议或业务回调
    @param [in] client 本提供方实例
    @return 协议及本地接纳均已收敛
    */
    static bool quiescent(const NetSenderGatewayState* client);
};