#pragma once
#include "NetWorkTypes.h"
#include <NetPeer/NetPeerAPI.h>
#include "NetInterface/NetInterfaceAPI.h"
#include <CTaskThreadManager/CTaskThreadManagerAPI.h>
#include <atomic>

class NetWorkWorker;
struct NetWorkClientOpaque;

// 仅本库分配／释放；生产者只访问submission，不能访问Peer
struct NetWorkClientOpaque
{
public:
    // 生命周期owner持有共享执行者，全部通道和生产者收敛后才释放
    std::shared_ptr<NetWorkWorker> m_worker;
    // 首次连接前选择：true为并行send执行者，false为共享串行post执行者
    bool m_parallel;
    // 首次建连被拒且仍在清理时保留执行者；生命周期线程观察收敛后归还
    bool m_releaseFailedWorker;
    // 仅协议线程设置和读取，未接纳连接的清理不交付业务回调
    bool m_cleanupOnly;
    // 合并提交提示；配置原生事件宿主后直接唤醒等待，提示不承担数据同步
    std::atomic<bool> m_notified;
    // 从投递接纳至任务最后一条访问；拒绝提前释放
    std::atomic<bool> m_running;
    // 非零为协议线程独有的 TLS 地址，所有平台均保留完整指针宽度
    std::atomic<uintptr_t> m_owner;
    // 统一无锁有界接纳，生产者不访问协议执行者的链结和正文借用
    NetSenderSubmission m_submission;
    // 用户表只读，context由外部保留
    NetWorkClientCallbacks m_callbacks;
    // 只在创建／连接生命期owner或已移交的协议执行者访问
    NetPeerClientHandle m_peer;

public:
    /** 初始化静止上下文
    @param [in] callbacks 完整v1回调，context借用到释放
    */
    explicit NetWorkClientOpaque(const NetWorkClientCallbacks& callbacks);

    /** 在初始化回调之前绑定实际提交对象并登记内部唤醒函数
    @param [in] context 创建期间借用的客户端及原配置
    @param [in] session 当前客户端的实际会话
    @param [in] dispatch 新创建的实际派发器
    @return NI_OK 或配置错误
    */
    static int32_t configurePeer(void* context, NetClientSession& session, NetSenderDispatch& dispatch);

    /** 仅在任务、Peer及所有外部调用均已收敛后释放
    */
    ~NetWorkClientOpaque();

#ifdef __EMSCRIPTEN__
    /** owner回收边界等待一个调度间隔，不持提交锁、不执行业务回调
    @param [in] context 本实例，仅保留函数表形状
    */
    static void pause(void* context);
#endif

    /** 输入发布后合并通知协议执行者
    @param [in] context 本实例，全部外部调用退出前保持有效
    */
    static void wake(void* context);

    /** 生命周期owner检查客户端是否已退出，不停止其他客户端的线程
    @return 运行中或在协议执行者上调用返回 NI_INVALID_STATE。待回收工作者的释放错误原样返回，成功或无需回收时返回 NI_OK
    */
    int32_t reap();

    /** 判断调用者是否为本协议执行者
    @return 是否同一系统线程
    */
    bool onOwner() const;

    /** 读取当前执行线程的身份，只用于存活期间判断回调重入
    @return 当前线程局部对象的地址，仅在线程存活期间用于本进程内比较
    */
    static uintptr_t currentThreadId();

    /** 在协议执行者转交本代就绪回调
    @param [in] context 本实例
    @param [in] generation 本次非零会话代次
    @param [in] requests 协商的最大并行请求数
    @param [in] chunk 协商的最大数据块字节数
    */
    static void ready(void* context, uint64_t generation, uint32_t requests, uint32_t chunk);

    /** 在协议执行者转交已关联的业务结果
    @param [in] context 本实例
    @param [in] generation 结果所属代次
    @param [in] id 本代请求号
    @param [in] product 产品号
    @param [in] type 业务消息类型
    @param [in] status 业务结果码
    @param [in] bytes 回调期间借用的结果字节，可为空仅当size为0
    @param [in] size 结果字节数
    */
    static void result(void* context, uint64_t generation, uint64_t id, uint32_t product, uint32_t type, uint32_t status, const uint8_t* bytes, uint32_t size);

    /** 在协议执行者转交通道帧，保留上层背压语义
    @param [in] context 本实例
    @param [in] generation 帧所属代次
    @param [in] value 回调期间借用的帧及正文
    @return 用户帧回调结果；非0已消费，0未消费
    */
    static int32_t frame(void* context, uint64_t generation, const NetInterfaceFrame* value);

    /** 在协议执行者转交本代终态通知
    @param [in] context 本实例
    @param [in] generation 已关闭的代次
    @param [in] reason NI关闭原因
    @param [in] detail 下层诊断码，不作为业务结果码
    */
    static void closed(void* context, uint64_t generation, int32_t reason, int32_t detail);
};

// 仅在同步创建回调期间借用，创建完成前释放。
struct NetWorkClientPreparation
{
    // 生产者提交和工作线程唤醒的所属对象
    NetWorkClientOpaque& m_client;
    // 调用者提供的初始化回调和上下文
    const NetPeerConfig& m_config;
};