#pragma once
#include "SplitViewerCore/SplitViewerCoreAPI.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include "Semaphore/SemaphoreAPI.h"
#include "LockFreeQueue/LockFreeQueueAPI.h"
#include "LockFreeMap/LockFreeMapAPI.h"
#include <QString>
#include <atomic>
#include <memory>
#include <utility>

/** 账户单执行者Task；界面不直接访问SDK或跨线程共享可变账户对象。 */
class SplitViewerAccountTask : public CTask
{
public:
    /** 保存不可变接入参数，不在构造中连接。
    @param [in] config 由GUI准备的配置及持久设备ID
    @param [in] pollMs 网络推进间隔，毫秒
    @param [in] deviceFile 产品专用绝对设备文件，留给后台准备
    */
    SplitViewerAccountTask(const SplitViewerCoreAccountConfig& config, uint32_t pollMs, const QString& deviceFile);
    /** 唯一执行者调用Core协调器，退出前释放SDK。 */
    void doTask() override;
    /** 只置停止标志。 */
    void stopTask() override;
    /** 仅GUI线程接纳最多一个命令，完成另行发布。
    @param [in] command 本次输入
    @return 只表示已入队
    */
    bool submit(const SplitViewerCoreAccountCommand& command);
    /** GUI从不可变发布版本复制快照；只允许GUI线程读取。
    @return 当前状态
    */
    SplitViewerCoreAccountState snapshot();
private:
    /** 构造期间配置有界邮箱，尚无生产者和消费者；失败抛异常供初始化方回滚。 */
    void initMailboxes();
    /** 后台发布实际Core状态与已处理命令序号；失败由下一轮重试同一显示结果。
    @param [in] state 无秘密的新快照
    @param [in] commandSequence 已实际取出的最后命令序号
    @return 已发布不可变版本为true
    */
    bool publish(const SplitViewerCoreAccountState& state, uint64_t commandSequence);

private:
    // 后台首次读取/创建的绝对设备文件，GUI不执行文件I/O
    QString m_deviceFile;
    // 接入参数副本；后台准备完设备ID后不再修改，GUI不读取。
    SplitViewerCoreAccountConfig m_config;
    // 所属执行者的SDK推进间隔，毫秒
    uint32_t m_pollMs;
    // GUI单生产者、账号Task唯一消费者；序号与密码副本一起发布。
    LockFreeQueue<std::pair<uint64_t, std::shared_ptr<SplitViewerCoreAccountCommand> > > m_commands;
    // 唯一键0保存最新不可变显示值及已处理命令序号；旧版本不妨碍新版本发布。
    LockFreeMap<uint32_t, std::pair<uint64_t, std::shared_ptr<const SplitViewerCoreAccountState> > > m_states;
    // 最近成功读取的不可变显示值，只由GUI持有和修改。
    std::shared_ptr<const SplitViewerCoreAccountState> m_snapshot;
    // 上述快照已包含的最后命令序号，仅GUI访问。
    uint64_t m_snapshotCommand;
    // GUI已成功接纳的最后命令序号，队列携带副本交给后台。
    uint64_t m_submitted;
    // GUI呈现版本，后台发布和本地接纳共同触发递增。
    uint64_t m_revision;
    // GUI是否已经呈现停止状态，避免每次读取都增加版本。
    bool m_seenExit;
    // GUI请求停止后拒绝新输入。
    std::atomic<bool> m_exit;
    // 有计数唤醒，输入/停止可打断本Task的短暂空闲等待。
    Semaphore m_wake;
};