#pragma once
#include "SplitViewerServerDispatchTask.h"

/** 服务Task边界及并行隔离的可重复验证，不代替Account库自身测试。 */
class SplitViewerServerTestCases
{
public:
    /** 执行指定单项；返回前回收全部自产线程。
    @param [in] id 稳定编号1至10
    @return 独立断言全部满足返回true
    */
    static bool run(uint32_t id);
private:
    /** 创建带合法信封的本项目测试请求。
    @param [in] type 消息号
    @param [in] parent 外部请求应为0
    @return 独占原始字节的请求副本
    */
    static std::shared_ptr<SplitViewerServerRequest> request(uint32_t type, uint64_t parent = 0);
    /** 阻塞一个执行者时，另一个执行者应按真实产品调度策略完成Task。 */
    static bool independent();
};