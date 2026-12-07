#pragma once
#include "SplitViewerCoreGatewayConfig.h"
#include "SplitViewerCoreGatewayState.h"

struct NetInterfaceClientCallbacks;
class SplitViewerCoreGatewayRuntime;

/** 单生命周期owner使用的无Qt网关门面；实际网络及线程由所选正式SDK/宿主拥有
*/
class SplitViewerCoreAPI SplitViewerCoreGatewayClient
{
public:
    /** 构造不创建接收器、网络或线程
    */
    SplitViewerCoreGatewayClient();

    /** 非GUI/非协议回调最终兜底；正常使用先close、poll到停止并uninit
    */
    ~SplitViewerCoreGatewayClient();

    /** 接纳准备和连接，实际ready只能由回调/快照确认
    @param [in] config 校验后复制，宿主context仍借用
    @param [in] callbacks 完整v1表，context活到uninit成功；回调线程遵循所选SDK
    @return NI_OK为接纳初始化，其他为未取得资源的明确失败
    */
    int32_t init(const SplitViewerCoreGatewayConfig& config, const NetInterfaceClientCallbacks& callbacks);

    /** 唯一owner有界推进；SDK一轮停止后不自动重新connect
    @return NI_READY仍需推进、NI_OK已停止或负数错误
    */
    int32_t poll();

    /** 预留原请求号和原总期限，不产生发送位置
    @param [in] operation 非零业务类型
    @param [in] timeoutMs 1至60000毫秒
    @param [out] request 失败清零
    @return 真实SDK接纳结果
    */
    int32_t begin(uint32_t operation, uint32_t timeoutMs, uint64_t& request);

    /** 复制接纳请求；不等待交付或业务响应
    @param [in] request 本实例预留编号
    @param [in] bytes 调用时借用，非空正文不能为空
    @param [in] size 正文字节数
    @return NI_OK仅表示已复制接纳，背压返回未接纳
    */
    int32_t post(uint64_t request, const uint8_t* bytes, uint32_t size);

    /** 请求取消，仍通过原号回调唯一终态
    @param [in] request 本实例请求号
    @return SDK取消结果
    */
    int32_t cancel(uint64_t request);

    /** 幂等请求关闭；之后持续poll，不在回调内销毁
    @param [in] reason 0正常关闭，其他为实际故障原因
    */
    void close(int32_t reason = 0);

    /** 停止后在创建模块释放，活跃时保留完整所有权
    @return 资源确实全部释放为true，否则保持可继续推进
    */
    bool uninit();

    /** 最终非GUI兜底，停止向业务交付回调并在配置总预算内收敛
    @return true为实际释放；false表示SDK违规，保留停用context并记录诊断，不能声称资源已释放
    */
    bool shutdown();

    /** 复制运输快照，不访问账户数据
    @return 当前状态
    */
    SplitViewerCoreGatewayState state() const;

private:
    // Account 的官方适配器绑定当前会话的真实连接，句柄不向业务接口公开。
    friend class SplitViewerCoreAccountSession;
    /** 禁止复制SDK所有权
    @param [in] other 不可复制的客户端
    */
    SplitViewerCoreGatewayClient(const SplitViewerCoreGatewayClient& other) = delete;

    /** 禁止赋值SDK所有权
    @param [in] other 不可复制的客户端
    @return 禁止调用
    */
    SplitViewerCoreGatewayClient& operator=(const SplitViewerCoreGatewayClient& other) = delete;

    // 独占本模块实现；公开接口不包含提供方宏或SDK句柄
    SplitViewerCoreGatewayRuntime* m_runtime;
};