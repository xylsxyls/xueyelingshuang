#pragma once
#include <cstdint>
#include <string>

// 只在测试翻译单元替换 Windows 启动系统调用，真实子进程与原句柄仍由实际启动器管理
class NetTestProcessStartTest
{
public:
    /** 验证作业绑定及恢复失败后的进程所有权和终止重试
    @param [in] executable 当前测试可执行文件绝对路径
    @param [in] output 本次独占的自检目录
    @return 六个真实挂起进程场景全部通过时 true；其他平台未执行本 Windows 用例
    */
    static bool run(const std::string& executable, const std::string& output);

    /** 记录独立观察句柄并按场景拒绝作业绑定
    @param [in] job 新建测试作业
    @param [in] process 本次创建的原进程句柄
    @return Windows BOOL 语义，非零表示绑定成功
    */
    static int32_t assign(void* job, void* process);

    /** 在已绑定作业的路径模拟恢复主线程失败
    @param [in] thread 本次创建的主线程句柄，不保存
    @return Windows ResumeThread 语义，本测试返回 UINT32_MAX
    */
    static uint32_t resume(void* thread);

    /** 首次请求可失败，后续使用原句柄执行真实终止
    @param [in] process 当前拥有的原进程句柄
    @param [in] code 终止码
    @return Windows BOOL 语义，非零表示请求已受理，仍须观察退出
    */
    static int32_t terminate(void* process, uint32_t code);

private:
    // true 表示作业绑定成功后测试恢复失败，否则直接测试绑定失败
    static bool m_resumeFailure;
    // 只使下一次终止请求失败，不影响独立观察及最终兜底回收
    static bool m_terminateFailure;
    // 本场景实际进入终止边界的次数，用于确认析构重试而非观察器代为回收
    static uint32_t m_terminateCalls;
    // 本场景独立复制的观察/兜底句柄，绝不按 PID 重开
    static void* m_observation;
};