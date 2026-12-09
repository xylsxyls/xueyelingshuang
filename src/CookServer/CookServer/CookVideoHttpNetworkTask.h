#pragma once
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include <atomic>
#include <string>

class CookVideoHttpAuthority;

/** 子进程主线程与唯一HTTP网络Task的启动和停止结果 */
struct CookVideoHttpRuntime
{
    // 主线程只请求停止，不跨线程操作socket
    std::atomic<bool> m_stop;
    // server及磁盘Task全部收敛后发布
    std::atomic<bool> m_done;
    // 真实监听成功后的端口
    std::atomic<uint32_t> m_port;
    // 实际启动/运行失败
    std::atomic<bool> m_failed;
    // Written by the network task before publishing m_done; read only after m_done.
    std::string m_startError;
    // 只有主线程创建和回收
    uint32_t m_threadId;
    bool m_posted;
    // 启动前借入，直到stop收敛全部网络和磁盘Task后才能销毁
    CookVideoHttpAuthority* m_authority;

public:
    /** 初始化为未启动 */
    CookVideoHttpRuntime();

    /** 主线程收敛网络Task及其磁盘工作后回收执行者 */
    ~CookVideoHttpRuntime();

    /** 创建网络执行者并投递，端口通过m_port发布
    @param [in] directory 能力目录
    @param [in] authority 当前请求权威核验器，可空；空时媒体签发/新请求不可用
    @return 是否成功提交
    */
    bool start(const std::string& directory, CookVideoHttpAuthority* authority = nullptr);

    /** 主线程请求并等待实际结束，不从网络执行者调用 */
    void stop();
};

/** CTaskThreadManager管理的HTTP网络所有者；回调只复制，磁盘按块投有限Task */
class CookVideoHttpNetworkTask : public CTask
{
public:
    /** 宿主保持runtime存活至实际done
    @param [in] runtime 主线程的生命周期信号
    @param [in] directory 已批准的能力目录
    */
    CookVideoHttpNetworkTask(CookVideoHttpRuntime& runtime, const std::string& directory);

    /** 独占启动、poll、发送和关闭HTTP */
    virtual void doTask();

    /** 只请求停止 */
    virtual void stopTask();

private:
    // 借用到done，不能在网络Task中Uninit自己
    CookVideoHttpRuntime& m_runtime;
    std::string m_directory;
    std::atomic<bool> m_exit;
};
