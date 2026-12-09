#pragma once
#include "Config.h"
#include "SplitViewerServerRequest.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "Semaphore/SemaphoreAPI.h"
#include "NetSender/NetSenderAPI.h"
#include <deque>
#include <memory>

/** 唯一网络执行者；串行回调只投递CTask，业务检查及回传在回调之外。 */
class SplitViewerServerNetworkTask : public CTask, public NetSenderServiceListener
{
public:
    /** 保存不可变配置副本，不在构造中初始化线程。
    @param [in] config 已校验的启动配置
    */
    explicit SplitViewerServerNetworkTask(const Config& config);
    /** 初始化固定执行者，推进网络并按依赖回收；只在所属Task线程执行。 */
    void doTask() override;
    /** 只请求协作停止。 */
    void stopTask() override;
    /** 登记就绪通知；不在回调输出日志或执行业务。
    @param [in] endpoint 已认证服务端点
    */
    void onServiceReady(uint64_t endpoint);
    /** 复制借用输入并封装CTask；不解析/响应业务。
    @param [in] frame 借用帧
    @param [in] origin 可信根来源
    @return false为完全无副作用背压
    */
    bool onServiceFrame(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin);
    /** 只登记断代；实际回收在poll返回后。
    @param [in] reason 断线原因
    */
    void onServiceClosed(int32_t reason);
    // 主线程只读原子完成标记，完成后才回收网络ID。
    std::atomic<bool> m_done;
    // 退出结果，0成功，负数为现有NetInterface错误。
    std::atomic<int32_t> m_error;
private:
    /** 独占接收器，在回调开始前应用本服务的内存策略并登记收件箱。
    @param [out] registered 调用方退出时是否须注销回调
    @return 共享内存接收器是否就绪
    */
    bool startReceive(bool& registered);
    /** 为新代次的服务和代理应用容量后登记到本机网关。
    @param [in] pid 已发现的网关进程号
    @return 网关接口结果
    */
    int32_t connectService(int32_t pid);
    /** 回调外消费已完成业务，不等待任一未完成项。 */
    void consume();
    /** 回调外正常关闭当前服务，旧代完成不会发到新代。 */
    void disconnect();
    /** 回调外处理一项完成，背压时保留原项。
    @param [in,out] request 完成且仍属于当前代次的工作
    @return 已消费或失效返回true
    */
    bool deliver(SplitViewerServerRequest& request);
    // 全程不可变配置副本。
    Config m_config;
    // 幂等停止标志。
    std::atomic<bool> m_exit;
    // 复用本地等待后端；停止只通知一次，有限等待继续推进网络和停止标志。
    std::shared_ptr<Semaphore> m_wake;
    // 只在网络执行者访问的收件箱。
    NetSenderLocalInbox m_inbox;
    // 唯一持有本代服务及其公共内部代理。
    std::unique_ptr<NetSenderService> m_service;
    std::unique_ptr<NetSenderServiceProxy> m_proxy;
    // 固定业务执行ID，网络执行者停止生产后统一回收。
    std::vector<uint32_t> m_workers;
    // 与ID一一对应的强引用，初始化时取得，回调中不反复查询全局线程表
    std::vector<std::shared_ptr<CTaskThread> > m_executors;
    // 每个ID的未消费任务量，只由网络执行者修改。
    std::vector<uint32_t> m_loads;
    // 有界在途项；完成乱序消费，不被一个慢项挡住。
    std::deque<std::shared_ptr<SplitViewerServerRequest> > m_pending;
    // 本代服务身份，重建服务递增。
    uint64_t m_generation;
    // 累计未消费帧字节，仅网络执行者维护。
    size_t m_pendingBytes;
    // 回调只标记，回调外清理。
    bool m_closed;
    // 回调只写就绪端点，回调外输出诊断。
    uint64_t m_readyEndpoint;
};
