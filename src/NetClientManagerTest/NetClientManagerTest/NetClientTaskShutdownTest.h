#pragma once
#include "../../NetClientManager/NetClientManager/NetClientManager.h"
#include "CTaskThreadManager/CTaskThreadManagerAPI.h"
#include <atomic>

// 仅由测试显式模板实例化取得当前真实执行者，不写生产成员
struct ClientShutdownThreadTag
{
    typedef uint32_t NetClientManager::*Type;
    // 本测试翻译单元登记的只读成员地址
    static Type m_member;
};

// 读取本测试进程已获 Guard 授权的子对象，用其真实接口发布就绪状态。
struct ClientShutdownChildTag
{
    typedef std::unique_ptr<NetClientGatewayChild> NetClientManager::*Type;
    // Manager 自有子对象的成员地址，仅在独立测试宿主读取。
    static Type m_member;
};

// 保存一个明确的生产成员地址，实例化只存在于测试工程
template<class Tag, typename Tag::Type Member>
struct ClientShutdownMember
{
    // 初始化期间将Member登记到测试观察槽
    static const typename Tag::Type m_value;
};

// 同一真实执行者上的有限任务、循环任务和排队观察任务
class ClientShutdownTask : public CTask
{
public:
    /** 配置本测试任务的工作方式
    @param [in] loop true持续循环直至stopTask；false模拟有限任务
    @param [in] blocked true等待测试允许完成；false只记录一次执行
    */
    ClientShutdownTask(bool loop, bool blocked);

    /** 实际工作执行者执行；保护期限仅保证失败用例可退出
    */
    virtual void doTask();

    /** 只发布协作停止通知，不放行测试完成门
    */
    virtual void stopTask();

public:
    // doTask已由真实执行者进入
    std::atomic<bool> m_entered;
    // 当前任务已完成所有模拟工作及清理
    std::atomic<bool> m_completed;
    // 协调线程放行当前任务完成，不冒充stopTask通知
    std::atomic<bool> m_finishAllowed;
    // 失败兜底，仅解除测试栅栏；被触发的场景始终判失败
    std::atomic<bool> m_rescue;
    // 循环任务已经停止业务迭代并进入清理
    std::atomic<bool> m_cleaning;
    // 实际收到的stopTask通知次数
    std::atomic<uint32_t> m_stops;
    // 实际doTask次数，排队任务要求为零
    std::atomic<uint32_t> m_runs;
    // 循环任务实际业务迭代数
    std::atomic<uint32_t> m_iterations;

private:
    // true模拟循环常驻工作
    const bool m_loop;
    // true在执行/清理阶段等待测试门
    const bool m_blocked;
};

/** 在隔离Manager宿主的实际执行者上验证协作停止及等待当前任务收尾
@param [in] loop 是否验证循环常驻任务
@param [in] run true经run关闭，false直接uninit
@param [in] cache 本次独占目录内的缓存绝对路径
@return 收到停止、完成时序、禁止后续任务及资源回收均符合预期时0
*/
int RunNetClientOwnedTaskHost(bool loop, bool run, const std::string& cache);