#pragma once
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "Semaphore/SemaphoreAPI.h"
#include <atomic>
#include <deque>
#include <map>
#include <memory>
#include "CookStateOwner.h"
#include <string>
#include <vector>

class CookApiService;
class CookVideoOptimizationTask;

/** 一份源文件与本次编码配置对应的处理结果，字段受Manager锁保护 */
struct CookVideoOptimizationEntry
{
public:
    // 完整服务端源路径及修改标识，不向客户端返回
    std::string m_source;
    std::string m_key;
    uint64_t m_bytes;
    uint64_t m_stamp;
    // 队列、执行、成功或失败；成功之前不提供输出文件
    std::string m_state;
    std::string m_message;
    std::string m_output;
    std::string m_contentKey;
    uint64_t m_outputBytes;
    int32_t m_progress;
    int64_t m_retryAt;

public:
    /** 初始化尚未排队的记录 */
    CookVideoOptimizationEntry();
};

/** 单进程有界视频处理队列；原片不修改，MySQL记录状态，成功文件原子发布 */
class CookVideoOptimization
{
public:
    /** 显式启动时首次访问
    @return 本进程的视频队列
    */
    static CookVideoOptimization& instance();
    /** 创建独立扫描与编码执行者
    @param [in] api 借用已初始化业务对象，必须活到stop完成
    @return 启动成功，配置禁用时同样返回true
    */
    bool start(CookApiService* api);
    /** 取消扫描和编码，回收任务后释放借用；不删除原片和成功文件 */
    void stop();
    /** 获取或排队；只做元数据和有界内存操作，不等待转码和SQL
    @param [in] source 已经业务授权的完整UTF8源文件
    @param [in] urgent 用户正在等待，排至下一项
    @return 当前一致快照，output仅ready可用
    */
    CookVideoOptimizationEntry request(const std::string& source, bool urgent);
    /** 扫描Task入口，返回当前已知视频；数据库及目录访问在Task内
    @param [in] exit 扫描取消标志
    */
    void scan(const std::atomic<bool>& exit);
    /** 执行一个完整的有限转码任务
    @param [in] task 本次排队项及任务取消标志
    */
    void execute(CookVideoOptimizationTask& task);
    /** 更新编码进度，无磁盘和数据库访问
    @param [in] entry 对应任务
    @param [in] percent 0至99的进度
    */
    void progress(const std::shared_ptr<CookVideoOptimizationEntry>& entry, int32_t percent);

public:
    // 任务与生命周期负责人共享的停止标志和持久通知
    std::atomic<bool> m_stopping;
    Semaphore m_wake;

private:
    /** 构造安全默认值，不启动资源 */
    CookVideoOptimization();
    /** 兜底停止本实例任务 */
    ~CookVideoOptimization();
    /** 禁止复制共享队列
    @param [in] other 原实例
    */
    CookVideoOptimization(const CookVideoOptimization& other);
    /** 禁止赋值共享队列
    @param [in] other 原实例
    @return 不可调用
    */
    CookVideoOptimization& operator=(const CookVideoOptimization& other);
    /** 将稳定状态保存到MySQL，锁内仅复制记录
    @param [in] entry 本次处理项
    @param [in] state 非空时保存即将提交的状态
    @return 存储成功
    */
    bool persist(const std::shared_ptr<CookVideoOptimizationEntry>& entry, const std::string& state = "");
    /** 写入单个任务终态并持久化
    @param [in] entry 本次处理项
    @param [in] state 终态
    @param [in] message 不含客户端能力地址的说明
    */
    void finish(const std::shared_ptr<CookVideoOptimizationEntry>& entry, const std::string& state,
        const std::string& message, int64_t retryAt);
    /** 从有界队列投递一条有限Task，内部拒绝停止后的新提交 */
    void dispatch();
    // 仅保护关联表与队列，锁内禁止编码、等待或SQL
    CookTaskOwner m_owner;
    std::map<std::string, std::shared_ptr<CookVideoOptimizationEntry>> m_entries;
    std::deque<std::shared_ptr<CookVideoOptimizationEntry>> m_queue;
    // 从start至stop固定；后台执行者只能借用
    CookApiService* m_api;
    std::string m_profile;
    std::string m_root;
    std::string m_directory;
    // 扫描专用游标，按页遍历，避免大目录长时间持有业务锁
    std::string m_scanCursor;
    uint32_t m_scanThread;
    uint32_t m_workerThread;
    // 防止并发请求重复派发同一个源版本
    bool m_active;
};
