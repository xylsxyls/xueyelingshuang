#pragma once
#include "CSystem/CSystemAPI.h"
#include <map>
#include <functional>
#include <string>

// 租约白盒仅替换身份和时钟；文件、共享原子与完整快照仍走真实系统实现
class NetServerLeaseTestSystem : public CSystem
{
public:
    /** 返回本例独占目录，未准备时为空而非正式目录
    @return 本例控制根
    */
    static std::string sharedApplicationDataDirectory();

    /** 返回受控调用者PID
    @return 本例身份
    */
    static uint32_t currentProcessPid();

    /** 查询受控完整创建身份
    @param [in] pid 待查询身份
    @param [out] birth 成功写完整值，失败保持
    @return 已知存活且未注入未知时true
    */
    static bool processIdentity(uint32_t pid, uint64_t& birth);

    /** 查询测试身份表中指定实例的三态，保留慢查询注入。
    @param [in] pid,birth 候选进程及完整创建身份
    @return 1存活、0已退出或换代、-1未知
    */
    static int32_t processInstanceState(uint32_t pid, uint64_t birth);

    /** 返回受控单调时钟
    @return 毫秒
    */
    static uint64_t monotonicMilliseconds();

    /** 只推进受控时钟并记录等待次数
    @param [in] milliseconds 必须为1，否则记为错误
    */
    static void Sleep(uint32_t milliseconds);

public:
    // 本例独占控制根
    static std::string m_root;
    // 当前受控调用者
    static uint32_t m_pid;
    // 已知存活的PID到完整birth映射
    static std::map<uint32_t, uint64_t> m_live;
    // 查询失败但未确证死亡的PID，0无注入
    static uint32_t m_unknown;
    // 单调毫秒，不随系统日期变化
    static uint64_t m_now;
    // 实际调用休眠的次数
    static uint32_t m_sleeps;
    // 等待参数曾违反1毫秒约定
    static bool m_badSleep;
    // 下一次受控休眠后执行一次，用于安排完整入口之间的交错。
    static std::function<void()> m_onSleep;
    // 本次场景已读取单调时钟的次数。
    static uint32_t m_clockReads;
    // 非零时在指定次时钟读取把时间推进到m_clockValue。
    static uint32_t m_clockJumpAt;
    // 指定时钟读取应观察到的毫秒值。
    static uint64_t m_clockValue;
    // 该PID的一次身份查询消耗m_identityCost毫秒，用于模拟OS查询跨截止。
    static uint32_t m_delayedIdentity;
    // 下次目标身份查询推进的时间，消费后清零。
    static uint32_t m_identityCost;
    // 在指定时钟读取点调用一次外部竞争者，实际发布和CAS仍使用生产实现。
    static std::function<void()> m_onClock;
    // 只在指定的一次所有者核验期间提交另一进程的实际维护请求。
    static std::function<void()> m_onOwnerCheck;
    // 一次性时钟观察回调的位置，0不启用。
    static uint32_t m_clockActionAt;
};

// 不访问正式共享目录；每项新建状态，独立观察并清理真实快照文件
class NetServerLeaseTest
{
public:
    /** 检查未就绪、发布、复用、撤销和同进程再次获取
    @return 全部独立预期通过为0
    */
    static int qualification();

    /** 检查完整birth和租约号，旧对象不能操作新代
    @return 全部独立预期通过为0
    */
    static int generations();

    /** 检查查询未知保留旧主与确证死亡后接管
    @return 全部独立预期通过为0
    */
    static int recovery();

    /** 检查替换停止和旧主收尾，不提前接管
    @return 全部独立预期通过为0
    */
    static int replacement();

    /** 检查零等待及7毫秒总期限和每次1毫秒退避
    @return 全部独立预期通过为0
    */
    static int deadline();

    /** 检查STOPPING不可重新就绪及重复释放
    @return 全部独立预期通过为0
    */
    static int stopping();

    /** 检查完整快照格式、序号耗尽与输出清零
    @return 全部独立预期通过为0
    */
    static int storage();

    /** 检查替换者首次等待后另一个竞争者获胜，原替换者不能追赶新代
    @return 独立预期及清理通过为0
    */
    static int lateReplacement();

    /** 检查资格提交前后的总期限，超期成功须撤销自己的资格
    @return 独立预期及清理通过为0
    */
    static int commitDeadline();

    /** 检查实际页尺寸错误及head指向的快照丢失，不允许重置共享状态
    @return 独立预期及清理通过为0
    */
    static int missingStorage();

    /** 检查公开服务接口无法表示的调用者PID在取得资格前被拒绝
    @return 独立预期及清理通过为0
    */
    static int callerPid();

private:
    /** 准备并执行一个独立场景，所有对象销毁后清理本例目录
    @param [in] scenario 0至10的固定场景
    @return 全部预期和清理通过为0
    */
    static int run(uint32_t scenario);

    /** 执行场景，调用期间本例根有效
    @param [in] scenario 0至10的固定场景
    @return 独立预期通过
    */
    static bool exercise(uint32_t scenario);
};