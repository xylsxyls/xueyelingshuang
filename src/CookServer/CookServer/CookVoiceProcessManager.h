#pragma once
#include "ProcessWork/ProcessWorkAPI.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include <atomic>
#include "LockFreeHashMap/LockFreeHashMapAPI.h"
#include "CookStateOwner.h"
#include <map>
#include <memory>
#include <string>
#include <vector>

class NetSenderIpcChannel;

/** 单次IPC请求的完成信号；正文只在done发布前写入 */
struct CookVoiceProcessPending
{
    /** 初始尚未完成 */
    CookVoiceProcessPending();
    // 仅接受匹配请求号及本次子进程的结果
    std::atomic<bool> m_done;
    Semaphore m_changed;
    // 原API的JSON，永远不包含音频二进制
    std::string m_result;
};

/** HTTP子进程中一个控制请求的取消和固定期限 */
struct CookVoiceProcessJob
{
    // 多个执行者只能通过此原子标志请求取消
    std::shared_ptr<std::atomic<bool>> m_cancelled;
    // 单调毫秒截止时间，不随轮询延长
    uint64_t m_deadline;

public:
    /** 初始没有取消对象或期限 */
    CookVoiceProcessJob();
};

/** Cook专有的ProcessWork控制通道：只传文字、状态和HTTP能力地址，不传媒体字节 */
class CookVoiceProcessManager : public ProcessReceiveCallback
{
public:
    /** 显式启动阶段首次访问的单例
    @return 本进程的控制通道
    */
    static CookVoiceProcessManager& instance();

    /** 父进程登记回复Task；ProcessWork接收器仍由网关宿主或兼容HTTP宿主管理
    @param [in] childPid 已创建并就绪的实际HTTP子进程
    @param [in] channel 本次启动的强随机通道标识
    @return 是否完成注册
    */
    bool startParent(int32_t childPid, const std::string& channel);

    /** 子进程启动控制Task组及独立接收器
    @param [in] parentPid 实际父进程
    @param [in] channel 本次启动标识
    @return 是否就绪
    */
    bool startChild(int32_t parentPid, const std::string& channel);

    /** 兼容HTTP宿主显式创建一次接收器，网关模式不得重复调用
    @return 接收器是否成功创建
    */
    bool startReceive();

    /** 父进程是否应把语音任务交HTTP进程
    @return 已启用的父进程通道
    */
    bool remote() const;

    /** 工作Task发送一次控制请求并等待独立回复Task，不在网络回调调用
    @param [in] uri 四个语音控制路由之一
    @param [in] body 原JSON，禁止音频二进制
    @param [in] cancelled 调用者取消，可空
    @return 原业务JSON或明确失败
    */
    std::string request(const std::string& uri, const std::string& body,
        const std::shared_ptr<std::atomic<bool>>& cancelled, const std::string& grant = "");

    /** 仅复制回调参数并投递有限CTask
    @param [in] sendPid IPC来源，仅与固定对端匹配
    @param [in] buffer 借用至返回
    @param [in] length 字节数
    @param [in] type 只接纳JSON_MESSAGE
    */
    virtual void receive(int32_t sendPid, const char* buffer, int32_t length, MessageType type);

    /** 有限逻辑Task解析控制消息，子进程只调度、父进程只发布匹配结果
    @param [in] bytes 独占副本
    */
    void incoming(const std::string& bytes);

    /** 有限工作Task在HTTP进程内合成、准备或查询语音
    @param [in] id 不复用的请求号
    @param [in] uri 白名单路由
    @param [in] body 原请求JSON
    @param [in] cancelled 本任务取消
    */
    void execute(const std::string& id, const std::string& uri, const std::string& body,
        const std::shared_ptr<std::atomic<bool>>& cancelled, const std::string& grant = "");

    /** 专用发送Task执行有界IPC发送
    @param [in] bytes 已编码的元数据回应
    */
    void sendReply(const std::string& bytes);

    /** 子进程主循环只检查任务期限，不做TTS */
    void poll();

    /** 停止回调生产者后回收所有Task；不销毁别人拥有的ProcessWork
    @param [in] ownsReceive 是否由本宿主创建接收器
    */
    void shutdown(bool ownsReceive);

    /** Task析构归还接纳预算，即使排队项未执行
    @param [in] reply 是否发送队列
    @param [in] bytes 归还的正文长度
    */
    void release(bool reply, size_t bytes);

private:
    /** 只初始化状态，不创建线程 */
    CookVoiceProcessManager();

    /** 程序退出前宿主必须已shutdown */
    ~CookVoiceProcessManager();

    /** 初始化固定执行者并登记回调
    @param [in] parent 是否父进程
    @param [in] peerPid 固定对端
    @param [in] channel 强随机标识
    @return 是否就绪
    */
    bool start(bool parent, int32_t peerPid, const std::string& channel);

    /** 在截止时间内提交一次语音控制消息。容量背压时保留同一生产通道。 */
    bool sendControl(const std::string& bytes, uint64_t deadline, const std::atomic<bool>* cancelled);
    CookTaskOwner m_senderOwner;
    std::unique_ptr<NetSenderIpcChannel> m_sender;

    /** 入有界发送Task队列，逻辑线程不等待共享区
    @param [in] id 请求号
    @param [in] result 原业务JSON
    */
    void reply(const std::string& id, const std::string& result);

    // 启动后到所有Task收敛前保持不变
    bool m_parent;
    int32_t m_peerPid;
    std::string m_channel;
    // 接纳/停止用原子；字节及数量均有上限
    std::atomic<bool> m_enabled;
    std::atomic<bool> m_stopping;
    std::atomic<uint32_t> m_incomingCount;
    std::atomic<size_t> m_incomingBytes;
    std::atomic<uint32_t> m_replyCount;
    std::atomic<size_t> m_replyBytes;
    // 请求按标识关联，接纳数量独立计数
    std::atomic<uint32_t> m_pendingCount;
    uint64_t m_nextSweep;
    LockFreeHashMap<std::string, std::shared_ptr<CookVoiceProcessPending>> m_pending;
    LockFreeHashMap<std::string, CookVoiceProcessJob> m_jobs;
    // 取消可能先于跨线程发送的请求到达，有限期墓碑阻止迟到任务复活
    LockFreeHashMap<std::string, uint64_t> m_cancelledBefore;
    // 单一逻辑执行者和独立回复发送者
    uint32_t m_logicThread;
    uint32_t m_replyThread;
    // 子进程控制工作组，数量由Voice.ControlThreads配置，不占HTTP磁盘线程
    std::vector<uint32_t> m_workers;
    size_t m_nextWorker;
    std::atomic<uint64_t> m_nextId;
};
