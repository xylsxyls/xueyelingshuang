#pragma once
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "NetGatewayLocalServer.h"
#include "NetGatewayNodeConfig.h"
#include <atomic>
#include <string>

// 服务端网关启动配置，先完整校验再交给唯一网络任务
struct NetGatewayConfiguration
{
public:
    // 本次初始化的配置值，任务拥有自己的副本。
    NetServerResourceConfig m_resources;
    // 显式资源配置只作用于本任务的宿主桥；未显式配置的管理器沿用 NetWork 进程默认。
    bool m_useHostPools;
    // 数值地址、端口及连接容量
    std::string m_address;
    // 监听TCP端口；配置为0时请求系统分配，任务状态为0表示尚未监听
    uint32_t m_port;
    // 传给监听宿主的物理连接预留数量提示
    uint32_t m_peers;
    // 已读取的PEM，不写入日志
    std::string m_certificate;
    // 本机服务身份，各产品独立秘密；空表示不启用IPC接入
    std::vector<NetGatewayServiceCredential> m_services;
    // 3为透明管理网关，2为显式旧链路验证模式
    uint32_t m_protocol;
    // 与节点证书匹配的网关身份名称
    std::string m_nodeName;
    // 对其他节点公布的可达数值IP，不使用本地通配监听地址
    std::string m_advertise;
    // 本节点身份与目录缓存的持久化目录
    std::string m_identityDirectory;
    // 启动发现种子，容量预检和本代任务读取同一组经规范化的端点。
    NetGatewaySeeds m_seeds;
    // 最后复制私钥，前面任一成员分配失败时不会留下未擦除的 PEM 副本。
    std::string m_privateKey;

public:
    /** 默认监听 0.0.0.0:5203，使用协议 3；协议 2 须显式选择
    */
    NetGatewayConfiguration();

    /** 擦除本对象持有的 PEM 私钥和服务凭据副本
    */
    ~NetGatewayConfiguration();

    /** 构造协议 2 的 TLS 选项，证书和私钥仅在配置对象存活且未修改时有效
    @return 服务端选项，熵源使用系统安全随机数
    */
    NetInterfaceTlsOptions serverTls() const;

    /** 复制本代已验证的资源配置，不借用管理器或调用者的结构
    @param [in] resources 本代各资源的启动配置
    */
    explicit NetGatewayConfiguration(const NetServerResourceConfig& resources);
};

// 在一次同步的网关 listen/connect 调用中把配置交给实际的 Libuv 宿主。
// 运输逐层借用本对象的地址缓冲；其他调用即使目标 IP 相同也拥有独立的输入。
class NetGatewayHostOperation
{
public:
    /** 在所属线程借用回调，复制本次同步启动使用的地址
    @param [in] address 数值地址，可空；只在构造期间复制
    @param [in] configure 实例配置回调，可为空；引用须活到本作用域退出
    @param [in] pools 本次 NetWork 桥使用的模板，可空以选用进程默认；借用至析构
    */
    NetGatewayHostOperation(const char* address, const std::function<int32_t(void*)>& configure, const NetWorkHostPools* pools = nullptr);

    /** 恢复当前线程进入本次操作前的配置上下文
    */
    ~NetGatewayHostOperation();

    /** 取得本次同步启动专用的地址缓冲
    @return 本对象拥有的零结尾地址，借用至析构；向下传递该指针标识本次调用
    */
    const char* address() const;

    /** 检查成功的同步启动是否应用了指定配置
    @param [in] status 本次运输启动返回的状态
    @return 运输状态；成功却遗漏指定配置时返回 NI_INVALID_STATE
    */
    int32_t result(int32_t status) const;

    /** 在匹配当前操作的实际宿主上执行一次配置
    @param [in] host 本次监听或拨号创建的宿主，回调仅在调用期间借用
    @param [in] address 运输传下来的地址指针，用于识别本次启动
    @return 无匹配操作或配置成功时为 NI_OK；失败时为负错误
    */
    static int32_t configure(void* host, const char* address);

private:
    /** 禁止复制当前线程的同步配置作用域
    @param [in] other 已存在的作用域
    */
    NetGatewayHostOperation(const NetGatewayHostOperation& other) = delete;

    /** 禁止转移当前线程的恢复责任
    @param [in] other 已存在的作用域
    @return 不可调用
    */
    NetGatewayHostOperation& operator=(const NetGatewayHostOperation& other) = delete;

private:
    // 本次启动拥有的独立地址，其缓冲指针同时标识该次调用。
    std::string m_address;
    // 可空的实例配置回调，借用至本次调用退出。
    const std::function<int32_t(void*)>* m_configure;
    // 当前线程上前一层尚未结束的启动操作，可空。
    NetGatewayHostOperation* m_previous;
    // 是否已进入本次配置回调；进入前置位，以隔离嵌套操作。
    bool m_applied;
    // 为当前同步构造的单个宿主桥选择资源模板。
    NetWorkHostPoolScope m_poolScope;
};

// 外部只读取原子状态或发停止请求，网络归一个CTask执行者。
class NetGatewayTask : public CTask
{
public:
    /** 复制配置，不在构造启动网络
    @param [in] configuration 服务器配置
    */
    explicit NetGatewayTask(const NetGatewayConfiguration& configuration);

    /** 在线程中构造、驱动、销毁网关
    */
    virtual void doTask();

    /** 撤回可用端口并唤醒执行者；重复停止保留运行错误
    */
    virtual void stopTask();

    /** 观察本代当前可服务的监听端口
    @return 运行中为 1 至 65535，准备中、已请求停止、失败或收尾时为 0
    */
    uint32_t port() const;

    /** 查询资源回收完成
    @return 是否完成
    */
    bool done() const;

    /** 失败码
    @return 0正常，负数错误
    */
    int32_t error() const;

private:
    /** 在首次监听成功后发布端口，驱动所选协议，退出循环前撤回就绪
    @param [in,out] runtime 当前线程拥有的协议实例，poll 失败或抛异常即停止服务
    @param [in] status 启动结果，只有 NI_OK 可以发布端口
    @param [in] port 启动成功时已绑定的实际端口
    */
    template<class Runtime>
    void runListener(Runtime& runtime, int32_t status, uint32_t port);

    /** 等待下一次执行唤醒，无事件宿主时按当前轮剩余期限休眠
    @return NI_OK 或负错误码
    */
    int32_t waitForWork();

private:
    // 超出有效端口范围，表示本代仍可从准备阶段进入监听。
    static const int32_t kStarting = 65536;
    // 先于任务内所有连接创建，停止唤醒者退出后最后回收
    NetExecution m_execution;
    // 任务独占的完整启动配置副本，运行中只读
    NetGatewayConfiguration m_configuration;
    // kStarting 为准备中，有效端口为可服务，0 为正常停止，负数为已记录的错误。
    std::atomic<int32_t> m_state;
    // 网络线程结束协议收尾；生命周期拥有者仍负责等待线程退出。
    std::atomic<bool> m_done;
};

#include "NetGatewayTask.inl"