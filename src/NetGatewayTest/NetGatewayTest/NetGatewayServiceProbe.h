#pragma once
#include "NetSenderTestAccess.h"
#include "NetGatewayOneWayTest.h"
#include <set>

// 真实独立服务进程联调入口；固定service.1回显，不接受或导出任意CSR/身份秘密。
class NetGatewayServiceProbe : public NetSenderServiceGatewayListener, private NetSessionListener
{
public:
    // 此探针仅编入测试工程，允许一小时持续压力。
    static const uint32_t MaximumDurationMs = 3600000;
    /** 初始化本次固定回显服务
    */
    NetGatewayServiceProbe();

    /** 记录真实服务注册完成，输出测试宿主就绪标记
    */
    virtual void onGatewayServiceReady();

    /** 记录已建立的业务客户端，检查产品及角色归属
    @param [in] channel 网关分配的逻辑通道号
    @param [in] role 该通道经管理协议确认的角色
    @param [in] origin 本次调用期间借用的网关可信来源
    */
    virtual void onGatewayClientReady(uint64_t channel, uint32_t role, const NetInterfaceOrigin& origin);

    /** 检查业务TLS帧并回显或施加本用例的受控背压
    @param [in] channel 网关分配的逻辑通道号
    @param [in] role 该通道经管理协议确认的角色
    @param [in] frame 本次调用期间借用的完整帧，背压时由调用方保留
    @param [in] origin 本次调用期间借用的网关可信来源
    @return true已消费，false表示本次未消费并保持背压
    */
    virtual bool onGatewayClientFrame(uint64_t channel, uint32_t role, const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin);

    /** 清理本轮通道的人工背压记录并输出关闭标记
    @param [in] channel 网关分配的逻辑通道号
    @param [in] reason 本连接或服务的NI关闭原因
    */
    virtual void onGatewayClientClosed(uint64_t channel, int32_t reason);

    /** 记录服务注册连接终态，异常关闭使本用例失败
    @param [in] reason 本连接或服务的NI关闭原因
    */
    virtual void onGatewayServiceClosed(int32_t reason);

    /** 只在显式隔离测试模式启动，不构成产品业务服务
    @param [in] pid 拥有本机注册入口的网关PID
    @param [in] stopFile 测试宿主独占停止路径
    @param [in] duration 1至MaximumDurationMs毫秒，仅测试进程使用
    @param [in] product 本测试服务注册的产品号
    @param [in] internalTest 是否验证两轮内部依赖会话
    @return 0正常，非零失败
    */
    static int run(int32_t pid, const std::string& stopFile, uint32_t duration, uint32_t product = 1, bool internalTest = false);

    /** 无网络核对正常停止必须有一次真实终态，异常、重复和业务失败均不能通过
    */
    static void observerContract();

private:
    /** 汇总业务阶段固定结果与服务终态，不允许清理把业务失败改为成功
    @param [in] businessResult 清理开始前固定的业务阶段结果，0表示已完成
    @return 0通过，1失败
    */
    int finalResult(int businessResult) const;

    /** 检查本轮内部业务请求完成后是否收到了唯一合法关闭
    @return 完成、代次及唯一终态均有效且没有失败标志时返回true
    */
    bool internalClosed() const;

    /** 记录实际会话就绪及本用例的握手约束
    @param [in] generation 当前会话代次，用于核对陈旧回调不会进入新会话
    @param [in] maxRequests 已协商的最大在途请求数
    @param [in] maxChunk 已协商的最大文件分块字节数
    */
    virtual void onSessionReady(uint64_t generation, uint32_t maxRequests, uint32_t maxChunk);

    /** 核对本轮请求号、业务状态和实际返回正文
    @param [in] generation 当前会话代次，用于核对陈旧回调不会进入新会话
    @param [in] requestId 本轮实际请求号，必须与已提交请求匹配
    @param [in] product 协议产品号，按本用例独立预期核对
    @param [in] type 业务消息类型，按本用例独立预期核对
    @param [in] status RPC终态状态，不等同于底层发送返回值
    @param [in] bytes 回调或同步调用期间借用的正文；不保存裸指针
    @param [in] size 正文字节数，不能用C字符串长度代替
    */
    virtual void onSessionResult(uint64_t generation, uint64_t requestId, uint32_t product, uint32_t type,
        uint32_t status, const uint8_t* bytes, uint32_t size);

    /** 核对本用例的非请求帧，异常输入记录为失败
    @param [in] generation 当前会话代次，用于核对陈旧回调不会进入新会话
    @param [in] frame 本次调用期间借用的完整帧，背压时由调用方保留
    @return true已消费；测试失败另行记录
    */
    virtual bool onSessionFrame(uint64_t generation, const NetInterfaceFrame& frame);

    /** 记录本轮会话终态，供外层推进及结果断言使用
    @param [in] generation 当前会话代次，用于核对陈旧回调不会进入新会话
    @param [in] reason 本连接或服务的NI关闭原因
    @param [in] detail 底层诊断码，不替代NI关闭原因
    */
    virtual void onSessionClosed(uint64_t generation, int32_t reason, int32_t detail);

    /** 推进两轮独立内部业务TLS，验证同一服务管理连接不会被出站关闭破坏
    */
    void pollInternal();

    // 本用例服务接入对象，生命周期覆盖服务回调与协议推进
    NetSenderServiceGateway* m_service;
    // 仅由环境变量显式启用的单向解密校验器；不产生逐条回显
    NetGatewayOneWayTest m_oneWay;
    // 性能模式只在停止时输出汇总，避免逐条日志改变被测链路吞吐
    bool m_echoSummary;
    // 本服务成功提交的RPC回显条数，含预热，失败及背压不计入
    uint64_t m_echoCount;
    // 成功回显的实际正文总字节数，含预热，不含RPC或TLS封装
    uint64_t m_echoBytes;
    // 本轮内部依赖的独占出站管理适配，晚于会话销毁
    std::unique_ptr<NetSenderServiceOutgoingTransport> m_transport;
    // 本轮内部业务TLS的独占通道，借用m_transport
    std::unique_ptr<NetGatewayClientChannel> m_channel;
    // 本轮内部依赖请求会话，先于通道和运输释放
    std::unique_ptr<NetSession> m_session;
    // 本用例拥有的独立预期正文，用于逐字节核对传输结果
    std::vector<uint8_t> m_payload;
    // 人为拒收的逻辑通道集合，关闭时移除并记录原因
    std::set<uint64_t> m_stalled;
    // 本轮实际分配的请求号，回包必须精确匹配
    uint64_t m_request;
    // 当前内部会话在就绪回调中确认的代次，每轮回收后清零
    uint64_t m_sessionGeneration;
    // 本轮内部会话实际关闭通知数，必须恰好一次
    uint32_t m_sessionCloses;
    // 本用例固定的服务产品号，不从回包中反推期望值
    uint32_t m_product;
    // 已完成内部依赖往返轮数，本测试目标为2轮
    uint32_t m_round;
    // 是否启用真实内部服务出站往返验证
    bool m_internalTest;
    // 当前内部业务TLS及能力握手已就绪
    bool m_sessionReady;
    // 已向实际接入层提交的发送观察状态，不能视作远端收到
    bool m_sent;
    // 本用例工作已完成，拥有者仍须收敛运输或回收任务
    bool m_done;
    // 本用例观察到的实际就绪状态，不代替业务响应成功
    bool m_ready;
    // 本服务注册连接实际收到的终态次数和首次原因。
    uint32_t m_serviceCloses;
    // 首次关闭回调报告的 NI 状态。
    int32_t m_closeReason;
    // 本用例首次失败后保留的错误标志，后续成功不能清除
    bool m_failed;
};