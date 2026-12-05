#pragma once
#include "CTaskThread.h"
#include "CTaskAdmission.h"

/** 管理器私有注册状态，首次配置成功后一次性发布，运行期间不移动
*/
class CTaskManagerState
{
public:
    /** 构造未配置的注册状态，暂不分配注册表节点池
    */
    CTaskManagerState();

    /** 静止期停止全部线程
    */
    ~CTaskManagerState();

    /** 静止期配置注册表和默认工作线程
    @param [in] config 初始化参数
    @return 配置结果
    */
    CTaskThreadResult configure(const CTaskThreadManagerConfig& config);

    /** 观察当前登记表能否增加所需线程，并按需检查无参 init 的启动任务。
    @param [in] additional,usesDefault 新增登记数、是否有线程继承默认配置
    @return 当前配置可启动时返回 true；不预留编号或条目
    */
    bool canStartThreads(uint32_t additional, bool usesDefault) const;

    /** 使用静止期配置的默认线程参数创建线程。
    @param [out] threadId 成功为新编号，失败为0
    @return 创建结果
    */
    CTaskThreadResult initializeDefault(uint32_t& threadId);

    /** 创建并登记线程
    @param [in] config 线程参数
    @param [out] threadId 成功时为登记编号，未登记时为 0
    @return 接纳结果
    */
    CTaskThreadResult initialize(const CTaskThreadConfig& config, uint32_t& threadId);

    /** 关闭并注销指定线程
    @param [in] threadId 编号
    @param [in] drain 是否排空
    @return Ok 表示线程已经 join 且原登记已经移除；登记冲突内部重试，实际系统或资源错误返回具体状态
    */
    CTaskThreadResult finish(uint32_t threadId, bool drain);

    /** 先通知全部线程，再等待退出
    @return 关闭结果
    */
    CTaskThreadResult shutdown();

    /** 查询强引用
    @param [in] threadId 编号
    @return 未找到或发生实际错误时为空，保护记录竞争内部重试
    */
    std::shared_ptr<CTaskThread> get(uint32_t threadId);

    /** 查询注册数
    @return 弱一致数量
    */
    int32_t count();

private:
    /** 分配单调编号
    @return 耗尽返回 0
    */
    uint32_t nextThreadId();

private:
    // configure 成功后替换的默认值，静止期写入，运行期只读。
    std::unique_ptr<CTaskThreadConfig> m_defaultThread;
    // 有序注册表，允许并发维护
    LockFreeMap<uint32_t, std::shared_ptr<CTaskThread>> m_threads;
    // 创建调用的接纳门
    CTaskAdmission m_creators;
    // 一次性批量关闭操作权
    std::atomic<bool> m_bulk;
    // 64位内部分配计数；外部32位ID到上限即拒绝，不截断或复用
    std::atomic<uint64_t> m_threadId;
};