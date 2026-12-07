#pragma once
#include "CookVideoOptimization.h"
#include "FFmpegCpp/FFmpegCppAPI.h"

/** 单个视频的有限编码Task；停止由原子标志在解码帧之间协作完成 */
class CookVideoOptimizationTask : public CTask
{
public:
    /** 持有本次处理记录
    @param [in] entry 只属于本次源版本的任务记录
    */
    explicit CookVideoOptimizationTask(const std::shared_ptr<CookVideoOptimizationEntry>& entry);
    /** 执行本条视频并安排下一条 */
    virtual void doTask();
    /** 仅请求取消，不访问编码器或等待 */
    virtual void stopTask();
    /** 编码进度回调，兼作有界取消点
    @param [in] progress 编码库提供的实际进度
    @param [in] context 当前Task，仅在DoTask期间借用
    @return 是否继续
    */
    static bool report(const FFmpegCppProgress& progress, void* context);

public:
    // 只作为协作取消标志，不能重置复用
    std::atomic<bool> m_exit;
    // 在所有库回调退出前持有记录
    std::shared_ptr<CookVideoOptimizationEntry> m_entry;
};

/** 独立扫描执行者，扫描之间通过持久通知等待，不占业务线程 */
class CookVideoOptimizationScanTask : public CTask
{
public:
    /** 初始化未取消的扫描 */
    CookVideoOptimizationScanTask();
    /** 定期发现已有视频与新版本，关闭可立即唤醒 */
    virtual void doTask();
    /** 请求停止并唤醒扫描间等待 */
    virtual void stopTask();

private:
    // 由生命周期负责人通知
    std::atomic<bool> m_exit;
};