#pragma once
#include "NetSenderLocal.h"
#include "NetSenderLocalPacket.h"
#include "NetSenderLocalBuffer.h"
#include "NetSenderIpcChannel.h"
#include <deque>
#include <map>
#include "LockFreeHashMap/LockFreeHashMapAPI.h"
#include "LockFreeQueue/LockFreeQueueAPI.h"
#include <atomic>
#include <string>
#include <vector>
#include <set>
#include <array>

class NetSenderLocalInboxLane;

// 固定长度路由键，避免每条IPC输入构造堆字符串；目标号和远端OPEN号使用不同域
struct NetSenderLocalRouteKey
{
public:
    /** 复制回调期间的代次及已验证PID
    @param [in] generation 16字节代次
    @param [in] pid 正发送PID
    @param [in] open true查找远端OPEN，false查找本地目标
    */
    NetSenderLocalRouteKey(const uint8_t* generation, int32_t pid, bool open);

    /** 比较完整路由域，不只比较哈希
    @param [in] other 另一固定键
    @return 是否相同
    */
    bool operator==(const NetSenderLocalRouteKey& other) const;
public:
    // 随机通道身份，原样复制不改变协议字节序
    std::array<uint8_t, 16> m_generation;
    // 实际传输PID，不作为业务授权
    int32_t m_pid;
    // 本地目标和远端OPEN的域分隔
    bool m_open;
};

// 无状态哈希器，支持并发const调用
struct NetSenderLocalRouteHash
{
public:
    /** 混合完整键；碰撞仍由完整相等比较处理
    @param [in] key 固定路由键
    @return 平台宽度的哈希
    */
    size_t operator()(const NetSenderLocalRouteKey& key) const;
};

// 从回调队列移交给唯一协议owner的消息；字节独占，失败通知不分配正文。
struct NetSenderLocalInput
{
public:
    // 回调发布至owner接管期间保留通道；进入owner队列前清空，避免所有权成环
    std::shared_ptr<NetSenderLocalInboxLane> m_lane;
    // 实际ProcessWork发送PID，仅用于寻址，不作为业务授权。
    int32_t m_pid;
    // 收件箱登记的本地通道号；尚未识别的OPEN为0，绝不从网络包采用。
    uint64_t m_peer;
    // 正常输入为NI_OK；负数表示仅此通道的唯一接纳失败通知。
    int32_t m_reason;
    // 本模块独占字节，回调复制一次，随后只转移所有权。
    NetSenderLocalBuffer m_bytes;

public:
    /** 创建空输入，不分配正文
    */
    NetSenderLocalInput();

    /** 转移完整元数据及正文，原对象清空
    @param [in,out] other 被转移对象
    */
    NetSenderLocalInput(NetSenderLocalInput&& other);

    /** 释放旧正文并转移新输入，支持自移动
    @param [in,out] other 被转移对象
    @return 本对象
    */
    NetSenderLocalInput& operator=(NetSenderLocalInput&& other);

private:
    /** 禁止复制正文所有权
    @param [in] other 原对象
    */
    NetSenderLocalInput(const NetSenderLocalInput& other);

    /** 禁止复制正文所有权
    @param [in] other 原对象
    @return 不可调用
    */
    NetSenderLocalInput& operator=(const NetSenderLocalInput& other);
};

// owner独占FIFO；各消息的物理池槽覆盖排队及协议消费，不使用每通道条数限制
class NetSenderLocalInboxLane
{
public:
    /** 建立空通道，不分配正文
    @param [in] pid 绑定的实际发送PID；OPEN入口为0
    @param [in] peer 本地owner不复用的通道号；OPEN入口为0
    @param [in] remote 已知16字节远端代次，客户端尚未知时为空
    */
    NetSenderLocalInboxLane(int32_t pid, uint64_t peer, const uint8_t* remote = nullptr);

public:
    // 登记时固定，回调不能改写。
    int32_t m_pid;
    // owner分配的本地号，错误通知只影响此号。
    uint64_t m_peer;
    // 服务端登记的远端代次；未识别或客户端尚未知时全零。
    std::array<uint8_t, 16> m_remote;
    // 第一项接纳错误；后续输入丢弃直到owner移除此通道。
    std::atomic<int32_t> m_reason;
    // owner撤销路由后，旧快照只能释放输入，不能复活通道
    std::atomic<bool> m_retired;
    // owner已交付唯一失败通知，后续扫描不再重复排队
    bool m_failureTaken;
    // 是否已连入全箱就绪链。
    bool m_queued;
    // 就绪链前项，非拥有；仅协议owner访问。
    NetSenderLocalInboxLane* m_previous;
    // 就绪链后项，非拥有。
    NetSenderLocalInboxLane* m_next;
    // 本通道严格按原回调交付顺序，ACK/END不越过此前DATA。
    std::deque<NetSenderLocalInput> m_input;
};

// 回调与协议owner之间的有界同步状态；就绪链轮转出队，导入时仍扫描已登记通道的失败通知。
class NetSenderLocalInboxState
{
public:
    /** 创建停用的状态和独立OPEN入口
    @param [in] pools 实际存储及并发入口池配置
    */
    explicit NetSenderLocalInboxState(const NetSenderLocalInboxPools& pools = NetSenderLocalInboxPools());

    /** 外部生命周期已封闭后回收全部入口；不允许与新receive或owner推进并发析构
    */
    ~NetSenderLocalInboxState();

    /** owner撤销仅属于指定通道的键，失败后禁止继续创建新路由
    @param [in] key 原绑定键
    @param [in] lane 预期拥有者，不得删除其他通道的键
    */
    void eraseRoute(const NetSenderLocalRouteKey& key, const std::shared_ptr<NetSenderLocalInboxLane>& lane);

    /** owner导入有界回调队列，路由/就绪链只由此执行者修改
    */
    void pump();

    /** 竞争时定期让出CPU，不把CAS失败当成容量不足
    @param [in,out] retries 本次调用的失败计数
    */
    static void pauseContention(uint32_t& retries);

    /** 翻译路由登记结果，容量限制与真实分配失败分别报告
    @param [in] result 底层实际结果，已提交优先于附带诊断
    @return NI_OK或对应错误
    */
    static int32_t routeResult(const LockFreeHashMapResult& result);

    /** 丢弃owner队列并归还正文池槽，不触碰在途生产者拥有的租约
    @param [in,out] lane 本owner通道
    */
    void discard(NetSenderLocalInboxLane& lane);

    /** 封闭回调入口并等已进入回调退出；只在start/stop回收边界调用
    */
    void quiesce();

    /** 空通道首次就绪时无分配追加，已有位置不变
    @param [in,out] lane 本状态拥有的通道，owner调用
    */
    void queue(NetSenderLocalInboxLane& lane);

    /** 从就绪链摘除，不删除对象
    @param [in,out] lane 本状态拥有的通道，owner调用
    */
    void unqueue(NetSenderLocalInboxLane& lane);

    /** 只终止一个已登记通道；失败通知使用预留元数据，不依赖再次分配
    @param [in,out] lane 已登记通道，不能是OPEN入口
    @param [in] reason 负数错误，保留首次原因
    */
    void fail(NetSenderLocalInboxLane& lane, int32_t reason);

    /** 登记目标后将同源的待处理OPEN移到同一FIFO，防止后续DATA越过握手尾片
    @param [in,out] lane 已登记且已知远端代次的通道，owner调用
    */
    void adoptOpen(NetSenderLocalInboxLane& lane);

    /** 释放全部队列及通道索引，不触碰ProcessWork
    */
    void clear();

public:
    // start借用到stop的quiesce完成；回调发布后通知，不拥有执行循环
    NetExecution* m_execution;
    // 非独占回调借用：高位关闭，低31位在途数；新输入不等待其他生产者
    std::atomic<uint32_t> m_admission;
    // 路由查询或撤销失败时原子置位；owner结算旧通道并拒绝新绑定，静止clear后才复位
    std::atomic<bool> m_routeFailed;
    // 构造期实际池初始化结果，start失败时不开放回调
    int32_t m_initializationResult;
    // 单次导入和两个底层池独立的维护预算
    uint32_t m_importBudget;
    // 入口队列维护工作量
    uint32_t m_queueMaintenance;
    // 路由表运行期维护工作量
    uint32_t m_routeMaintenance;
    // 路由清理后的维护工作量
    uint32_t m_clearMaintenance;
    // 基础池必须晚于所有输入和owner持有的租约销毁
    NetBufferPool m_dataPool;
    // 控制消息独立池
    NetBufferPool m_controlPool;
    // 未识别OPEN独立池
    NetBufferPool m_openPool;
    // 共同MPSC入口转交独占指针，保留同生产者OPEN/DATA/ACK/END发布顺序
    LockFreeQueue<NetSenderLocalInput*> m_incoming;
    // 发布不可变绑定；值副本保留通道生命期，删除路由不销毁正在复制输入的通道
    LockFreeHashMap<NetSenderLocalRouteKey, std::shared_ptr<NetSenderLocalInboxLane>, NetSenderLocalRouteHash> m_routes;
    // 随机目标到稳定通道；并发路由物理池决定可登记量，PID仅作运输绑定
    std::map<std::array<uint8_t, 16>, std::shared_ptr<NetSenderLocalInboxLane>> m_generations;
    // 未识别OPEN单独限制在途正文与数量。所有通道共用入口队列，队列满时已绑定通道也可能入队失败。
    std::shared_ptr<NetSenderLocalInboxLane> m_open;
    // 就绪链首项，摘取为常数时间并轮转仍有输入的通道；take 还会执行导入及失败扫描。
    NetSenderLocalInboxLane* m_first;
    // 就绪链末项。
    NetSenderLocalInboxLane* m_last;
    // 首次start后禁止替换物理池，stop不使外部未释放租约失效
    bool m_started;
    // start到stop期间接纳输入。
    bool m_active;
    // 只有服务端接纳目标全零的OPEN。
    bool m_acceptOpen;
};

// 单次回调的非独占生命周期借用；不同回调并行，关闭只拒绝新进入者
class NetSenderLocalInboxCall
{
public:
    /** 进入当前接纳代次，尚未读取任何可重置配置
    @param [in,out] state 稳定收件箱状态
    */
    explicit NetSenderLocalInboxCall(NetSenderLocalInboxState& state);

    /** 完成所有队列/错误发布后归还
    */
    ~NetSenderLocalInboxCall();

    /** 查询本次是否可读取接纳配置
    @return 是否已接纳
    */
    bool accepted() const;
private:
    /** 禁止复制借用
    @param [in] other 原对象
    */
    NetSenderLocalInboxCall(const NetSenderLocalInboxCall& other);

    /** 禁止重复归还
    @param [in] other 原对象
    @return 不可调用
    */
    NetSenderLocalInboxCall& operator=(const NetSenderLocalInboxCall& other);
private:
    // 由外层Hub/宿主保留至本次回调完成
    NetSenderLocalInboxState& m_state;
    // 仅成功时归还借用计数
    bool m_accepted;
};

// 一片密文的独占存储及消费位置，只能移动不能复制
struct NetSenderLocalChunk
{
public:
    // 本条NIP2序号，待发送记录初始为0
    uint64_t m_packet;
    // 当前已消费字节数，包含内部信封偏移
    uint32_t m_offset;
    // 本层独占物理正文槽，移动时连同池所有权转交
    NetSenderLocalBuffer m_bytes;

public:
    /** 创建空的独占缓冲，兼容v120不隐式生成移动操作的行为
    */
    NetSenderLocalChunk();

    /** 转移字节缓冲，不复制正文
    @param [in,out] other 转移后标量清零，字节所有权归本对象
    */
    NetSenderLocalChunk(NetSenderLocalChunk&& other);

    /** 释放旧缓冲并转移新缓冲；支持自移动
    @param [in,out] other 被转移的独占对象
    @return 本对象
    */
    NetSenderLocalChunk& operator=(NetSenderLocalChunk&& other);
private:
    /** 禁止复制独占缓冲
    @param [in] other 不可复制对象
    */
    NetSenderLocalChunk(const NetSenderLocalChunk& other);

    /** 禁止复制赋值
    @param [in] other 不可复制对象
    @return 不可调用
    */
    NetSenderLocalChunk& operator=(const NetSenderLocalChunk& other);
};

// 一个本地通道的输入生命周期；反向接收器消失不等于本方向已交付EOF
enum NetSenderLocalPhase
{
    // 允许发送；仍可能处于TLS握手或等待首条数据
    NET_LOCAL_ACTIVE,
    // 反向接收器已失效，禁止再发送，有限等待本方向已提交的尾包和END
    NET_LOCAL_DRAINING,
    // 已收到本代有序END，只交付此前输入，不再补发ACK或心跳
    NET_LOCAL_ENDED,
    // 唯一终态已经确定，等待owner移除资源并通知监听者
    NET_LOCAL_CLOSED
};

// 单执行者拥有的NIP2通道，两种协议模式共用一套生命周期和额度
class NetSenderLocalPeer
{
public:
    /** 显式初始化全部标量和随机代次，不依赖隐式值初始化
    */
    NetSenderLocalPeer();

    /** 单向进入排空阶段，期限由所属运输策略决定，不因重复失效或重复END重置首次排空起点
    @param [in] now 单调毫秒，与所属poll同一时钟
    @param [in] end true表示已收到本代有序END；false仅表示反向传输已失效
    */
    void drain(uint64_t now, bool end);

public:
    // 实际ProcessWork发送PID，仅用于寻址，不作为业务授权
    int32_t m_pid;
    // 唯一终态原因，只在关闭时确定
    int32_t m_reason;
    // 是否已经向所属监听者报告就绪
    bool m_ready;
    // 唯一关闭阶段，替代可同时矛盾的closing/ended组合
    NetSenderLocalPhase m_phase;
    // 是否已绑定对端非零随机代次
    bool m_remoteKnown;
    // CLOSED 时仍需交付 END；等待已发布 OPEN 的反向代次，或等待同一发送器恢复容量
    bool m_endPending;
    // 本端16字节随机代次，绑定本实例输入
    uint8_t m_local[16];
    // 对端16字节随机代次，绑定本实例输出
    uint8_t m_remote[16];
    // 已消费但尚未交给反向IPC的累计确认号
    uint64_t m_ackPending;
    // 当前最早未确认批次开始或实际ACK推进的毫秒
    uint64_t m_ackTime;
    // 最后消费业务帧的单调毫秒
    uint64_t m_activity;
    // 首次进入输入排空，或本地关闭开始等待发布 END 的毫秒；重试不续期
    uint64_t m_drainSince;
    // 上层关闭排空的绝对输出截止毫秒，0 表示未限制；首次设置后只允许缩短
    uint64_t m_outputDeadline;
    // 最近一次心跳提交的单调毫秒
    uint64_t m_pingTime;
    // 待回心跳号，0表示没有在途心跳
    uint64_t m_pingId;
    // 定时 PING 首次遇到发送池背压后的提交截止；接纳后清零，再开始等待 PONG。
    uint64_t m_pingSubmitDeadline;
    // 本代独占的发送和累计接收序号，不按未确认包数阻止发送
    NetSenderLocalWindow m_window;
    // 只绑定本代ProcessWork接收器的反向发送通道
    NetSenderIpcChannel m_sender;
    // TLS模式的独占协议连接，Raw模式为空
    std::unique_ptr<NetInterfaceConnection> m_connection;
    // 顺序拥有完整IPC密文片，每片持续占用收件箱实际正文池
    std::deque<NetSenderLocalChunk> m_input;
    // Raw模式的独占NTW3解码器，TLS模式为空
    std::unique_ptr<NetInterfaceTunnel> m_rawDecoder;
    // Raw待发记录，正文已经复制，按入队顺序分片
    std::deque<NetSenderLocalChunk> m_rawOutput;
    // 透明监听者拒收当前记录后的单调截止毫秒；零表示尚未拒收。
    uint64_t m_rawDeadline;
};

// 本机通道协调器，借用收件箱和监听者，不拥有ProcessWork生命周期或线程
class NetSenderLocalState
{
public:
    /** 绑定收件箱和当前PID，尚未启用
    @param [in] inbox 借用对象
    */
    explicit NetSenderLocalState(NetSenderLocalInbox& inbox);

    /** 擦除复制的私钥，外层先shutdown收敛回调
    */
    ~NetSenderLocalState();

    /** 初始化实际通道池，预热提示不会成为通道接纳阈值
    @param [in] initialPeers 非零启动预热槽数，不能超过显式物理池上限
    @return NI_OK或配置/分配错误
    */
    int32_t preparePeers(uint32_t initialPeers);

    /** 擦除本次 TLS 配置复制的服务端私钥，并解除下次建连使用的引用
    */
    void wipePrivateKey();

    /** 复制TLS配置并启用收件箱
    @param [in] tls 配置
    @param [in] listener 监听者
    @param [in] server 模式
    @param [in] maximum 启动预热提示，不是通道接纳阈值
    @return OK或负数
    */
    int32_t configure(const NetInterfaceTlsOptions& tls, NetSenderLocalListener* listener, bool server, uint32_t maximum);

    /** 启用透明字节路径，与原TLS配置互斥
    @param [in] entropy 强随机
    @param [in] context 随机上下文
    @param [in] listener 原始记录监听
    @param [in] server 是否监听
    @param [in] maximum 启动预热提示，不是通道接纳阈值
    @return NI_OK或错误
    */
    int32_t configureRaw(NetInterfaceEntropyFunction entropy, void* context, NetSenderLocalRawListener* listener, bool server, uint32_t maximum);

    /** 推进原窗口、确认和原始记录，不解密
    @param [in] id 代次
    @param [in,out] peer 独占状态
    */
    void pumpRaw(uint64_t id, NetSenderLocalPeer& peer);

    /** 创建一个本地TLS代次及有界发送器
    @param [in] pid 对端PID
    @param [in] remote 服务器接收OPEN时的对端16字节；客户端可空
    @param [out] peer 新内部号
    @return OK或负数
    */
    int32_t createPeer(int32_t pid, const uint8_t* remote, uint64_t& peer);

    /** 验证本地信封并投递到正确代次，不采用PID作为授权
    @param [in,out] input 收件箱弹出的完整包；接纳数据后转移缓冲所有权，不在返回后借用
    */
    void accept(NetSenderLocalInput& input);

    /** 推进单个共享TLS连接及字节确认
    @param [in] id 本轮号
    @param [in,out] peer 独占状态
    */
    void pump(uint64_t id, NetSenderLocalPeer& peer);

    /** TLS路径推进协议与真实输入；在每次业务交付前检查排空总期限
    @param [in] id 本轮号
    @param [in,out] peer 独占状态
    */
    void pumpTls(uint64_t id, NetSenderLocalPeer& peer);

    /** 在排空阶段交付下一条前缀前检查原始总期限，活动代次不关闭
    @param [in] id 本轮通道号
    @param [in,out] peer 仍由唯一执行者持有的通道
    @param [in] current 当前同域单调毫秒
    @return 本次到期并关闭时true
    */
    bool expireDrain(uint64_t id, NetSenderLocalPeer& peer, uint64_t current);

    /** 用本次观察时刻检查活跃 TLS 代次的心跳，在到期时关闭并返回 true。
    @param [in] id 本轮通道号
    @param [in,out] peer 已绑定通道
    @param [in] current 当前单调毫秒
    @return true 表示已到期并关闭，false 表示仍在期限内
    */
    bool expireHeartbeat(uint64_t id, NetSenderLocalPeer& peer, uint64_t current);

    /** 登记剩余排空或累计确认期限；排空输入另在交付前检查。
    @param [in] id 本轮通道号
    @param [in,out] peer 已绑定通道
    @param [in] current 交付后的单调时刻
    */
    void checkTransportDeadline(uint64_t id, NetSenderLocalPeer& peer, uint64_t current);

    /** 获取允许发送或设置协商选项的TLS连接，仅限本执行者当前调用
    @param [in] id 本机运输代次
    @return 已就绪且仍活动的TLS连接，其他代次或透明运输返回空
    */
    NetInterfaceConnection* writableConnection(uint64_t id) const;

    /** 根据未提交原因决定排空或关闭，不重发已提交字节
    @param [in] id 本轮号
    @param [in,out] peer 独占状态
    @param [in] result NetSenderIpc返回值，BUSY保持原顺序和状态
    */
    void sendFailure(uint64_t id, NetSenderLocalPeer& peer, int32_t result);

    /** 编码并尝试发布一个本地包，不阻塞
    @param [in,out] peer 通道
    @param [in] kind 包种类
    @param [in] number 包/ACK号
    @param [in] data 密文或空
    @param [in] size 密文字节
    @return NetSenderIpc结果
    */
    int32_t transmit(NetSenderLocalPeer& peer, uint32_t kind, uint64_t number, const uint8_t* data, uint32_t size);

    /** 标记关闭，不在回调中立即删除
    @param [in] id 本轮号
    @param [in] reason 原因
    @return 本次首次进入关闭态且可以在下一次 collect 回收时为 true
    */
    bool close(uint64_t id, int32_t reason);

    /** 删除关闭对象后回报唯一终态
    */
    void collect();

    /** 单执行者有界推进
    @return 是否仍启用
    */
    bool poll();

    /** 停止，不重入正在执行的回调
    */
    void shutdown();

    /** 单调毫秒
    @return 当前时间
    */
    static uint64_t now();

public:
    // 借用到全部本地传输停止，不负责收件箱释放。
    NetSenderLocalInbox* m_inbox;
    // 借用TLS监听者，须活到shutdown完成，Raw模式为空
    NetSenderLocalListener* m_listener;
    // 借用Raw监听者，须活到shutdown完成，TLS模式为空
    NetSenderLocalRawListener* m_rawListener;
    // 本实例固定TLS参数，指针指向下列自有副本或已约定的宿主上下文
    NetInterfaceTlsOptions m_options;
    // 当前运输使用的轮询、保活及背压期限
    NetSenderLocalPolicy m_policy;
    // 本运输内发送通道的独立通知和预映射参数
    std::unique_ptr<NetSenderIpcOptions> m_ipcOptions;
    // 每个新通道独立创建一份生产者表；为空时使用ProcessWork默认
    std::unique_ptr<LockFreeMapConfig> m_producers;
    // 新建本机TLS连接各自的双向密文限额
    CEncodeDecodeTlsQueueLimits m_ciphertext;
    // 新本机TLS连接的帧池配置，运输启动后不可替换
    std::unique_ptr<NetConnectionPoolConfig> m_connectionPools;
    // 复制的受信任CA字节
    std::vector<uint8_t> m_authority;
    // 复制的本地服务证书字节
    std::vector<uint8_t> m_certificate;
    // 监听器所有的服务私钥，启动失败或停止收敛时擦除
    std::vector<uint8_t> m_privateKey;
    // 复制的TLS验证域名
    std::string m_hostname;
    // Raw输出的物理正文池，须比全部通道队列晚销毁
    std::unique_ptr<NetBufferPool> m_outputPool;
    // 后续启动使用的实际通道池配置，只由生命周期owner修改
    std::unique_ptr<LockFreeHashMapPoolConfig> m_peerConfig;
    // 实际通道对象池，必须晚于全部通道回收；原maximum参数只作启动预热提示
    std::unique_ptr<NetObjectPool<NetSenderLocalPeer>> m_peerPool;
    // owner独占的活跃通道引用表，地址不受索引增长影响
    std::map<uint64_t, NetObjectReference<NetSenderLocalPeer>> m_peers;
    // 实际ProcessWork发送PID，仅用于寻址，不作为业务授权
    int32_t m_pid;
    // 已分配的最大本地通道号，不回绕复用
    uint64_t m_lastPeer;
    // 已分配的最大心跳号，不回绕复用
    uint64_t m_lastPing;
    // 最近一次开始处理输入、进程检查或通道的单调毫秒快照
    uint64_t m_now;
    // 上一次有界进程存活扫描的毫秒
    uint64_t m_processCheckAt;
    // true 时由应用会话接收 PING/PONG 并管理空闲与应答期限，运输只管理 TLS 与 IPC。
    bool m_listenerHeartbeat;
    // 配置成功后启用；同一实例运行期不允许重新配置
    bool m_started;
    // owner已开始停止，拒绝新输入和发送
    bool m_stopping;
    // owner执行中的重入保护，不用于跨线程同步
    bool m_polling;
};