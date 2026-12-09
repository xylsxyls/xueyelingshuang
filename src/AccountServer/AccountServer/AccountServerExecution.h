#pragma once
#include "NetInterface/NetInterfaceAPI.h"
#include "Semaphore/SemaphoreAPI.h"
#include <atomic>

/** 账号服务的本地事件等待宿主；只做唤醒，不创建线程或网络连接
    由NetExecution持有，所有IPC和数据库生产者结束后才释放
*/
class AccountServerExecution
{
public:
    /** 在线程启动前安装完整事件表；不得与其他执行者创建或配置并发
    @return NI_OK或配置错误
    */
    static int32_t configure();

private:
    /** 初始化空通知和事件代次，不创建业务线程
    */
    AccountServerExecution();

    /** 创建一个独立等待上下文
    @param [out] instance 成功交付所有权，失败为空
    @return 0或NI错误
    */
    static int32_t create(void** instance);

    /** 保存本线程宿主绑定，退出执行作用域时恢复
    @param [in] instance 当前借用上下文或空
    @return 先前借用上下文
    */
    static void* exchange(void* instance);

    /** 在检查业务队列之前取得事件代次
    @param [in] instance 有效等待上下文
    @return 当前通知代次
    */
    static uint64_t begin(void* instance);

    /** 只在检查工作期间没有新事件时等待；通知早到也能消费
    @param [in] instance 有效等待上下文
    @param [in] observed begin取得的代次
    @param [in] timeoutMs 协议及业务共同限定的最长毫秒数
    @return 0或NI错误，超时只要求重新检查工作
    */
    static int32_t wait(void* instance, uint64_t observed, uint32_t timeoutMs);

    /** 在工作发布后推进代次并合并通知；允许多生产者
    @param [in] instance 有效等待上下文，必须存活到本次调用返回
    */
    static void wake(void* instance);

    /** 记录首个本地通知故障，保留系统原码供启动排障
    @param [in] phase 失败的通知操作
    @param [in] result 当前操作返回的完整状态
    */
    void reportFailure(const char* phase, const SemaphoreResult& result);

    /** 全部借用者退出后释放上下文
    @param [in] instance 待释放上下文或空
    @return 0
    */
    static int32_t destroy(void* instance);

private:
    // 计数通知保存早到唤醒，不依赖事件登记时机。
    Semaphore m_wake;
    // 业务发布和等待之间的观察代次，64位无符号自然回绕。
    std::atomic<uint64_t> m_generation;
    // 至多一项待发布或已发布提示；消费者取得许可后清除。
    std::atomic<bool> m_notified;
    // 系统通知失败保留为可观察故障，不伪装成普通超时。
    std::atomic<bool> m_failed;
};