#pragma once
#include "NetWork/NetWorkAPI.h"
#include "NetSender/NetSenderAPI.h"
#include <functional>

// 本进程独占的 IPC 接收器和本机端点参数。
struct NetClientLocalConfig
{
public:
    // ProcessWork 接收块大小、初始块及增长策略，按依赖约定支持 -1。
    NetSenderReceiverConfig m_receiver;
    // 本机监听启动时的连接预留数，至少 1。
    uint32_t m_reserve;
    // 启动前同步配置本机收件箱与运输，可独立设置两者的池、TLS、IPC 和轮询策略。
    std::function<int32_t(NetSenderLocalInbox&, NetSenderLocal&)> m_configure;

public:
    /** 初始化本机接收区和连接预留；接收区按需从 16 块增长至最多 512 块
    */
    NetClientLocalConfig();

    /** 登记回调后用本实例形状初始化共享接收器
    @return 成功取得接收器时返回 true
    */
    bool startReceiver() const;

    /** 检查共享存储形状和连接预留数
    @return 能接收完整本机包且扩容配置有效时返回 true
    */
    bool valid() const;
};

// 单个拨号位置的原生宿主桥模板。未启用时继承管理器提交的公共桥配置。
struct NetClientHostPoolOverride
{
public:
    // 启用后使用本位置的独立模板。
    bool m_enabled;
    // 按值持有桥的事件、连接、正文、队列及派发预算。
    NetWorkHostPools m_pools;

public:
    /** 初始化本位置的默认参数，依赖对象沿用各自默认构造
    */
    NetClientHostPoolOverride();
};

// 协议 3 的发现连接与透明 TCP 中继使用各自独立的资源。
struct NetClientRelayConfig
{
public:
    // 协议 3 的本机 IPC 资源。
    NetClientLocalConfig m_local;
    // 发现器的管理运输、缓存和重试策略。
    NetGatewayDiscoveryConfig m_discovery;
    // 只用于发现管理连接。
    NetClientHostPoolOverride m_discoveryHostPools;
    // 只用于透明业务中继。
    NetClientHostPoolOverride m_dialHostPools;
    // 仅在本实例的发现器发起探测时配置该次 Libuv 宿主。
    std::function<int32_t(void*)> m_configureDiscoveryHost;
    // 仅在本机业务连接发起 TCP 中继时配置该次 Libuv 宿主。
    std::function<int32_t(void*)> m_configureDialHost;
    // 每条业务中继的独立宿主事件、连接和输入池。
    NetHostPoolConfig m_host;
    // 每条业务中继的 TCP 建连、背压期限和控制/数据池。
    NetRelayPoolConfig m_transport;
    // 本机端点对象池。默认预热 2 项，最大约 8 MiB，也可显式设为 -1。
    LockFreeHashMapPoolConfig m_peers;
    // 发现连接 TLS 握手期限，毫秒；0 使用依赖默认。
    uint32_t m_discoveryTlsMs;
    // 一端关闭后另一端排空已接纳记录的毫秒期限，正数。
    uint32_t m_drainMs;

public:
    /** 初始化发现握手、关闭排空期限，并按端点槽大小设置默认池预算
    */
    NetClientRelayConfig();
};

// 协议 2 的独立本机、远端和请求记录资源。
struct NetClientSessionConfig
{
public:
    // 协议 2 的本机 IPC 资源。
    NetClientLocalConfig m_local;
    // 只用于协议 2 远端会话。
    NetClientHostPoolOverride m_dialHostPools;
    // 仅在本实例发起远端会话拨号时配置该次 Libuv 宿主。
    std::function<int32_t(void*)> m_configureDialHost;
    // 远端 TLS 直连运输的宿主、队列、连接池与轮询预算。
    NetDirectTransportConfig m_transport;
    // 首次拨号前同步配置远端会话心跳、请求池、保留预算及超时扫描。
    std::function<int32_t(NetSession&)> m_configureSession;
    // 远端暂未接纳的请求正文字节池。
    NetBufferPoolConfig m_bodies;
    // 本机已建立连接的记录池。
    LockFreeHashMapPoolConfig m_peers;
    // 在途请求记录池。
    LockFreeHashMapPoolConfig m_requests;
    // 文件会话记录池。
    LockFreeHashMapPoolConfig m_files;
    // 端点待撤销的产品和消息类型记录池。
    LockFreeHashMapPoolConfig m_cancels;
    // 端点已登记的产品号池。
    LockFreeHashMapPoolConfig m_products;
    // 待发送的文件取消记录池。
    LockFreeHashMapPoolConfig m_fileCancels;
    // 本机服务端 TLS 握手期限，毫秒。
    uint32_t m_localTlsMs;
    // 远端客户端 TLS 握手期限，毫秒。
    uint32_t m_remoteTlsMs;
    // 本机应用握手期限，毫秒。
    uint32_t m_localHandshakeMs;
    // 远端应用握手期限，毫秒。
    uint32_t m_remoteHandshakeMs;
    // 协议 2 对远端声明的功能位集合。
    uint32_t m_capabilities;
    // 本机端点可声明的功能位，位 0 必选、支持 1/2/4。0 继承远端已协商的本机支持位。
    uint32_t m_localCapabilities;
    // 协商的最大并发请求数。
    uint32_t m_requestsPerPeer;
    // 协商的文件块大小，字节。
    uint32_t m_chunkBytes;
    // 本机握手声明的请求能力上限，0 沿用上游协商结果。实际请求接纳仍由存储池决定。
    uint32_t m_localRequestsPerPeer;
    // 本机握手声明的文件块上限，1024 至 65536 字节；0 沿用上游协商结果。
    uint32_t m_localChunkBytes;
    // 两次远端连接尝试的最小毫秒间隔。
    uint32_t m_reconnectMs;
    // 上游断开后本机排空已接纳输出的期限，正毫秒；默认 5000。
    uint32_t m_drainMs;
    // 每轮最多提交的文件取消数。
    uint32_t m_cancelBudget;
    // 每轮最多尝试重发的未提交请求数。
    uint32_t m_requestBudget;

public:
    /** 初始化本位置的默认参数，依赖对象沿用各自默认构造
    */
    NetClientSessionConfig();

    /** 生成本机服务端的握手声明，随机数由建连者单独生成
    @param [in] capabilities,requests,chunk 上游已经协商的实际能力、请求能力及块字节数
    @return 受本机支持位和各项设置约束的握手声明
    */
    NetInterfaceHandshakeOptions localHandshake(uint32_t capabilities, uint32_t requests, uint32_t chunk) const;
};

// 管理器静止时可替换的启动配置；回调只借用实际对象到返回，返回 NI_OK 或负错误。
struct NetClientResourceConfig
{
public:
    // 协议 3 独有资源。
    NetClientRelayConfig m_relay;
    // 协议 2 独有资源。
    NetClientSessionConfig m_session;
    // 本进程 IPC 接收、发送、通知、线程与注册表参数。
    ProcessWorkConfig m_process;
    // 三个拨号位置未单独指定时采用的桥模板。
    NetWorkHostPools m_hostPools;
    // 发现持久化的文件后端、线程和异步任务池。
    NetWorkFilePools m_filePools;
    // 可选工作线程配置，设置时深复制；空使用线程管理器默认值。
    std::shared_ptr<const CTaskThreadConfig> m_executor;
    // Manager等待Guard本代初始化许可的总毫秒数，0至30000；0只检查一次，不限制收尾或覆盖排队。
    uint32_t m_leaseWaitMs;
    // 监督循环的检查间隔，毫秒。
    uint32_t m_pollMs;
    // 任务等待事件的最大毫秒数。
    uint32_t m_waitMs;
    // 无通知源时的最大轮询间隔，毫秒。
    uint32_t m_idleMs;
    // 收尾推进异步工作时等待的毫秒数。
    uint32_t m_shutdownMs;

public:
    /** 初始化本位置的默认参数，依赖对象沿用各自默认构造
    */
    NetClientResourceConfig();

    /** 核对期限、调度预算、接收区形状和底层运输配置
    @return 数值及运输、业务对象池模板有效时返回 true；原生桥在 configure 中预检
    */
    bool valid() const;

private:
    /** 检查公共文件组件的启动参数，文件后端安装时再按实际文件记录槽大小验证
    @param [in] file 发现持久化参数
    @return 线程、队列、通知、正文和记录池形状有效时返回 true
    */
    static bool validFilePools(const NetWorkFilePools& file);

    /** 核对进程 IPC 的线程、内存、通知及索引形状
    @param [in] ipc 本管理器申请的进程通信配置
    @return 各实际组件能接受其参数时返回 true
    */
    static bool validProcess(const ProcessWorkConfig& ipc);

    /** 按协议 2 的实际槽类型验证每个业务记录池
    @param [in] session 远端会话及本地映射的存储
    @return 正文和六个独立池的形状均有效时返回 true
    */
    static bool validSessionPools(const NetClientSessionConfig& session);
};

// 在一个同步建连操作期间借用其配置。发现器只在本次 poll 的内部同步启动单个运输。
class NetClientDialOperation
{
public:
    /** 保存当前线程外层操作，并关联本次建连回调
    @param [in] configure 仅在当前作用域借用，空回调使用宿主默认配置
    @param [in] pools 仅在同步建桥时借用，空指针使用已登记的进程模板
    */
    explicit NetClientDialOperation(const std::function<int32_t(void*)>& configure, const NetWorkHostPools* pools = nullptr);

    /** 恢复当前线程外层操作
    */
    ~NetClientDialOperation();

    /** 为当前线程正在启动的宿主应用一次配置，调用用户回调前先解除关联
    @param [in] host 仅在同步回调期间借用的 Libuv 宿主
    @return NI_OK 或配置回调的负错误
    */
    static int32_t apply(void* host);

    /** 应用本次配置后调用 Libuv 宿主，分别保存配置域和宿主域的同步结果
    @param [in] connect Libuv 宿主建连入口，同步调用一次
    @param [in] host,address,port 借用至入口返回的宿主、地址和端口
    @param [out] peer 成功写非零代次，失败清零
    @return 配置错误或宿主原始错误；未知异常为 NI_INVALID_STATE
    */
    static int32_t connectHost(int32_t (*connect)(void*, const char*, uint32_t, uint64_t*),
        void* host, const char* address, uint32_t port, uint64_t* peer);

    /** 查询本次同步拨号是否明确因临时网络故障失败
    @return 配置已成功且宿主报告已知网络暂时错误时 true；资源、参数、未知错误均 false
    */
    bool retryable() const;

    /** 核对同步建连成功时是否已取用显式指定的宿主回调和桥模板
    @param [in] status 运输建连的原始结果
    @return 原配置错误、运输错误、配置未取用错误或 NI_OK
    */
    int32_t result(int32_t status) const;

private:
    /** 禁止复制线程配置作用域，每次析构必须恰好恢复一次外层操作
    @param [in] other 不可复制的原作用域
    */
    NetClientDialOperation(const NetClientDialOperation& other) = delete;

    /** 禁止赋值线程配置作用域，不能转移其恢复责任
    @param [in] other 不可赋值的原作用域
    @return 不可调用
    */
    NetClientDialOperation& operator=(const NetClientDialOperation& other) = delete;

private:
    // 构造本操作时的线程配置，析构时原样恢复。
    NetClientDialOperation* m_previous;
    // 仅借用当前同步建连的回调；调用前清空以隔离重入。
    const std::function<int32_t(void*)>* m_configure;
    // 配置域结果，不能与宿主负错误按数值混用。
    int32_t m_configureStatus;
    // Libuv 宿主原始结果，仅 m_hostAttempted 为真时有效。
    int32_t m_hostStatus;
    // 本作用域是否实际调用过宿主入口。
    bool m_hostAttempted;
    // 桥构造在调用 Libuv 宿主入口之前取用一次模板。
    NetWorkHostPoolScope m_poolScope;
};