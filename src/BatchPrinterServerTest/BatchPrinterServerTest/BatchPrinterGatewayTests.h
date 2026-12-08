#pragma once
#include <stdint.h>
#include <vector>

/** 新网关接入的独立预期，账号服务未交付时只验证运输和失败状态
*/
class BatchPrinterGatewayTests
{
public:
    /** 验证回调邮箱副本、FIFO和预算归还，失败交统一Test报告
    */
    static void queueBoundary();

    /** 八个宿主并发启停账号并验证全部任务线程归还。 */
    static void concurrentLifecycle();

    /** 四个CTask有限生产，console负责人最终回收全部自有ID
    */
    static void producers();

    /** 经公开C接口验证新配置拒绝和桌面提供方边界
    */
    static void configuration();

    /** 真实隔离产品通道，不启动AccountServer，不把连接成功当认证
    @param [in] gatewayPid 自有NetGatewayTestClient的正PID
    */
    static void transport(int32_t gatewayPid);

private:
    /** 回收本用例的线程，瞬时拒绝有界重试，不把未回收ID清零
    @param [in,out] threads 本用例线程ID，成功回收后置0
    @param [in] drain true排空，false协作取消
    @return 所有ID均回收时为true；失败保留ID和任务拥有的上下文
    */
    static bool finishProducers(std::vector<uint32_t>& threads, bool drain);
};