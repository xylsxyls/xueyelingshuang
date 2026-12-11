#pragma once
#include <stddef.h>
#include <stdint.h>
#include <vector>

struct SplitViewerServerRequest;

/** 本服务请求调度的纯辅助，不实现账户业务。 */
class SplitViewerServerDispatchHelper
{
public:
    /** 核对同一真实根请求，取消不能只按局部数字ID匹配
    @param [in] first 原请求及可信来源
    @param [in] second 当前取消或请求及可信来源
    @return 代次/产品/命令/原号及完整来源一致为true
    */
    static bool sameRequest(const SplitViewerServerRequest& first, const SplitViewerServerRequest& second);
    /** 取得固定单调时钟毫秒。 */
    static uint64_t now();
    /** 选择待完成量最少的固定执行者，同量保留索引顺序。
    @param [in] loads 每个执行者包含执行中/完成未消费的量，不能为空
    @return 选中索引；空输入返回0，调用方须先拒绝
    */
    static size_t selectWorker(const std::vector<uint32_t>& loads);
    /** 在后台退出阶段回收所属线程，登记未移除前保留ID。
    @param [in,out] id 本实例创建的线程ID，实际回收后置0
    @param [in] retryMs 临时失败重试间隔，必须大于0
    */
    static void retire(uint32_t& id, uint32_t retryMs);
    /** 判断本轮已接入Account的公开命令。
    @param [in] type 公共命令编号
    @return 已接入返回true，不盲转其他命令
    */
    static bool supported(uint32_t type);
};