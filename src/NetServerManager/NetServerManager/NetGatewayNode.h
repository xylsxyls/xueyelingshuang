#pragma once
#include "NetWork/NetWorkAPI.h"
#include "NetSender/NetSenderAPI.h"
#include "NetGatewayNodeConfig.h"
#include "NetGatewayNodeState.h"
#include "NetGatewayNodeRecordPool.h"
#include <map>
#include <set>
#include <string>

// 一个独立网关节点的管理/密文入口。业务身份和通道由后续注册/路由表决定。
class NetGatewayNode : private NetLinkTransportListener
{
public:
    /** 复制本机节点身份，不在构造启动网络
    @param [in] name 唯一节点证书名
    @param [in] certificate 内置根签发的公开叶证书
    @param [in] privateKey 节点独立私钥，不是CA私钥
    */
    NetGatewayNode(const std::string& name, const std::string& certificate, const std::string& privateKey);

    /** 使用独立的公网上行、监听及节点池配置；资源参数在构造时复制
    @param [in] name,certificate,privateKey 节点身份及凭据
    @param [in] config 节点各实际池及本机链路配置
    @param [in] receive 本进程IPC接收区配置
    */
    NetGatewayNode(const std::string& name, const std::string& certificate, const std::string& privateKey,
        const NetGatewayNodeConfig& config, const NetGatewayReceiveConfig& receive);

    /** 为本代节点复制身份、资源配置及监听与拨号的宿主回调
    @param [in] name 节点身份的证书名
    @param [in] certificate 节点的公开叶证书
    @param [in] privateKey 与叶证书配对的节点私钥
    @param [in] resources 本代节点、接收区及两个方向的宿主配置，仅在构造期间读取
    @param [in] useHostPools true 使用 resources 中各方向选定的桥池模板，false 使用 NetWork 的进程默认模板
    */
    NetGatewayNode(const std::string& name, const std::string& certificate, const std::string& privateKey,
        const NetServerResourceConfig& resources, bool useHostPools = true);

    /** 在监听状态析构前收敛回调并擦除私钥副本
    */
    ~NetGatewayNode();

    /** 在首次监听、建立路由或停止前替换转发记录与正文的实际池
    @param [in] bodies 正文大小级存储配置
    @param [in] records 转发记录槽配置
    @return NI_OK或状态、配置、分配错误，失败保留原池
    */
    int32_t configureRecordPools(const NetBufferPoolConfig& bodies, const LockFreeHashMapPoolConfig& records);

    /** 在首次启动前配置控制记录及正文的实际存储，与数据转发池独立
    @param [in] bodies 正文大小级配置
    @param [in] records 控制记录槽配置
    @return NI_OK或配置、状态、内存错误；失败保留原配置
    */
    int32_t configureControlPools(const NetBufferPoolConfig& bodies, const LockFreeHashMapPoolConfig& records);

    /** 首次启动前配置实际逻辑路由记录池，每项覆盖从OPEN准备到终态回收
    @param [in] config 实际槽容量及增长策略，不另设每来源通道数限制
    @return NI_OK或配置、状态、内存错误，失败保留原池
    */
    int32_t configureRoutePool(const LockFreeHashMapPoolConfig& config);

    /** 首次登记种子或启动前配置发现候选、成员和主动连接的实际记录池
    @param [in] config 每类物理槽配置；失败不改变原池
    @return NI_OK或配置、状态、内存错误
    */
    int32_t configureDiscoveryPools(const LockFreeHashMapPoolConfig& config);

    /** 启动NTW3公开管理入口；不允许公共服务注册
    @param [in] address 数值监听地址
    @param [in] port 0用于隔离测试
    @param [in] advertise 数值可达地址，不能发布0.0.0.0/::
    @param [in] capacity 非零预留提示；真实连接接纳由底层连接池决定
    @return NI_OK或错误
    */
    int32_t listen(const char* address, uint32_t port, const std::string& advertise, uint32_t capacity);

    /** 有界驱动，不创建线程
    @return 是否仍运行
    */
    bool poll();

    /** 停止全部所属连接
    */
    void shutdown();

    /** 实际入口端口
    @return 未监听时0
    */
    uint32_t localPort() const;

    /** 登记启动候选地址，不授予节点身份，不在调用中进行阻塞连接
    @param [in] address 数值IP
    @param [in] port 1至65535
    @return NI_OK或错误；重复地址不重复登记
    */
    int32_t addSeed(const std::string& address, uint32_t port);

    /** 登记本代已校验的启动种子；登记失败时调用方停止并回收本节点
    @param [in] seeds 与容量预检共用的规范化端点集合
    @return 所有端点登记成功为 NI_OK，失败时返回第一项错误
    */
    int32_t addSeeds(const NetGatewaySeeds& seeds);

    /** 启动阶段加载公开候选并准备异步原子缓存，不信任缓存中的身份
    @param [in] path identity目录中的nodes.cache完整UTF8路径，最多 4059 字节
    @return NI_OK或错误；损坏/过期缓存丢弃并从种子重建
    */
    int32_t configureCache(const std::string& path);

private:
    /** 转换管理消息定宽整数的本机表示与小端 Variant 表示
    @param [in] value 本机或线路表示的 int32_t 或 uint64_t
    @return 对应另一字节序的整数位模式
    */
    template <typename Integer>
    static Integer littleEndian(Integer value);

    /** 将同一已校验的端点登记为固定种子，已有候选只更改种子标志
    @param [in] key 规范化数值 IP 及已校验端口
    @return NI_OK 或候选池、索引分配错误
    */
    int32_t addCanonicalSeed(const std::pair<std::string, uint32_t>& key);

    /** 处理管理握手确认的身份，不依据传输地址授予权限
    @param [in] peer 本适配器内的运输代次
    @param [in] identity 回调期间借用的已验证身份
    */
    virtual void onLinkReady(uint64_t peer, const NetInterfaceLinkPeer& identity);

    /** 按来源代次分派完整管理帧，背压时不消费
    @param [in] peer 已认证运输代次
    @param [in] frame 回调期间借用的管理帧
    @return true已处理或拒绝，false未消费且需稍后重试
    */
    virtual bool onLinkControl(uint64_t peer, const NetInterfaceFrame& frame);

    /** 按已建立路由转交透明密文，不解密业务正文
    @param [in] peer 来源运输代次
    @param [in] record 回调期间借用的完整记录
    @return true已接纳或拒绝，false无副作用背压
    */
    virtual bool onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& record);

    /** 回收该代次的路由及关联状态，不影响其他物理连接
    @param [in] peer 已关闭运输代次
    @param [in] reason 下层关闭原因
    */
    virtual void onLinkClosed(uint64_t peer, int32_t reason);

    /** 回复一次管理请求，完整请求号保持原值
    @param [in] peer 管理代次
    @param [in] original 已验证请求
    @param [in] status 管理结果
    @return NI_OK、NI_LIMIT_EXCEEDED或错误
    */
    int32_t reply(uint64_t peer, const NetInterfaceFrame& original, int32_t status);

    /** 在实际池中完整准备控制输出，尚不加入任何目标队列
    @param [in] frame 管理帧元数据
    @param [in] bytes 正文副本来源；长度按管理协议检查
    @param [out] output 必须为空；成功持有记录与正文的实际租约
    @return NI_OK或实际池容量、参数、分配错误
    */
    int32_t prepareControl(const NetInterfaceFrame& frame, const std::string& bytes,
        NetObjectReference<NetGatewayNodeControl>& output);

    /** 将完整控制帧复制进有界节点队列
    @param [in] peer 代次
    @param [in] frame 管理头
    @param [in] bytes protobuf正文
    @return NI_OK或错误
    */
    int32_t queueControl(uint64_t peer, const NetInterfaceFrame& frame, const std::string& bytes);

    /** 唯一执行者将已拥有的管理输出交给正确的TCP/IPC适配
    */
    void flushControls();

    /** 按预算轮转两方向的密文积压，收回持续阻塞并已到期的路由
    */
    void flushRecords();

    /** 按活跃及未反映接纳数挑选同产品健康实例，不改变任何计数
    @param [in] peer 请求方运输代次
    @param [in] product 目标产品
    @param [in] instance 非零时仅本机该精确实例，零时按负载选择
    @param [in] now 单调毫秒
    @param [out] output 成功时复制选择值；失败保持不变
    @return 是否存在尚有硬容量的健康实例
    */
    bool select(uint64_t peer, uint32_t product, uint64_t instance, uint64_t now,
        NetGatewayNodeSelection& output) const;

    /** 为逻辑通道挑选就绪实例并固定到结束
    @param [in] peer 请求方
    @param [in] frame OPEN管理请求
    @param [in] mesh 是否由节点请求精确本机实例
    @return NI_OK或错误
    */
    int32_t open(uint64_t peer, const NetInterfaceFrame& frame, bool mesh = false);

    /** 单执行者推进对等节点连接、快照、发现、迟到请求回收及候选退避
    */
    void pollMesh();

    /** 按本轮时间检查全部节点发现期限，并轮转提交等待共享控制槽的发现请求和快照
    @param [in] now 本轮单调毫秒
    */
    void pollMeshControls(uint64_t now);


    /** 查询能覆盖候选的主动拨号或已认证节点，优先核对上次匹配的物理代次
    @param [in] endpoint 已规范化的候选端点
    @param [in,out] candidate 候选及其上次匹配，旧关联失效时更新连接号
    @return 已有匹配的物理连接时为 true
    */
    bool candidateConnected(const std::pair<std::string, uint32_t>& endpoint, NetGatewayNodeCandidate& candidate) const;

    /** 当前成员过期后回收其动态候选，不改变任何活跃业务路由
    @param [in] now 本轮固定单调毫秒
    */
    void expireMembers(uint64_t now);

    /** 更新已接纳成员的容量、启动、快照修订及最近出现时间
    @param [in,out] member 复用或首次登记的成员槽
    @param [in] point,verified 已通过验证的描述及认证状态
    */
    void refreshMember(NetGatewayNodeMember& member, const NetInterfaceDirectoryPoint& point, bool verified);

    /** 登记更早的成员或退役期限，零表示超出单调时钟范围
    @param [in] until,now 新的到期时刻及本次更新的单调毫秒
    */
    void scheduleMemberExpiry(uint64_t until, uint64_t now);

    /** 为首次或连续失败的候选安排带抖动的指数退避
    @param [in,out] candidate 借用候选并更新基数和截止
    @param [in] now 本轮单调毫秒
    */
    void retryCandidate(NetGatewayNodeCandidate& candidate, uint64_t now);

    /** 按更新、定期刷新或失败重试期限向存储器提交下一份有界候选摘要
    @param [in] now 本轮单调毫秒
    @param [in] storeStatus 文件存储最近一次异步结果
    */
    void updateCache(uint64_t now, int32_t storeStatus);

    /** 仅在可完整广播该服务并排队成功回执后提交注册状态
    @param [in] own 当前节点的公开目录项
    @param [in] peer 该服务的已认证本机代次
    @param [in] frame 原 READY 请求
    @param [in] service 已校验的容量、窗口和权重
    @return 回执排队结果；单帧放不下的服务收到容量错误
    */
    int32_t registerService(const NetInterfaceDirectoryPoint& own, uint64_t peer,
        const NetInterfaceFrame& frame, const NetGatewayNodeService& service);

    /** 编码本机全部服务；可额外评估一条尚未提交的注册
    @param [in] own 当前节点的公开目录项
    @param [in] registering 唯一候选代次，零表示仅编码已注册服务
    @param [in] service registering 非零时为该服务已校验的参数
    @param [out] bytes 成功时完整的单帧正文
    @return NI_OK 或协议、内存、资源错误
    */
    int32_t encodeSnapshot(const NetInterfaceDirectoryPoint& own, uint64_t registering,
        const NetGatewayNodeService* service, std::string& bytes) const;

    /** 发布新修订，首次发布、服务变化或上次编码失败时重建快照正文
    @return NI_OK或错误
    */
    int32_t buildSnapshot();

    /** 只采纳已认证NODE自己的服务快照
    @param [in] peer 当前NODE代次
    @param [in] frame 有界管理事件
    @return 接纳或无副作用背压
    */
    bool snapshot(uint64_t peer, const NetInterfaceFrame& frame);

    /** 处理本节点曾发起的发现/精确实例OPEN回执
    @param [in] peer 已认证NODE代次
    @param [in] frame 完整管理回应
    @param [in] now 分派该回应时的单调毫秒，用于检查对应请求的期限
    @return 接纳或无副作用背压
    */
    bool meshResponse(uint64_t peer, const NetInterfaceFrame& frame, uint64_t now);

    /** 处理邻居通知的既有逻辑通道终止，不终止该邻居其他路由
    @param [in] peer 已认证NODE代次
    @param [in] frame CHANNEL_CLOSE事件
    @return 接纳
    */
    bool meshClose(uint64_t peer, const NetInterfaceFrame& frame);

    /** 轮换发布含本机的单帧目录，只有目标接纳后才提交游标
    @param [in] own 当前节点的公开目录项
    @param [in,out] after 上一页末项名，空串从首项开始；失败时保持原值
    @param [in] peer 发现请求方的已认证连接，提交本机缓存时为零
    @param [in] request 回调期间借用的发现请求，空指针表示提交本机缓存
    @return NI_OK 已接纳、NI_LIMIT_EXCEEDED 控制池背压或负错误
    */
    int32_t publishDirectory(const NetInterfaceDirectoryPoint& own, std::string& after, uint64_t peer,
        const NetInterfaceFrame* request);

    /** 将验证完的地址提示加入有界成员/连接候选；提示不等于节点认证
    @param [in] point 合法完整条目
    @param [in] verified 是否来自该节点自己的认证连接
    @return NI_OK或错误
    */
    int32_t remember(const NetInterfaceDirectoryPoint& point, bool verified);

    /** 返回本节点的公开地址及本次启动代次
    @return 完整条目
    */
    NetInterfaceDirectoryPoint self() const;

    /** 向带作用域的TCP/IPC/主动节点运输排队管理帧
    @param [in] peer 网关代次
    @param [in] frame 借用管理帧
    @return NI_OK或错误
    */
    int32_t sendControl(uint64_t peer, const NetInterfaceFrame& frame);

    /** 按真实接收方回传额度，不能凭空扩大或改变通道归属
    @param [in] peer 已认证代次
    @param [in] frame CREDIT事件
    @return true接纳，false无副作用背压
    */
    bool credit(uint64_t peer, const NetInterfaceFrame& frame);

    /** 按通道顺序结束输入，已接纳的正向或反向前缀优先于给接收端的关闭通知
    @param [in] route 路由号
    @param [in] sender 报告结束的非零物理代次
    @param [in] reason 原始结束原因
    */
    void endRouteInput(uint64_t route, uint64_t sender, int32_t reason);

    /** 查询某方向已接纳的最后一条业务记录能否被管理关闭事件超越
    @param [in] route 关停中的路由
    @param [in] sender 源端代次
    @return NI_OK 全部已到达接收端或发出，NI_READY 仍有积压，负数表示运输已终止
    */
    int32_t drainState(const NetGatewayNodeRoute& route, uint64_t sender) const;

    /** 在收到确认或扫描排空状态时检查总期限，有结果便通知对端并释放路由
    @param [in] id 已进入关闭排空的路由号
    @param [in] route 属于该编号的路由，只借用至回收前
    */
    void pollClosingRoute(uint64_t id, const NetGatewayNodeRoute& route);

    /** 推进待排空路由，先完成的通道独立通知接收端，到期归还资源
    */
    void flushClosingRoutes();

    /** 释放路由、反向索引及实例使用数，通知仍活跃端点
    @param [in] route 节点路由号
    @param [in] sender 已关闭或主动结束的一侧，0两侧均通知
    @param [in] reason 终止原因
    */
    void retire(uint64_t route, uint64_t sender, int32_t reason);

    /** 按带作用域的代次发送业务密文
    @param [in] peer 代次
    @param [in] record 借用密文
    @return NI_OK或错误
    */
    int32_t sendRecord(uint64_t peer, const NetInterfaceTunnelRecord& record);

    /** 标记关闭，不在回调中销毁运输适配
    @param [in] peer 带作用域代次
    @param [in] reason 原因
    */
    void close(uint64_t peer, int32_t reason);

    /** 查询非活跃编号是否已越过本物理代次的不可复用水位
    @param [in] peer 带作用域的物理代次
    @param [in] channel 已经确认不在活跃路由索引中的通道
    @return 旧编号或不可再分配的旧间隙；未知未来编号仍拒绝
    */
    bool retired(uint64_t peer, uint64_t channel) const;

    /** 禁止复制节点身份、路由和运输所有权
    @param [in] other 不可复制节点
    */
    NetGatewayNode(const NetGatewayNode& other);

    /** 禁止复制节点身份、路由和运输所有权
    @param [in] other 不可复制节点
    @return 不可调用
    */
    NetGatewayNode& operator=(const NetGatewayNode& other);

private:
    // 此节点独立的批量发送、转发、发现、缓存和退避策略。
    NetGatewayNodePolicy m_policy;
    // 节点生命周期内复用的主动连接模板和本地启动参数。
    NetLinkTransportConfig m_outboundConfig;
    // 本节点接收器各块的容量和扩缩容规则。
    NetGatewayReceiveConfig m_receiveConfig;
    // 公网监听等待 TLS 握手完成的最长毫秒数。
    uint32_t m_listenHandshakeMs;
    // 本地 IPC 监听实际使用的 TLS 握手期限，已在构造时解析继承值。
    uint32_t m_localHandshakeMs;
    // 主动管理连接建立 TLS 的最长毫秒数。
    uint32_t m_dialHandshakeMs;
    // 本地管理连接的启动预留数。
    uint32_t m_localPeers;
    // 启动前作用于实际本地收件箱和管理运输的配置回调。
    std::function<int32_t(NetSenderLocalInbox&, NetSenderLink&)> m_configureLocal;
    // 节点同步启动公网监听时交给 Libuv 监听宿主的配置回调。
    std::function<int32_t(void*)> m_configureListenHost;
    // 节点新建主动连接时交给该 Libuv 拨号宿主的配置回调。
    std::function<int32_t(void*)> m_configureDialHost;
    // 公网监听桥创建时取用的池模板，空指针表示使用进程默认配置。
    std::unique_ptr<NetWorkHostPools> m_listenHostPools;
    // 主动连接桥创建时取用的池模板，空指针表示使用进程默认配置。
    std::unique_ptr<NetWorkHostPools> m_dialHostPools;
    // 拥有本机IPC收件箱，停止接收回调后才能析构
    NetSenderLocalInbox m_inbox;
    // 本机IPC代次作用域转换器，借用本节点
    NetGatewayNodeListener m_localListener;
    // 本机服务登记及管理连接，先于收件箱销毁
    NetSenderLink m_local;
    // 公网原始代次进入共享路由表之前，在所属监听运输上检查编号域。
    NetGatewayNodeListener m_publicListener;
    // 公开TCP监听及被动NODE连接，不接受公共SERVICE首次注册
    NetLinkTransport m_transport;
    // 本节点已签证书中的唯一名称副本
    std::string m_name;
    // 内置信任根签发的节点公开证书副本
    std::string m_certificate;
    // 本节点独立私钥，析构前擦除，不包含CA私钥
    std::string m_privateKey;
    // 对其他节点公布的数值可达地址，不得为通配监听地址
    std::string m_advertise;
    // 最近序列化的本机服务快照，变更后重新生成
    std::string m_snapshot;
    // 本次节点启动的非零随机标识
    uint64_t m_boot;
    // 本机快照单调版本，溢出前停止生成
    uint64_t m_snapshotRevision;
    // 最近尝试刷新本机快照的单调毫秒，用于限制失败时的重试频率
    uint64_t m_snapshotAt;
    // 控制槽发生竞争后，下一轮从此物理代次或其后继开始；零表示从表首开始。
    uint64_t m_nextMeshPeer;
    // 最近分配的主动节点连接号，按作用域保持唯一
    uint64_t m_lastOutbound;
    // 本机服务或占用自上次尝试后发生变化，按合并间隔更新快照。
    bool m_meshDirty;
    // 上次编码未成功，正常刷新间隔到达后仍须重建正文。
    bool m_snapshotRetry;
    // 公开的非零TCP容量提示；真实接纳由运输层连接池决定
    uint32_t m_capacity;
    // 最近分配的逻辑路由号，当前节点生命周期内不复用
    uint64_t m_lastRoute;
    // 全部路由排队密文字节数，仅用于空闲快路径和资源统计，不用于接纳门槛
    uint64_t m_recordBytes;
    // 本轮预算用完时保存下一条待检查的路由号，零表示从头开始。
    uint64_t m_flushNext;
    // 遍历开始时的最大路由号；后来接纳的路由进入下一遍，不能推迟旧队首的重试。
    uint64_t m_flushLast;
    // 同一路由的第一方向已检查，下次只继续其另一方向。
    bool m_flushSecond;
    // 跨轮保留已检查方向最早的重试期限；零表示本次遍历结束后还有工作需要立即重试。
    uint64_t m_flushDeadline;
    // 本节点拥有ProcessWork接收器，shutdown负责收敛
    bool m_receiving;
    // 已禁止新接入并进入统一停止过程
    bool m_stopping;
    // 真实路由对象池，晚于路由索引与其转发队列销毁
    std::unique_ptr<NetObjectPool<NetGatewayNodeRoute>> m_routePool;
    // 节点全部方向的实际转发存储，必须比m_routes晚销毁
    std::unique_ptr<NetGatewayNodeRecordPool> m_recordPool;
    // 控制正文池比控制记录和所有peer晚销毁，不借用临时字符串
    std::unique_ptr<NetBufferPool> m_controlBodies;
    // 控制帧真实记录槽，不额外限制每个连接的排队数量
    std::unique_ptr<NetObjectPool<NetGatewayNodeControl>> m_controlRecords;
    // 带作用域的TCP、IPC和主动NODE连接状态表
    std::map<uint64_t, NetGatewayNodePeer> m_peers;
    // 节点路由号到固定服务实例的双向信用及队列状态
    std::map<uint64_t, NetObjectReference<NetGatewayNodeRoute>> m_routes;
    // 物理代次与逻辑通道号到本机路由的双向索引
    std::map<std::pair<uint64_t, uint64_t>, uint64_t> m_channels;
    // 独占主动NODE连接，终态后才删除
    std::unique_ptr<NetObjectPool<NetGatewayNodeConnection>> m_outboundPool;
    // 发现成员的实际记录池
    std::unique_ptr<NetObjectPool<NetGatewayNodeMember>> m_memberPool;
    // 独立配置的启动代次记录池，保存已认证旧启动的保留期限。
    std::unique_ptr<NetObjectPool<uint64_t>> m_retiredBootPool;
    // 成员和退役代次的最早检查时刻；续期或删除可让它提前，零表示没有可达期限。
    uint64_t m_memberExpiry;
    // 单执行者清理到期成员的候选查找键，构造时为最长规范 IPv6 文本预留空间。
    std::pair<std::string, uint32_t> m_expiryEndpoint;
    // (认证身份, boot) 到单调到期时间；不按运行寿命无界增长。
    std::map<std::pair<std::string, uint64_t>, NetObjectReference<uint64_t>> m_retiredBoots;
    // 候选地址的实际记录池
    std::unique_ptr<NetObjectPool<NetGatewayNodeCandidate>> m_candidatePool;
    // 主动节点连接的索引；引用保持到关闭回调结束
    std::map<uint64_t, NetObjectReference<NetGatewayNodeConnection>> m_outbound;
    // 节点名称到有界发现记录，未认证信息只作连接提示
    std::map<std::string, NetObjectReference<NetGatewayNodeMember>> m_members;
    // 数值地址和端口到候选退避状态，显式种子不随过期删除
    std::map<std::pair<std::string, uint32_t>, NetObjectReference<NetGatewayNodeCandidate>> m_candidates;
    // 拨号预算或连接池暂时用尽时保存待尝试的端点；端口为零表示从首项开始。
    std::pair<std::string, uint32_t> m_nextDialEndpoint;
    // 远端NODE代次和OPEN请求号到等待确认的路由
    std::map<std::pair<uint64_t, uint64_t>, uint64_t> m_pendingOpens;
    // 只在已接纳业务记录须先于逻辑关闭发送时登记
    std::set<uint64_t> m_closingRoutes;
    // 公开节点候选的异步原子存储，不含认证私钥
    NetGatewayDirectoryStore m_cache;
    // 已成功打开候选缓存，允许后续异步读写
    bool m_cacheEnabled;
    // 候选信息变化后尚待提交缓存
    bool m_cacheDirty;
    // 最近一次缓存快照提交失败，按重试间隔等待
    bool m_cacheFailed;
    // 已发生首次缓存提交尝试，允许该时刻本身为零。
    bool m_cacheAttempted;
    // 最近成功排队缓存的末项名；不与连接共享游标
    std::string m_cacheAfter;
    // 最近尝试提交缓存的单调毫秒，用于合并更新和失败退避
    uint64_t m_cacheQueued;
};

#include "NetGatewayNode.inl"