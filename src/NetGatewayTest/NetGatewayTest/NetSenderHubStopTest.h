#pragma once
#include "ProcessWork/ProcessWorkAPI.h"
#include <atomic>
#include <stdint.h>
#include <thread>
/** 真实线程注册表暂满期间的接收器停止及下一代恢复
    */
class NetSenderHubStopTest
{
public:
    /** 分别在独立子进程中验证管理与外管恢复
    失败抛出测试异常，交给正式用例调度器记录
    */
    static void run();

    /** 使用实际线程管理器和IPC接收器触发停止失败后重试
    @param [in] external 恢复后切换为宿主拥有接收器
    @param [in] partialStart 是否验证自管启动部分完成时的延后回滚
    @return 接纳、资源归属及停止结果均匹配为0
    */
    static int child(bool external, bool partialStart);
};

// 子进程独占的实际登记器竞争门，拥有所有参与线程
class NetHubStopGate
{
public:
    /** 初始化未启动的同步门
    */
    NetHubStopGate();

    /** 所有退出路径先放行并回收线程，再清除引用本同步门的配置
    */
    ~NetHubStopGate();

    /** 使用实际池增长观察回调占住四个登记操作记录
    @return 四条并发创建均到达同步门返回true，超时返回false
    */
    bool start();

    /** 放行已启动的线程并回收所创建的空工作线程，可重复调用
    */
    void release();

public:
    // 仅启动竞争场景时阻塞观察回调
    std::atomic<bool> m_armed;
    // 所有退出路径均发布放行
    std::atomic<bool> m_open;
    // 已进入真实登记池观察回调的数量
    std::atomic<unsigned> m_entered;
private:
    // 本测试创建并拥有的四个调用线程
    std::thread m_threads[4];
    // 上述线程创建的管理器工作线程编号，join后读取
    uint32_t m_ids[4];
};
// 宿主在托管收件箱开始工作前登记的独立接收者。
class NetHubPostWitness : public ProcessReceiveCallback
{
public:
    /** 初始化收件计数
    */
    NetHubPostWitness();

    /** 核对宿主发送线程递交的单字节消息
    @param [in] pid 实际来源进程号
    @param [in] bytes,size 仅借用至返回的消息正文及字节数
    @param [in] type 实际消息类型；错误内容或重复交付记为失败
    */
    virtual void receive(int32_t pid, const char* bytes, int32_t size, MessageType type);
public:
    // 匹配数；错误报文使计数超过1。
    std::atomic<unsigned> m_seen;
};