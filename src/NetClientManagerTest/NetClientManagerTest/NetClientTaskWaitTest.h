#pragma once
#include "../../NetClientManager/NetClientManager/NetClientGatewayTask.h"
#include "../../NetClientManager/NetClientManager/NetClientOpaqueGateway.h"
#include "../../NetClientManager/NetClientManager/NetClientOpaqueGatewayPeer.h"
#include "CSystem/CSystemAPI.h"

// 用例 18 的独占等待、TLS 参数与收尾观察。
struct ClientWaitObservation
{
    // 实际经过的网关初始化入口次数，用于取消前置边界判定
    uint32_t m_initializations;
    // 执行器实际收到的等待上限，毫秒
    uint32_t m_wait;
    // 正常推进的调用次数
    uint32_t m_polls;
    // 停止后收尾推进的调用次数
    uint32_t m_drains;
    // 睡眠回调调用次数
    uint32_t m_sleepCount;
    // 前两次睡眠回调实际收到的毫秒数
    uint32_t m_sleeps[2];
    // 本机实际收到的 TLS 握手期限，毫秒
    uint32_t m_localTls;
    // 远端实际收到的 TLS 握手期限，毫秒
    uint32_t m_remoteTls;
    // 远端实际收到的应用握手期限，毫秒
    uint32_t m_handshake;
    // 远端实际收到的应用能力位
    uint32_t m_capabilities;
    // 远端实际收到的请求数上限
    uint32_t m_requests;
    // 远端实际收到的文件块字节上限
    uint32_t m_chunk;
    // 观察场景已进入收尾，决定后续 poll 的结果
    bool m_stopping;
};

// 只在本线程观察启用时替代中继推进，其余调用转交生产实现。
class ClientWaitingRelay : public NetClientOpaqueGateway
{
public:

    /** 复制生产中继配置及其公共宿主模板借用
    @param [in] config 调用期间借用的配置，由生产基类构造函数复制
    @param [in] common 借用的公共宿主模板，存活期覆盖本测试对象
    */
    ClientWaitingRelay(const NetClientRelayConfig& config, const NetWorkHostPools* common);

    /** 观察启用时接受内存场景；否则返回生产初始化结果
    @param [in] seeds 调用期间借用的数值入口列表
    @param [in] cache 调用期间借用的缓存路径
    @return 观察启用时 NI_OK，否则为生产初始化结果
    */
    int32_t init(const std::vector<NetClientGatewayAddress>& seeds, const std::string& cache);

    /** 观察两轮正常推进和两轮收尾；未启用时调用生产实现
    @return 观察启用时各阶段仅首轮 true，否则为生产推进结果
    */
    bool poll();

    /** 观察启用时仅置停止位；否则执行生产收尾
    */
    void shutdown();
};

// 观察协议 2 实际收到的 TLS 与应用握手参数。
class ClientWaitingSession : public NetClientGateway
{
public:

    /** 按真实会话配置构造未连接对象
    @param [in] config 调用期间借用的配置，由生产基类构造函数复制
    @param [in] common 借用的公共宿主模板，存活期覆盖本测试对象
    */
    ClientWaitingSession(const NetClientSessionConfig& config, const NetWorkHostPools* common);

    /** 记录传入握手参数并返回 NI_TIMEOUT；未观察时转交真实初始化
    @param [in] local 调用期间借用的本机服务端 TLS 参数
    @param [in] remote 调用期间借用的远端会话参数
    @return 观察启用时 NI_TIMEOUT，否则为生产初始化结果
    */
    int32_t init(const NetInterfaceTlsOptions& local, const NetWorkClientOptions& remote);
};

// 同步记录无通知源和收尾分支请求的睡眠。
struct ClientWaitingSystem
{
public:

    /** 观察启用时保存最多两次毫秒数并计数，否则调用真实睡眠
    @param [in] delay 请求睡眠毫秒数，观察启用时不实际睡眠
    */
    static void sleepPrecise(uint32_t delay);
};

// 借用生产执行器，只替换用例 18 的等待结果。
class ClientWaitingExecution
{
public:

    /** 借用执行器到本包装对象销毁，不取得所有权
    @param [in] execution 借用至包装对象销毁的生产执行器
    */
    explicit ClientWaitingExecution(NetExecution& execution);

    /** 返回同一个生产执行器引用供执行作用域使用
    @return 同一个生产执行器引用供执行作用域使用
    */
    operator NetExecution&();

    /** 返回所借用执行器的真实状态
    @return 所借用执行器的真实状态
    */
    int32_t status() const;

    /** 转交真实执行器的唤醒请求
    */
    void wake();

    /** 转交真实执行器的单轮开始
    */
    void begin();

    /** 返回生产执行器对传入毫秒上限的裁剪结果
    @param [in] maximum 本次等待的最大毫秒数
    @return 生产执行器对传入毫秒上限的裁剪结果
    */
    uint32_t remainingWaitMs(uint32_t maximum) const;

    /** 记录等待上限并返回 NI_NEED_MORE；未启用观察时返回真实等待结果
    @param [in] maximum 本次等待的最大毫秒数
    @return 观察启用时 NI_NEED_MORE，否则为真实等待结果
    */
    int32_t wait(uint32_t maximum);
private:
    // 借用生产执行器，包装对象不延长其生命周期。
    NetExecution* m_execution;
};