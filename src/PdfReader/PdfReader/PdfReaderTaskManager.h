#pragma once
#include "PdfReaderTask.h"
#include <QObject>
#include <stdint.h>
#include <vector>

class PdfReaderSessionState;

/** 进程内唯一调度器；所有 PDFium 会话共用一个执行者，GUI 不等待线程
*/
class PdfReaderTaskManager : public QObject
{
    Q_OBJECT
public:
    /** 按需取得空管理对象；不在静态初始化创建线程
    @return 进程调度器
    */
    static PdfReaderTaskManager& instance();

    /** main 正常启动阶段调用；部分创建失败由最终清理收回
    @return PDF执行线程和最终清理任务均可用才返回true
    */
    bool init();

    /** 所有窗口销毁、GUI事件循环结束后调用，收回本对象的执行线程
    */
    void finish();

    /** GUI创建会话时登记最终清理引用；已关闭会话顺便回收，避免窗口多次打开累积
    @param [in] state 尚未访问PDF资源的会话
    */
    void retainSession(const std::shared_ptr<PdfReaderSessionState>& state);

    /** 把核心操作直接交给唯一PDF执行者，保持同一GUI生产者提交顺序
    @param [in] task 有限任务
    @return true已经接纳，不代表执行完成；false由调用方回滚预留
    */
    bool postWork(const std::shared_ptr<CTask>& task);

    /** 分配日志和回报使用的进程内会话身份
    @return 非零递增会话序号
    */
    uint64_t nextSessionId();

signals:
    /** 执行者发布一批结果后通知对应GUI会话。 */
    void resultsReady(qulonglong sessionId);

private:
    /** 初始化为空；线程由init显式建立
    */
    PdfReaderTaskManager();

    /** 禁止复制线程归属
    @param [in] other 不使用
    */
    PdfReaderTaskManager(const PdfReaderTaskManager& other);

    /** 禁止转移线程归属
    @param [in] other 不使用
    @return 不实现
    */
    PdfReaderTaskManager& operator=(const PdfReaderTaskManager& other);
private:
    // ID创建后只读；finish在所有GUI生产者销毁后调用
    // 仅分配身份；会话资源的兜底所有权由m_sessions保存。
    std::atomic<uint64_t> m_nextSessionId;
    uint32_t m_worker;
    // 启动时取得稳定引用，投递热路径不再查找全局线程表。
    std::shared_ptr<CTaskThread> m_workerThread;
    // GUI持有至窗口退出；finish开始后只交由PDF执行者访问。
    std::vector<std::shared_ptr<PdfReaderSessionState>> m_sessions;
    // init预先构造，关闭投递失败时也能在最终排空前释放全部PDF资源。
    std::shared_ptr<CTask> m_cleanup;
    // 最终清理任务只提交一次，避免重试线程回收时重复关闭。
    bool m_cleanupPosted;
};