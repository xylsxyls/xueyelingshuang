#pragma once
#include "NetInterface/NetInterfaceAPI.h"
#include "NetSender/NetSenderAPI.h"
#include <atomic>
#include <memory>
#include <stdint.h>

// 协议 2 尾响应通过真实 TLS 和独占跨进程 IPC 排空的集成用例。
class NetClientSessionDrainTest
{
public:
    /** 启动自有客户端子进程；核对大响应完整到达后才观察唯一关闭
    @return 真实输出曾积压、正文正确且子进程正常退出时为 0，其余非零
    */
    static int run();

    /** 验证尾响应测试清理超时仍返回失败，且实际终止并回收自有子进程
    @return 子进程已回收、监视标识清零且重复清理安全时为 0，其余非零
    */
    static int cleanupContract();

    /** 隐藏客户端入口，只连接调用者给出的本轮父进程 PID，不取得业务租约
    @param [in] parent 本用例拥有的网关测试父进程 PID，须为正
    @return 完整响应先于唯一关闭时为 0，其余非零
    */
    static int childMain(uint32_t parent);
};

// 只替换上游会话；本机 NetSenderLocal、TLS、IPC 和全部网关状态机均使用真实实现。
class ClientDrainSession : public NetSession
{
public:
    // 借用生产网关的会话监听者，shutdown 后不再回调。
    NetSessionListener* m_listener;
    // beginRequest 返回的上游编号，与本机原号独立。
    uint64_t m_request;
    // 真实网关传入的产品，用于回调关联检查。
    uint32_t m_product;
    // 真实网关传入的业务类型，用于回调关联检查。
    uint32_t m_type;
    // 上游是否处于就绪；尾响应后立即撤销。
    bool m_ready;
    // 请求已交付本替身，下一次 poll 才回报，避免修改发送循环的当前迭代器。
    bool m_pending;
    // 是否已同轮交付响应和关闭，供父进程核对触发事实。
    bool m_delivered;

public:
    /** 创建未连接的上游观察，不启动 socket 或线程
    */
    ClientDrainSession();

    /** 登记真实网关监听者并交付确定的上游能力，不连接外部网络
    @param [in] address,port,tls 仅保持接口形状，不解析或使用
    @param [in] options 已由网关生成的握手参数，仅借用
    @param [in] listener 借用至 shutdown 的生产网关监听者
    @return NI_OK；已经完成尾响应后不接受重连
    */
    int32_t connect(const char* address, uint32_t port, const NetInterfaceTlsOptions& tls,
        const NetInterfaceHandshakeOptions& options, NetSessionListener* listener);

    /** 同一轮依次交付大响应与关闭，重现 EOF 前最后一条响应的上游顺序
    @return 未关闭时 true，交付尾响应后 false
    */
    bool poll();

    /** 查询本测试上游的真实观察状态
    @return 尾响应前为 true，关闭后为 false
    */
    bool ready() const;

    /** 返回本次唯一上游代次
    @return 1
    */
    uint64_t generation() const;

    /** 返回不启用文件、压缩或紧凑帧的能力
    @return 必需的多路请求能力位 1
    */
    uint32_t negotiatedCapabilities() const;

    /** 为真实网关请求映射提供独立上游编号
    @param [in] product,type 真实请求的关联字段
    @param [in] startedMs 原始入站单调时刻
    @param [in] timeoutMs 请求总期限，必须非零
    @param [out] id 成功写入上游编号
    @return 首次合法请求 NI_OK，到期 NI_TIMEOUT，状态不符 NI_INVALID_STATE
    */
    int32_t beginForwardedRequest(uint32_t product, uint32_t type, uint64_t startedMs, uint32_t timeoutMs, uint64_t& id);

    /** 核对真实 IPC 请求解出的业务体，并登记下一轮响应
    @param [in] id 上游编号
    @param [in] body,size 借用的业务正文与长度
    @return 内容及编号正确时 NI_OK，否则 NI_PROTOCOL_ERROR
    */
    int32_t sendRequest(uint64_t id, const uint8_t* body, uint32_t size);

    /** 接受清理时的请求取消；没有额外运输或待释放正文
    @param [in] id 原上游编号，仅保持接口形状
    @return NI_OK
    */
    int32_t cancel(uint64_t id);

    /** 拒绝本用例没有产生的文件或推送数据
    @param [in] frame 仅保持接口形状，不读取或保存
    @return NI_NOT_SUPPORTED
    */
    int32_t sendData(const NetInterfaceFrame& frame);

    /** 撤销上游状态；只在尚未关闭时交付一次失败
    @param [in] reason 真实网关提供的关闭原因
    */
    void close(int32_t reason);

    /** 结束借用，不在资源析构期产生额外业务回调
    */
    void shutdown();
};

// 自有客户端的真实 IPC 接收回调门，停止前由拥有者释放；不替换运输及字节内容。
class ClientDrainInbox : public NetSenderLocalInbox
{
public:
    /** 初始化正常接收状态
    */
    ClientDrainInbox();

    /** 等待测试拥有者释放接收门，再交付原始 IPC 消息
    @param [in] pid,buffer,length,type 原始 ProcessWork 回调参数，仅借用至返回
    */
    virtual void receive(int32_t pid, const char* buffer, int32_t length, MessageType type);

public:
    // 轮询线程发布暂停或释放；回调线程只读取，不依赖其他数据的隐式发布。
    std::atomic<bool> m_hold;
    // 回调线程发布确有消息到达暂停门；轮询线程只读取。
    std::atomic<bool> m_waiting;
};

// 客户端独占 IPC 接收器和真实 TLS 通道；除收件箱原子门外仅由轮询线程访问。
class ClientDrainReceiver : public NetSenderLocalListener
{
public:
    // 接收回调借用的收件箱，先于运输构造、晚于运输收尾。
    ClientDrainInbox m_inbox;
    // 真实本机 TLS 运输，不替换 send、poll、outputState 或 close。
    NetSenderLocal m_local;
    // TLS 完成后创建的真实应用握手。
    std::unique_ptr<NetInterfaceHandshake> m_handshake;
    // 本机运输代次，不以进程号替代。
    uint64_t m_peer;
    // 已完整验证的业务响应数。
    uint32_t m_responses;
    // 实际关闭回调次数。
    uint32_t m_closes;
    // 第一次关闭时已验证的响应数量，用于证明交付顺序。
    uint32_t m_responsesAtClose;
    // 最后一次实际关闭原因。
    int32_t m_reason;
    // 是否拥有 ProcessWork 接收回调，销毁前须收敛。
    bool m_receiving;
    // 应用握手是否已完成。
    bool m_ready;
    // 任何字节、编号或顺序错误，回调中只记录，不抛异常。
    bool m_bad;

public:
    /** 初始化未启动的真实接收端
    */
    ClientDrainReceiver();

    /** 先停真实运输，再等待自有 ProcessWork 回调结束
    */
    ~ClientDrainReceiver();

    /** 建立本进程独占接收器，再连接本次测试父进程
    @param [in] parent 本次拥有的父进程 PID
    */
    void start(uint32_t parent);

    /** TLS 就绪后生成真实 HELLO，随机数使用系统来源
    @param [in] peer 真实通道代次
    @param [in] pid 对端 PID，不用于授权
    */
    virtual void onLocalReady(uint64_t peer, int32_t pid);

    /** 验证应用握手及完整响应的每个字节，响应必须先于关闭
    @param [in] peer 来源通道代次
    @param [in] frame 真实 TLS 解密所得帧，只借用至返回
    @return true，所有观察结果保存在本对象
    */
    virtual bool onLocalFrame(uint64_t peer, const NetInterfaceFrame& frame);

    /** 记录唯一关闭及此前完整响应数量，不允许只收到终态就通过
    @param [in] peer 已关闭的真实通道代次
    @param [in] reason 真实 IPC 终态原因
    */
    virtual void onLocalClosed(uint64_t peer, int32_t reason);
};