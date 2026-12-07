#pragma once
#include <csignal>

/** 服务外层生命周期；信号只提出停止，实际回收由main协调。 */
class SplitViewerServerRuntime
{
public:
    /** 解析启动、运行及等待所属网络Task自然收尾。
    @param [in] argc 原始参数数量
    @param [in] argv 原始参数
    @return 进程退出码
    */
    static int run(int argc, char** argv);
private:
    /** 异步信号入口，只写sig_atomic_t。
    @param [in] value 信号编号，仅作通知
    */
    static void signal(int value);
    // 进程级信号状态，属于运行时而非可修改配置；回调不分配/加锁。
    static volatile std::sig_atomic_t s_signal;
};