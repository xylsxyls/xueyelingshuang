#pragma once
#ifdef _WIN32
#include "../../NetClientManager/NetClientManager/NetClientGatewayConfiguration.h"
#include "../../NetClientManager/NetClientManager/NetClientGatewayLifetime.h"
#include "NetSender/NetSenderAPI.h"
#include "CSystem/CSystemAPI.h"
#include <functional>
#include <string>
#include <vector>

// 当前Guard监督控制流的确定性系统边界；不启动进程，也不代替真实进程集成测试
struct ClientSupervisorClockState
{
public:
    /** 初始化无故障、一个立即正常退出的子进程场景
    */
    ClientSupervisorClockState();
    // 单调毫秒，Sleep仅推进本场景时钟
    uint64_t m_clock;
    // 在此时刻由生命周期提交停止；UINT64_MAX表示不提交
    uint64_t m_stopAt;
    // 覆盖竞争在此时刻之前保持他人拥有，常驻竞争直接退出
    uint64_t m_busyUntil;
    // 第几个实际创建的子进程持续60000毫秒，0表示没有
    uint32_t m_longChild;
    // 前若干次创建返回系统失败
    uint32_t m_launchFailures;
    // 前若干个已创建子进程异常退出，之后正常0退出
    uint32_t m_abnormalChildren;
    // 正常退出码，使用0或2
    int32_t m_normalCode;
    // 故障编号：0正常，1创建，2身份，3grant，4监视，5shutdown，6close，7init，8open，9配置，10query，11reconcile，12finished，13grant取消，14覆盖后query失败，15取得资格后destroy
    uint32_t m_fault;
    // 系统边界已实际注入故障次数
    uint32_t m_faultHits;
    // 创建请求的实际时刻，失败请求也保留
    std::vector<uint64_t> m_starts;
    // 非空时逐代核对规范化业务参数，动态授权字段另行验证
    std::vector<std::string> m_replay;
    // 实际创建成功次数，虚拟PID由此唯一确定
    uint32_t m_created;
    // 虚拟子进程当前监视令牌，未创建或已收回为0
    uint64_t m_monitor;
    // 已确认虚拟进程退出，不等同于已提交关闭
    bool m_exited;
    // 子进程最早退出时刻
    uint64_t m_exitAt;
    // 上一次poll返回的退出码
    int32_t m_exitCode;
    // shutdown调用次数
    uint32_t m_shutdowns;
    // finished调用次数
    uint32_t m_finished;
    // 成功关闭唯一监视的次数
    uint32_t m_closes;
    // 睡眠调用次数
    uint32_t m_sleeps;
    // 清理顺序、令牌或参数错误，最终不得通过
    bool m_invalid;
    // Supervisor边界的当前快照，生产控制流只能通过接口读取
    NetSenderGatewayRuntime m_runtime;
};

// 系统边界仅解释本测试虚拟令牌，不接触同号真实进程
class ClientSupervisorClockSystem : public CSystem
{
public:
    /** 返回受控单调毫秒
    @return 当前场景时钟
    */
    static uint64_t monotonicMilliseconds();
    /** 返回固定Guard标识
    @return 11
    */
    static uint32_t currentProcessPid();
    /** 返回Guard或当前虚拟子进程完整身份
    @param [in] pid 由本场景创建的标识
    @param [out] birth 成功返回pid乘以10
    @return 身份边界成功时true
    */
    static bool processIdentity(uint32_t pid, uint64_t& birth);
    /** 记录真实生产控制流传入的参数并创建虚拟子监视
    @param [in] program,arguments 本例受控路径和完整Guard授权/业务参数
    @param [out] pid,monitor 成功返回本例唯一虚拟进程及令牌
    @return 0成功，否则受控系统错误
    */
    static uint32_t startChildProcess(const std::string& program, const std::vector<std::string>& arguments,
        uint32_t& pid, uint64_t& monitor);
    /** 查询虚拟子进程，未知结果不等同退出
    @param [in] monitor 本场景尚未释放的唯一令牌
    @param [out] code 已退出时返回场景指定的退出码
    @return 1已退出、0运行、-1未知
    */
    static int32_t pollProcessMonitor(uint64_t monitor, int32_t& code);
    /** 只在确知实际退出后归还令牌；注入失败保持原值
    @param [in,out] monitor 当前令牌，成功置零
    */
    static void closeProcessMonitor(uint64_t& monitor);
    /** 推进受控毫秒；检查等待不得为负及总保护预算
    @param [in] milliseconds 本次请求的毫秒
    */
    static void Sleep(long long milliseconds);
};

// 只替换Supervisor存储和身份边界，计时/恢复/收尾均运行当前生产监督者源码
class ClientSupervisorClockControl
{
public:
    /** 模拟已存在的独立协调记录
    @param [in] create 是否允许新建；当前监督者应传false
    @return NI_OK或注入失败
    */
    int32_t open(bool create);
    /** 模拟当前记录可读
    @return NI_OK或注入失败
    */
    int32_t reconcile();
    /** 模拟固定epoch的资格竞争
    @param [in] replace,epoch 是否覆盖及原始代次
    @return NI_OK取得或NI_READY正在被占用
    */
    int32_t claim(bool replace, uint64_t epoch);
    /** 本时钟替身仅覆盖无公开命令的内部监督路径；误用确认路径应立即使本例失败
    @param [in] replace,epoch,commandPid,commandBirth 生产原参，仅为编译完整签名
    @return NI_INVALID_STATE并记录夹具误用
    */
    int32_t claim(bool replace, uint64_t epoch, uint32_t commandPid, uint64_t commandBirth);
    /** 模拟携带公开启动水位的资格申请，时钟用例只登记调用身份与竞争结果。 */
    int32_t claim(bool replace, uint64_t epoch, uint32_t commandPid, uint64_t commandBirth, uint64_t startRevision);
    /** 返回边界快照或读取失败，失败不修改输出
    @param [out] runtime 成功快照
    @return NI_OK或注入错误
    */
    int32_t query(NetSenderGatewayRuntime& runtime);
    /** 核对本次业务配置已转交
    @param [in] arguments,count 借用配置及项数
    @return NI_OK或注入错误
    */
    int32_t configure(const char* const* arguments, uint32_t count);
    /** 记录本例真实创建边界交付的完整身份
    @param [in] pid,birth,launch 子进程标识、出生身份及代次
    @return NI_OK或注入失败
    */
    int32_t grant(uint32_t pid, uint64_t birth, uint64_t launch);
    /** 只在上一子监视已经确认退出并关闭后允许新代
    @param [in] launch 当前代次
    @return NI_OK或身份错误
    */
    int32_t restart(uint64_t launch);
    /** 请求子进程进入受控的五毫秒收尾，失败仍须重试
    @return NI_OK或注入存储错误
    */
    int32_t shutdown(uint64_t failedLaunch);
    /** 核对没有遗失子监视后归还Guard责任
    @return NI_OK或注入失败
    */
    int32_t finished();
};

// 受控生命周期不创建真实窗口；停止精确发生在指定单调时刻
class ClientSupervisorClockLifetime
{
public:
    /** 保存真实生产控制流提供的停止回调
    @param [in] stop 回调借用目标存活至本对象析构
    @return 初始化成功或注入失败
    */
    bool init(const std::function<void()>& stop);
    /** 在固定时刻调用一次停止回调
    @return 未到停止时刻时true
    */
    bool poll();
    /** 本边界不额外注入窗口失败
    @return false
    */
    bool failed() const;
private:
    // 单线程生命周期回调，只调用一次
    std::function<void()> m_stop;
};

/** 验证当前Supervisor监视责任、失败回收及禁止提前重启
@return 全部故障注入及清理顺序符合预期时0
*/
int TestClientSupervisorOwnership();
/** 当前Supervisor连续两次异常退出后重放相同业务配置，第三代正常结束
@param [in] arguments 原工作目录规范化后的完整业务配置
@return 三代动态授权、参数回放和唯一回收均正确时0
*/
int TestClientSupervisorReplay(const std::vector<std::string>& arguments);
#endif