#pragma once
#include "BatchPrinterServerWorkTask.h"

/** 进程拥有的固定业务线程组；网络回调仅通过post复制、预留并提交
*/
class BatchPrinterServerDispatcher
{
public:
    /** 复制启动配置并创建共享邮箱，worker由init显式启动
    */
    explicit BatchPrinterServerDispatcher(const BatchPrinterServerConfig& config);
    /** 在main正常阶段创建有限worker，部分失败可由finish回收
    @return 配置和全部执行者均可用返回true
    */
    bool init();
    /** 回调唯一接入：不解析业务，false表示没有接纳任何副作用
    */
    bool post(const NetInterfaceFrame& frame, const NetInterfaceOrigin& origin,
              BatchPrinterServerDisposition disposition = BatchPrinterServerForward);
    /** 网络生产者退出后在外层main等待有限Task，禁止网络回调内调用
    */
    void finish();
    /** 网络执行者借用邮箱；dispatcher覆盖其生命周期
    */
    std::shared_ptr<BatchPrinterServerState> state() const;
    /** 只供统一调度和Test观测已拥有的worker，不创建额外线程
    */
    uint32_t workerId(uint32_t index) const;

private:
    // 初始化时复制的启动参数，任务运行中不读取GUI可变配置
    BatchPrinterServerConfig m_config;
    // 任务共享状态；工作者只发布完成，预算与索引由网络执行者维护。
    std::shared_ptr<BatchPrinterServerState> m_state;
    // 本调度器拥有的有限worker线程ID，网络生产者停止后逐个回收
    std::vector<uint32_t> m_workers;
    // 与ID同序的稳定引用，回调热路径不重复查询全局注册表。
    std::vector<std::shared_ptr<CTaskThread>> m_executors;
};