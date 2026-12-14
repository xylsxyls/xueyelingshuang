#pragma once
#include "Semaphore.h"

/** 先允许配置保存回调，再指定下一次复制要抛出的异常
*/
class SemaphoreCopyPolicy
{
public:
    /** 借用故障选择器，选择器须比所有副本活得久
    @param [in] failure 0正常，1至4依次模拟分配、参数、系统及其他异常
    */
    explicit SemaphoreCopyPolicy(const int32_t& failure);

    /** 仅在库复制策略时触发配置好的故障
    @param [in] other 待复制的策略
    */
    SemaphoreCopyPolicy(const SemaphoreCopyPolicy& other);

    /** 仅检查复制路径，不额外申请记录
    @param [in] context 增长上下文
    @return 0表示不扩容
    */
    size_t operator()(const SemaphoreGrowContext& context) const;

private:
    // 调用方持有，只在单线程配置阶段改变。
    const int32_t* m_failure;
};

/** 检查配置回调副本跨DLL及静态边界存活和异常反馈
@return 退出码
*/
int32_t SemaphorePolicyTests();