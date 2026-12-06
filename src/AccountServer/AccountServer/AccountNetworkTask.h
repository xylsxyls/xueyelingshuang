#pragma once
#include "AccountServerState.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"

struct AccountSessionObserver
{
    uint64_t m_endpoint;
    AccountServiceEffect m_identity;
};

struct AccountSessionEvent
{
    uint64_t m_target;
    // 事件和文件撤销均使用真实产品过滤，不能广播其他产品
    uint32_t m_product;
    bool m_revoke;
    std::vector<uint8_t> m_bytes;
};

// IPC/TLS/服务认证和回复均归该执行者；断线取消旧代次并重连。
class AccountNetworkTask : public CTask, private NetSenderServiceListener
{
  public:
    /** 配置和共享状态生命周期由宿主保证
    @param [in] configuration 配置
    @param [in] state 工作队列
    */
    AccountNetworkTask(const AccountServerConfiguration& configuration, AccountServerState& state);

    /** 网络收敛后销毁成员收件箱
    */
    ~AccountNetworkTask();

    /** 建立ProcessWork接收、认证服务并驱动有界收发
    */
    virtual void doTask();

    /** 仅通知停止，所属执行者回收
    */
    virtual void stopTask();

  private:
    /** 成功代次对主线程可见
    @param [in] endpoint 本轮服务号
    */
    virtual void onServiceReady(uint64_t endpoint);

    /** 复制拥有的正文并提交校验，不在协议回调执行密码/SQL
    @param [in] frame 借用帧
    @param [in] origin 可信根来源
    @return 消费或无副作用背压
    */
    virtual bool onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin);

    /** 使所有旧代次请求终止，后续重新认证
    @param [in] reason 断开原因
    */
    virtual void onServiceClosed(int32_t reason);

    /** 回调外处理有限入口任务的结果，只在当前网络执行者调用
    @param [in] request 已校验并拥有正文的帧
    @return 是否已处理；回复背压时保留邮箱首项
    */
    bool acceptFrame(const std::shared_ptr<AccountServerRequest>& request);

    /** 处理入口邮箱，旧代次丢弃，控制请求保持到达顺序
    */
    void drainFrames();

    /** 回调外撤销本次拥有的接收登记，回收完成前保持收件箱存活
    */
    void closeReceive();

    /** 当前执行者清除旧等待和队列
    */
    void abandon();

    /** 发送已完成结果及截止终态
    */
    void flush();

    /** 保存已提交身份观察并将旧会话通知排队，等待响应取消也须执行
    @param [in,out] request 数据库结果
    @return false表示事件背压；已处理观察者已移除，下次从未处理项继续，队列始终有界
    */
    bool prepareEffect(AccountServerRequest& request);

    /** 在固定事件预算内登记一个已提交代次的撤销，target非零时同时通知对应根
    @param [in] target 0只排文件scope撤销，正值另发账号事件
    @param [in] product 真实产品号
    @param [in] user 已验证UID，借用至返回
    @param [in] generation 已验证32位十六进制代次，借用至返回
    @return 是否入队；预算不足没有本次副作用
    */
    bool queueRevocation(uint64_t target, uint32_t product, const char* user, const char* generation);

    /** 推送短消息与撤销文件分组，队列满保留到下轮
    @return 是否可继续产生事件
    */
    bool flushEvents();

    /** 快速拒绝无法接纳的请求
    @param [in] request 原帧
    @param [in] status 传输结果
    @return 是否消费
    */
    bool reject(const NetInterfaceFrame& request, uint32_t status);

    /** 本地IPC TLS强随机桥接
    @param [in] context 忽略
    @param [out] output 强随机字节
    @param [in] size 长度
    @return 0或NI错误
    */
    static int32_t entropy(void* context, uint8_t* output, uint32_t size);

    /** 单调毫秒
    @return 当前截止基准
    */
    static uint64_t now();

  private:
    AccountServerConfiguration m_configuration;
    AccountServerState& m_state;
    NetSenderLocalInbox m_inbox;
    std::unique_ptr<NetSenderService> m_service;
    std::map<uint64_t, std::shared_ptr<AccountServerRequest>> m_jobs;
    bool m_registered;
    // 回调只标记，回调外再清理容器及网络代次，避免迭代器/借用失效。
    bool m_reconnect;
    // 入口邮箱取出后，背压期间由owner保留队首。
    std::shared_ptr<AccountServerRequest> m_frontFrame;
    uint64_t m_epoch;
    uint32_t m_pendingFrames;
    std::map<std::string, AccountSessionObserver> m_observers;
    std::deque<AccountSessionEvent> m_events;
};