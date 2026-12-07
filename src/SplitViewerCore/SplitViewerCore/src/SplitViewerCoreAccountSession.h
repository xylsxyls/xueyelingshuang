#pragma once
#include "SplitViewerCoreAccountConfig.h"
#include "SplitViewerCoreAccountState.h"
#include "SplitViewerCoreAccountEvent.h"
#include "SplitViewerCoreGatewayClient.h"
#include "SplitViewerCoreAccountSdk.h"
#include <chrono>
#include "LockFreeQueue/LockFreeQueueAPI.h"
#include <atomic>
#include <memory>

/** Account/NetSender的单执行者适配；不生成题目、不校验答案、不发放VIP。 */
class SplitViewerCoreAccountSession
{
public:
    /** 保存配置，不在构造中连接。
    @param [in] config 已校验的配置
    */
    explicit SplitViewerCoreAccountSession(const SplitViewerCoreAccountConfig& config);
    /** 回调外销毁SDK实例，调用前宿主已停止poll。 */
    ~SplitViewerCoreAccountSession();
    /** 创建既有SDK句柄，不代表网络ready。
    @return 资源是否初始化成功
    */
    bool init();
    /** 推进网络，再在回调外应用Account响应。 */
    void poll();
    /** 单请求接纳；只把已接入动作转换为Account参数。
    @param [in] command 输入，调用时借用
    @return true仅表示已接纳，不代表业务成功
    */
    bool submit(const SplitViewerCoreAccountCommand& command);

    /** 仅请求停止，之后由原owner继续poll，禁止回调销毁
    */
    void close();

    /** 查询原执行者是否完成运输及客户端的收尾
    @return 已完成释放为true
    */
    bool stopped() const;
    // 无秘密的显示快照，由拥有者复制后再跨线程交付。
    SplitViewerCoreAccountState m_state;
private:
    /** 网络ready只封装有限事件。
    @param [in] context 本实例
    @param [in] generation 连接代次
    @param [in] requests 协商请求量
    @param [in] chunk 协商块大小
    */
    static void ready(void* context, uint64_t generation, uint32_t requests, uint32_t chunk);
    /** 请求结果回调，只复制借用字节，不操作Account。
    @param [in] context 本实例
    @param [in] generation 连接代次
    @param [in] request 请求号
    @param [in] product 服务产品
    @param [in] operation 命令
    @param [in] status 传输终态
    @param [in] bytes 借用数据
    @param [in] size 字节数
    */
    static void result(void* context, uint64_t generation, uint64_t request, uint32_t product,
        uint32_t operation, uint32_t status, const uint8_t* bytes, uint32_t size);
    /** 会话通知回调，只复制本项目事件。
    @param [in] context 本实例
    @param [in] generation 来源代次
    @param [in] frame 借用帧
    @return 是否接纳副本
    */
    static int32_t frame(void* context, uint64_t generation, const NetInterfaceFrame* frame);
    /** 关闭回调只登记事件。
    @param [in] context 本实例
    @param [in] generation 来源代次
    @param [in] reason 关闭原因
    @param [in] detail 底层诊断
    */
    static void closed(void* context, uint64_t generation, int32_t reason, int32_t detail);
    /** 有界复制回调参数，失败只标记收敛。
    @param [in] kind 事件类别
    @param [in] generation 来源代次
    @param [in] request 请求号
    @param [in] product 产品
    @param [in] operation 命令
    @param [in] status 传输状态
    @param [in] bytes 借用数据
    @param [in] size 字节数
    @return 是否接纳
    */
    bool capture(uint32_t kind, uint64_t generation, uint64_t request, uint32_t product,
        uint32_t operation, uint32_t status, const uint8_t* bytes, uint32_t size);
    /** 使用当前会话的回调表启动一次有界网关准备。
    @return 运输初始化成功
    */
    bool initNetwork();

    /** poll返回后按原顺序结算事件。 */
    void consume();
    /** 应用匹配的业务结果。
    @param [in] event 本模块拥有的响应
    */
    void complete(const SplitViewerCoreAccountEvent& event);
    /** 从Account复制身份，不凭本地账号/旧令牌构造合法身份。 */
    void copyIdentity();
    /** 从Account脱敏响应读取订单展示字段。 */
    void copyOrder();
    /** 在post之前登记原号与命令，早到网络回调仍只入邮箱
    @param [in] context 本Session
    @param [in] request 非零原号
    @param [in] operation 已开始的命令
    @return 登记成功NI_OK，否则拒绝提交
    */
    static int32_t prepared(void* context, uint64_t request, uint32_t operation);
    /** 常规命令统一调用Account::request，由Account负责预留/组包/post。
    @param [in] operation Account命令
    @param [in] parameters 同源protobuf参数
    @param [in] action 用户动作，内部刷新为NONE
    @return 是否接纳
    */
    bool begin(uint32_t operation, const std::vector<uint8_t>& parameters, SplitViewerCoreAccountAction action);
    /** 交付不含正文的编号、类型、状态及耗时
    @param [in] transport 本号传输或本地终态
    @param [in] result Account结果或本地取消/提交错误
    */
    void observe(uint32_t transport, int32_t result);
    /** 仅在明确退出、换账户或撤权时清除订单和题目。 */
    void clearOrder();
    /** 判断不依赖旧token的新登录，撤权时由Account保留其实际响应
    @param [in] operation 原命令
    @return 属于独立认证入口为true
    */
    static bool startsSession(uint32_t operation);
    /** 清除本次在途登记，不清Account持有的凭据。 */
    void clearRequest();
    /** 失联交Account清证据，并清除旧订单显示。 */
    void invalidate();
    /** 获取单调毫秒。 */
    static uint64_t now();
    // 不可变宿主配置。
    SplitViewerCoreAccountConfig m_config;
    // SDK拥有的句柄，只在所属执行者使用/销毁。
    SplitViewerCoreGatewayClient m_network;
    // 适配器借用网关的客户端，生命周期覆盖所有在途请求。
    std::unique_ptr<AccountNetSenderAdapter<NetSender, NetSenderClient> > m_sender;
    // 仅所属执行者读写；在解除提交绑定后回收网关。
    Account m_account;
    // MPSC邮箱；回调只复制一次正文，唯一Account执行者负责消费。
    LockFreeQueue<std::shared_ptr<SplitViewerCoreAccountEvent> > m_events;
    // 精确接纳预约，包含已发布和正在发布项，不依赖队列近似size。
    std::atomic<uint32_t> m_eventCount;
    // 不可重试控制通知丢失时才关闭；普通帧压力交SDK重试。
    std::atomic<bool> m_overflow;
    // owner已经请求停止，不再应用旧业务结果
    bool m_closing;
    // 只有原执行者完成账号解绑、销毁客户端和提供方收尾后才报告停止。
    bool m_released;
    // 首次握手前的可恢复故障冷却截止，零表示没有安排下一轮准备。
    uint64_t m_prepareAgainAt;
    // 已成功取得过身份，供重连使用SDK保留令牌验证，不自行恢复合法状态。
    bool m_hadIdentity;
    // 只对应一个在途请求及所属代次。
    uint64_t m_generation;
    uint64_t m_request;
    uint32_t m_operation;
    SplitViewerCoreAccountAction m_action;
    // 原提交起点，持续到唯一业务终态，用于每接口端到端延迟
    uint64_t m_startedMs;
    // 必要的内部后续查询，0无后续，不存密码。
    uint32_t m_followUp;
    // 固定的下一次状态查询及最近身份观察时刻
    uint64_t m_refreshAt;
    uint64_t m_observedAt;
    // 服务端订单标识；同一次不明结果重试复用同一幂等键。
    std::string m_order;
    std::string m_questionId;
    std::string m_orderKey;
};