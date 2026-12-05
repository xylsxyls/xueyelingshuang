#pragma once
#include "NetSenderMacro.h"
#include "NetInterface/NetInterfaceAPI.h"
#include "NetSenderIpcChannel.h"
#include "NetSenderLocalRawListener.h"
#include "NetSenderLocalInboxPools.h"
#include "ProcessWork/ProcessWorkAPI.h"
#include <memory>

class NetSenderLocalState;
class NetSenderLocalInboxState;
struct NetSenderLocalInput;

// 原ProcessWork的单独消息类型，不改变既有枚举值或接收实现。
#define NET_SENDER_LOCAL_MESSAGE GATEWAY_LOCAL_MESSAGE

// 回调只拥有有界收件箱，不直接访问网络/业务状态。必须在ProcessWork停止回调后销毁。
class NetSenderAPI NetSenderLocalInbox : public ProcessReceiveCallback
{
public:
    /** 创建停用的分通道收件箱，不注册或初始化ProcessWork；容量由实际池决定
    */
    NetSenderLocalInbox();

    /** 在首次start或注册到ProcessWork之前替换实际接收池配置
    不得与任何本对象调用并发；外部不得仍持有旧收件箱输入租约。
    @param [in] pools 数据、控制、OPEN、入口节点和路由池配置
    @return NI_OK或配置、内存、状态错误；失败保留原配置
    */
    int32_t configurePools(const NetSenderLocalInboxPools& pools);

    /** 释放队列；宿主必须已经uninitReceive收敛原回调
    */
    ~NetSenderLocalInbox();

    /** 原ProcessWork回调仅做有界复制，忽略其他消息类型
    @param [in] sendPid 原IPC头中的进程号，不单独用作业务授权
    @param [in] buffer 本次借用数据
    @param [in] length 字节数
    @param [in] type NET_SENDER_LOCAL_MESSAGE才接纳
    */
    virtual void receive(int32_t sendPid, const char* buffer, int32_t length, MessageType type);

    /** 唯一协议owner停止接纳并等在途回调退出后释放缓存，不改ProcessWork单例；不能在原接收回调内调用
    */
    void stop();

public:
    /** 查询收件箱是否被运输启用，仅同一生命周期执行者调用
    @return true 表示当前已有运输使用，启动另一运输必须拒绝
    */
    bool active() const;

    /** 新传输实例启用收件箱，清除旧代次队列
    @param [in] server 是否允许未识别OPEN
    @return NI_OK或底层初始化、路由状态错误
    */
    int32_t start(bool server);

    /** 绑定本箱拥有的随机目标，仅运输owner调用
    @param [in] generation 16字节非零本地随机数
    @param [in] pid 已绑定的实际发送PID
    @param [in] peer owner分配且不复用的非零通道号
    @param [in] remote 服务端已经验证的远端16字节代次；客户端尚未知时为空
    @return OK或有界错误
    */
    int32_t allowGeneration(const uint8_t* generation, int32_t pid, uint64_t peer, const uint8_t* remote = nullptr);

    /** 删除已收敛目标，不再为其分配输入
    @param [in] generation 原16字节目标
    */
    void removeGeneration(const uint8_t* generation);

    /** 移走一条消息，只允许所属传输执行者调用
    @param [out] input 本DLL内部拥有的字节
    @return READY一条输入或单通道失败通知，NEED_MORE空；失败不终止其他通道
    */
    int32_t take(NetSenderLocalInput& input);

private:
    /** 禁止复制独占同步对象
    @param [in] other 不可复制实例
    */
    NetSenderLocalInbox(const NetSenderLocalInbox& other);

    /** 禁止复制独占同步对象
    @param [in] other 不可复制实例
    @return 不可调用
    */
    NetSenderLocalInbox& operator=(const NetSenderLocalInbox& other);

private:
    // 本模块独占状态，析构在本模块停止后释放。
    NetSenderLocalInboxState* m_state;
};

// 本机TLS通道监听者，回调仅由所属协议执行者调用
class NetSenderAPI NetSenderLocalListener
{
public:
    /** 析构接口
    */
    virtual ~NetSenderLocalListener();

    /** TLS就绪；仍须完成本地服务/客户端身份认证
    @param [in] peer 本传输内不复用的代次号
    @param [in] pid 已绑定该TLS通道的本地PID声明
    */
    virtual void onLocalReady(uint64_t peer, int32_t pid) = 0;

    /** 交付完整解密帧；不可同步等待或重入poll
    @param [in] peer 通道代次号
    @param [in] frame 本次借用，异步保存必须复制
    @return true 消费；false 须保持业务状态不变，下一轮重试该帧。IPC 累计 ACK 表示密文字节已交给 TLS。
    */
    virtual bool onLocalFrame(uint64_t peer, const NetInterfaceFrame& frame) = 0;

    /** 已释放协议和IPC句柄后的唯一终态
    @param [in] peer 本轮代次号
    @param [in] reason 原因
    */
    virtual void onLocalClosed(uint64_t peer, int32_t reason) = 0;
};

// 单个运输的执行预算和期限。所有值必须为正。
struct NetSenderAPI NetSenderLocalPolicy
{
public:
    // 每轮从收件箱分派的消息数
    uint32_t m_inputBudget;
    // 单通道每轮TLS或透明传输工作步数
    uint32_t m_peerSteps;
    // 单通道每轮交给IPC的载荷字节数
    uint32_t m_outputBytes;
    // 扫描对端进程是否退出的间隔毫秒
    uint32_t m_processCheckMs;
    // 排空本地输入或等待发布本代 END 的最长时间，单位毫秒，默认 5000
    uint32_t m_drainTimeoutMs;
    // 等待累计确认取得进展的期限毫秒
    uint32_t m_ackTimeoutMs;
    // 透明记录持续拒收或自管定时 PING 持续无法提交的期限毫秒
    uint32_t m_backpressureMs;
    // TLS心跳发送间隔毫秒
    uint32_t m_pingIntervalMs;
    // 等待上一次心跳应答的期限毫秒
    uint32_t m_pongTimeoutMs;
    // TLS通道连续无活动的期限毫秒
    uint32_t m_idleTimeoutMs;

public:
    /** 采用64条输入、64步、64KiB输出和桌面心跳默认期限
    */
    NetSenderLocalPolicy();
};

// 单执行者本地 TLS 通道。宿主先登记 inbox，再初始化 ProcessWork。单块至少 16452 字节，接收积压和批次池须能接纳 16440 字节正文。
// listen/connect及Raw入口检查容量；缺接收器返回INVALID_STATE，容量不足返回BUFFER_TOO_SMALL。
// 默认64块，块数只影响并发预算；增加块数不能替代单块长度。
// 不修改/初始化/关闭ProcessWork，不创建线程；CTask宿主拥有接收及停止次序。
// 参数或身份预校验失败可更正重试；收件箱启动后创建通道失败，应shutdown并为新连接创建实例。
class NetSenderAPI NetSenderLocal
{
public:
    /** 启动前设置本机运输本轮预算、心跳及关闭期限
    @param [in] policy 复制本实例参数；所有字段必须大于零
    @return NI_OK或配置、内存、状态错误
    */
    int32_t configurePolicy(const NetSenderLocalPolicy& policy);

    /** 启动前指定本机 TLS 帧的保活执行者。默认由运输自动保活。
    @param [in] enabled true 将 PING/PONG 随业务帧交给监听者，由监听者负责应答、编号和接收期限；
    false 使用本地策略的发送、应答和空闲期限。两种模式均保留 TLS 握手、IPC 确认及排空期限。
    @return NI_OK 已配置，启动或停止后为 NI_INVALID_STATE
    */
    int32_t configureListenerHeartbeat(bool enabled);

    /** 启动前设置每个本机发送通道实际使用的ProcessWork生产者表
    @param [in] config 此运输内未来通道采用的独立配置
    @return NI_OK或配置、内存、状态错误
    */
    int32_t configureProducers(const LockFreeMapConfig& config);

    /** 启动前设置本机TLS连接的双向密文字节上限
    @param [in] limits 正数指定上限，-1允许该方向按需增长
    @return NI_OK或配置、内存、状态错误
    */
    int32_t configureTlsQueueLimits(const CEncodeDecodeTlsQueueLimits& limits);

    /** 启动前配置本运输的实际IPC通道
    @param [in] options 独立的数据、空间信号及预映射参数
    @return NI_OK或参数、内存、状态错误
    */
    int32_t configureIpcOptions(const NetSenderIpcOptions& options);

    /** 首次listen/connect前配置透明传输输出的实际正文池
    @param [in] config 五级正文池配置，不额外设置排队条数上限
    @return NI_OK或配置、内存、状态错误；失败保留原池
    */
    int32_t configureOutputPool(const NetBufferPoolConfig& config);

    /** 在listen/connect之前配置实际通道对象池；只由生命周期owner串行调用
    @param [in] config 真实初始/最大槽数及增长策略，包含通道内发送器和生命周期状态
    @return NI_OK或配置/内存/状态错误；失败不替换旧配置
    */
    int32_t configurePeerPool(const LockFreeHashMapPoolConfig& config);

    /** 首次连接前复制TLS帧池配置；不得与本对象其他调用并发
    立即校验编解码预算和压缩设置；失败保留原配置。池资源在创建物理连接时申请并验证。
    @param [in] config 独立数据/控制记录及正文的基础池配置
    @return NI_OK 表示已复制；参数无效、状态不允许或内存不足时返回对应负值
    */
    int32_t configureConnectionPools(const NetConnectionPoolConfig& config);

    /** 借用安全收件箱，生命周期须覆盖本对象
    @param [in] inbox 已注册到原ProcessWork的收件箱
    */
    explicit NetSenderLocal(NetSenderLocalInbox& inbox);

    /** 收敛本实例，监听者仍须存活，不可在自身回调中销毁
    */
    ~NetSenderLocal();

    /** 接受本机TLS连接，不依据PID或进程名称自动信任服务
    @param [in] tls server=1，证书/私钥复制，entropy必须提供强随机且上下文持续有效
    @param [in] listener 借用到shutdown
    @param [in] maximum 非零启动预热提示，默认32；实际总容量由configurePeerPool决定
    @return OK或负数错误
    */
    int32_t listen(const NetInterfaceTlsOptions& tls, NetSenderLocalListener* listener, uint32_t maximum = 32);

    /** 连接指定本机网关PID，TLS仍必须验证证书及域名
    @param [in] pid 正数，不能为本进程
    @param [in] tls server=0，根及域名复制，entropy必须有效
    @param [in] listener 借用到shutdown
    @param [out] peer 接纳后的非零代次，失败清零；此时尚未TLS就绪
    @return OK或负数错误
    */
    int32_t connect(int32_t pid, const NetInterfaceTlsOptions& tls, NetSenderLocalListener* listener, uint64_t& peer);

    /** 校验并复制客户端配置，不打开远端IPC；成功后本对象只允许一次实际连接尝试
    @param [in] options 客户端身份与期限；必要字节由本对象持有，回调上下文仍借用
    @param [in] listener 借用至shutdown完成
    @return NI_OK已准备；状态或参数错误不创建远端peer
    */
    int32_t prepareConnect(const NetInterfaceTlsOptions& options, NetSenderLocalListener* listener);

    /** 使用已准备的配置创建唯一物理连接；资源失败后应shutdown并新建对象
    @param [in] pid 正数且不是本进程，非法PID不消费准备资格
    @param [out] peer 成功非零，失败清零
    @return NI_OK接纳；未准备、重复或已停止为NI_INVALID_STATE
    */
    int32_t connectPrepared(int32_t pid, uint64_t& peer);

    /** 监听NTW3密文字节，不创建本机TLS终止点；只供透明网关/端点管理适配
    @param [in] entropy 强随机代次源，不能为空
    @param [in] context 随机上下文，借用至shutdown
    @param [in] listener 借用监听者
    @param [in] maximum 非零启动预热提示；实际总容量由configurePeerPool决定
    @return NI_OK或错误；身份仍由端点管理/业务TLS验证
    */
    int32_t listenRaw(NetInterfaceEntropyFunction entropy, void* context, NetSenderLocalRawListener* listener, uint32_t maximum = 32);

    /** 打开透明本机路由，绝不依据PID信任服务
    @param [in] pid 网关发送地址
    @param [in] entropy 强随机源
    @param [in] context 随机上下文
    @param [in] listener 借用监听者
    @param [out] peer 成功非零，否则0
    @return NI_OK或错误
    */
    int32_t connectRaw(int32_t pid, NetInterfaceEntropyFunction entropy, void* context, NetSenderLocalRawListener* listener, uint64_t& peer);

    /** 复制一个外层路由记录，分片使用NIP2有序编号，ACK不限制发送数量
    @param [in] peer 原生IPC代次
    @param [in] record NTW3记录，正文必须已由端点保护
    @return NI_OK、NI_LIMIT_EXCEEDED未接纳或错误
    */
    int32_t sendRecord(uint64_t peer, const NetInterfaceTunnelRecord& record);

    /** 分轮驱动收件箱/TLS及累计确认，绝不调用旧阻塞send
    @return 启动且未停止为true
    */
    bool poll();

    /** 复制帧到共享C++连接队列，返回不代表业务成功
    @param [in] peer TLS就绪代次
    @param [in] frame 借用完整帧
    @return OK、LIMIT_EXCEEDED背压或其他错误
    */
    int32_t send(uint64_t peer, const NetInterfaceFrame& frame);

    /** 将握手协商的公开RPC压缩类型应用到本代TLS连接
    @param [in] peer 当前已就绪的本机TLS代次
    @param [in] types 调用期间借用，count为零时可为空
    @param [in] count 白名单项数，零清空
    @param [in] negotiated 是否已确认双方支持压缩
    @return NI_OK或参数、内存、状态错误
    */
    int32_t configureCompression(uint64_t peer, const uint32_t* types, uint32_t count, bool negotiated);

    /** 设置本代TLS的紧凑帧编码及解码能力
    @param [in] peer 当前已就绪的本机TLS代次
    @param [in] enabled 双方握手是否已同意紧凑格式
    @return NI_OK或状态错误
    */
    int32_t configureCompact(uint64_t peer, bool enabled);

    /** 标记关闭；继续 poll 以尝试发布本代 END，释放通道后仅回调一次本地终态
    @param [in] peer 本轮代次
    @param [in] reason 终止原因
    */
    void close(uint64_t peer, int32_t reason = 0);

    /** 停止本地传输及收件箱；已知对端代次时最后尝试发布 END，随后回收本地资源。宿主自行管理 ProcessWork
    */
    void shutdown();

    /** 当前通道数
    @return 包含标记关闭但尚未回报的通道
    */
    uint32_t peerCount() const;

public:
    /** 查询本层待发数据是否全部交给下层；只由协议执行者调用
    @param [in] peer 当前连接代次
    @return OK全部交付，READY仍有本层待发数据，负数失败；不表示远端收到
    */
    int32_t outputState(uint64_t peer) const;

    /** 限制本代排队输出的最晚提交时刻，只允许保持或缩短原期限
    调用者须先停止接纳新业务；在每次 IPC 提交前检查，已提交数据不撤回，终态 END 仍可收尾。
    @param [in] peer 当前活动代次，由本运输执行者串行调用
    @param [in] deadline 与 NetInterface 单调时钟同基准的非零绝对毫秒，默认不设此限制
    @return NI_OK 已保存，零期限为 NI_INVALID_ARGUMENT，代次非活动为 NI_INVALID_STATE
    */
    int32_t limitOutput(uint64_t peer, uint64_t deadline);

    /** 在协议执行者上查询本机运输是否正在推进或同步回收回调
    @return true 表示调用栈仍借用本对象，此时不能替换运输
    */
    bool polling() const;

private:
    /** 禁止复制协议所有权
    @param [in] other 不可复制实例
    */
    NetSenderLocal(const NetSenderLocal& other);

    /** 禁止复制协议所有权
    @param [in] other 不可复制实例
    @return 不可调用
    */
    NetSenderLocal& operator=(const NetSenderLocal& other);

private:
    // 本模块独占运输状态，shutdown后在本模块释放。
    NetSenderLocalState* m_state;
    // 客户端配置已准备但尚未消费唯一物理连接机会；不用于监听或Raw入口。
    bool m_prepared;
};