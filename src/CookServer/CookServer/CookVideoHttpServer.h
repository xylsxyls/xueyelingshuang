#pragma once
#include "CookVideoHttpProtocol.h"
#include "LibuvTcp/LibuvTcpAPI.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include <memory>

#include <deque>

/** 网络和磁盘之间每连接最多一个32KiB工作块，无整视频内存副本 */
struct CookVideoHttpQueue
{
    /** 创建停止标记 */
    CookVideoHttpQueue();

    std::atomic<bool> m_stop;
    std::atomic<uint32_t> m_active;
    std::string m_directory;
    std::string m_root;
    // 启动前设置的只借用核验器，宿主保持至所有磁盘工作结束
    CookVideoHttpAuthority* m_authority;
};

/** 磁盘工作者由CTaskThreadManager调度，不在TCP回调中做文件I/O */
class CookVideoHttpWorker : public CTask
{
public:
    /** 借用队列直至DoTask实际完成 */
    CookVideoHttpWorker(CookVideoHttpQueue& queue, const std::shared_ptr<CookVideoHttpStream>& stream);
    /** 读取授权描述或一个文件块 */
    virtual void doTask();
    /** 通知所有工作者结束 */
    virtual void stopTask();
private:
    CookVideoHttpQueue& m_queue;
    // 一个有限块的借用文件及输出，结果发布后才交流回网络
    std::shared_ptr<CookVideoHttpStream> m_stream;
    // 只通知当前块取消
    std::atomic<bool> m_exit;
};

/** HTTP网络回调的独占参数副本，不包含文件或业务处理 */
struct CookVideoHttpEvent
{
    // 0连接、1正文、2写完成、3关闭
    int32_t m_kind;
    // 连接身份
    uint64_t m_peer;
    // 输入超限时不复制正文
    bool m_invalid;
    // 底层关闭原因，仅复制，交网络执行者记录
    int32_t m_reason;
    // 借用到回调返回的输入已复制到此处
    std::string m_data;
};

/** 子进程主线程轮询的HTTP服务，仅接受一个请求后关闭连接 */
class CookVideoHttpServer : public LibuvChannelListener
{
public:
    /** 初始化独立TCP执行者，不启动线程
    @param [in] authority 宿主当前权威核验器，借用至析构完成；空时受保护新请求503
    */
    explicit CookVideoHttpServer(CookVideoHttpAuthority* authority = nullptr);
    /** 等待磁盘任务真实结束后释放队列 */
    ~CookVideoHttpServer();
    /** 启动监听及有界磁盘池 */
    bool start(const std::string& directory, std::string& error);
    /** 推进TCP及有界完成队列，回收超时连接 */
    void poll();
    /** 返回实际监听端口 */
    uint32_t port() const;
    /** 回调副本队列是否发生不可恢复的接纳失败 */
    bool failed() const;
    /** 新连接记录有界请求头 */
    virtual void onConnected(uint64_t peer);
    /** 只积累有限请求头，完成后暂停接收 */
    virtual void onData(uint64_t peer, const uint8_t* data, uint32_t size);
    /** 写完成后才请求下一个磁盘块，天然背压 */
    virtual void onWritable(uint64_t peer);
    /** 取消未完成文件工作 */
    virtual void onClosed(uint64_t peer, int32_t reason);
private:
    /** 回调只创建事件并复制必要输入，最多256项
    @param [in] kind 事件类型
    @param [in] peer 连接号
    @param [in] data 可空正文
    @param [in] size 正文长度
    */
    void event(int32_t kind, uint64_t peer, const uint8_t* data = nullptr, uint32_t size = 0, int32_t reason = 0);
    /** 回调外执行协议状态转换
    @param [in] event 已拥有的输入
    */
    void acceptEvent(const CookVideoHttpEvent& event);
    /** 调度当前连接的唯一磁盘任务 */
    void enqueue(const std::shared_ptr<CookVideoHttpStream>& stream);
    LibuvChannel m_channel;
    CookVideoHttpQueue m_queue;
    // One disk task per stream. Only the network thread edits these lists.
    std::vector<std::shared_ptr<CookVideoHttpStream>> m_pendingDisk;
    std::deque<std::shared_ptr<CookVideoHttpStream>> m_retryWrites;
    std::map<uint64_t, std::shared_ptr<CookVideoHttpStream>> m_streams;
    std::vector<uint32_t> m_threads;
    // 只有网络执行者处理这些事件，不在回调内解析或关闭磁盘句柄
    std::deque<CookVideoHttpEvent> m_events;
    size_t m_eventBytes;
    size_t m_nextWorker;
    bool m_failed;
};
