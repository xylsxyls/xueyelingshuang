#pragma once
#include <stdint.h>

/** 用例88：重试策略的四种组合及普通发布等价性
    初始计数已满时，不等待容量的调用返回满载且不提交；等待容量的调用须等消费释放后仅提交一次
    4096次快速容量重试之后，每次至少经过1毫秒休眠，计数不回绕
    并发计数发布与消费同时执行，所有成功发布恰好消费一次；未打开对象不进入无限重试
    命名满载检查适用于Windows及移动共享计数后端；桌面POSIX运行本地并发与退避检查
*/
class SemaphoreRetryTests
{
public:
    /** 执行真实接口的容量释放、并发计数和计时边界检查
    @return 全部独立预期满足时返回true
    */
    static bool run();

#ifdef SEMAPHORE_TEST_INSTRUMENTATION
    /** 以用例89实际读取的实例策略核对首次容量重试的休眠次数、时长和饱和状态
    @param [in] attempts 实例的快速重试额度，预期为0
    @param [in] milliseconds 实例的休眠毫秒数，预期为2
    @return 是否立即且只休眠一次
    */
    static bool immediateCapacity(uint32_t attempts, uint32_t milliseconds);
#endif

private:
    /** 验证指定重试组合的命名满载行为
    @param [in] mode 0至3表示两个bool的组合，4表示普通发布
    @return 是否未重复提交且满载分类正确
    */
    static bool capacity(int32_t mode);
};