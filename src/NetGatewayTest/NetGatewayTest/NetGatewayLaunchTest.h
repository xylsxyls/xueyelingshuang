#pragma once
#include "../../NetSender/NetSender/src/NetSenderGatewaySupervisor.h"
#include <string>
#include <vector>

// 当前 Guard 启动策略的无副作用系统边界测试。
class NetGatewayLaunchTest
{
public:
    /** 运行当前部署、就绪、启动移交及错误边界；失败抛普通测试异常 */
    static void run();
private:
    /** 核对生产控制流的实际调用和参数
    @return 0 通过，其他失败
    */
    static int check();
};

// 仅返回用例指定的完整快照，不复制生产注册算法；真实并发另由 ClientManagerTest 覆盖。
class NetGatewayLaunchSupervisor
{
public:
    /** 查询或打开测试快照
    @param [in] create 是否允许创建
    @return 用例指定状态
    */
    int32_t open(bool create = true);
    /** 保持指定快照，不模拟自动修复
    @return NI_OK
    */
    int32_t reconcile();
    /** 读取完整预设状态
    @param [out] runtime 成功时复制快照
    @return 用例指定查询结果
    */
    int32_t query(NetSenderGatewayRuntime& runtime);
    /** 记录真实启动策略提交的绑定身份
    @param [in] pid,birth 实际测试业务身份
    @param [in] request 请求标识
    @param [in] automatic 自动连接标志
    @param [in] epoch,revision 调用者观察版本
    @param [out] ticket 成功输出本次测试票据
    @return 身份与快照一致时 NI_OK
    */
    int32_t bind(uint32_t pid, uint64_t birth, const char* request, bool automatic,
        uint64_t epoch, uint64_t revision, uint64_t& ticket);

    /** 模拟已有Guard复用与待OS创建的两种预检结果。 */
    int32_t prepareStart(uint32_t pid, uint64_t birth, const char* request, bool automatic,
        uint64_t epoch, uint64_t revision, bool replace, uint64_t& ticket, NetSenderGatewayRuntime& runtime);
    /** 以固定票据读取快照
    @param [in] pid,birth,epoch,ticket 调用者捕获的身份
    @param [out] runtime 成功复制快照
    @return NI_OK 或 NI_CANCELLED
    */
    int32_t queryBound(uint32_t pid, uint64_t birth, uint64_t epoch, uint64_t ticket, NetSenderGatewayRuntime& runtime);
    /** 查询当前业务票据
    @param [in] pid,birth 业务身份
    @param [out] ticket 已绑定时输出
    @return NI_OK 或 NI_NOT_FOUND
    */
    int32_t ticket(uint32_t pid, uint64_t birth, uint64_t& ticket);
    /** 记录 stop/detach，不启动进程
    @param [in] pid,birth,ticket 业务身份及票据
    @param [in] stop 是否检查最后使用者停止
    @return NI_OK
    */
    int32_t release(uint32_t pid, uint64_t birth, uint64_t ticket, bool stop);
    /** 撤销本例票据并推进隔离代次
    @return NI_OK
    */
    int32_t destroy();
    /** 核对完整模拟进程身份
    @param [in] pid,birth 完整进程身份
    @return 1 存活，0 不匹配
    */
    static int32_t alive(uint32_t pid, uint64_t birth);
};

// 所有方法只操作本翻译单元的测试记录，不启动或终止真实进程。
class NetGatewayLaunchSystem
{
public:
    /** 返回固定业务 PID */
    static uint32_t currentProcessPid();
    /** 核对固定测试身份
    @param [in] pid 模拟 PID
    @param [out] birth 模拟完整创建身份
    @return 有效 PID 为 true
    */
    static bool processIdentity(uint32_t pid, uint64_t& birth);
    /** 返回固定请求标识
    @param [in] mode 保持系统接口形状
    @return 固定非空字符串
    */
    static std::string uuid(int32_t mode);
    /** 返回固定业务路径并记录次数 */
    static std::string currentExecutablePathUtf8();
    /** 按真实平台规则取得业务路径的目录前缀。
    @param [in] path 当前测试业务路径
    @return 真实CSystem路径拆分结果，保留末尾分隔符
    */
    static std::string parentDirectoryUtf8(const std::string& path);
    /** 查询两个预设部署位置
    @param [in] path 借用宽字符路径
    @return 当前用例指定存在时 true
    */
    static bool fileExists(const std::wstring& path);
    /** 记录生产启动参数，不创建进程
    @param [in] executable,arguments 固定部署路径及原始参数
    @param [out] pid,monitor 成功为 99/900，失败为 0
    @param [in] breakaway Windows 显式脱离作业标志
    @return 用例指定系统错误
    */
    static uint32_t startChildProcess(const std::string& executable, const std::vector<std::string>& arguments,
        uint32_t& pid, uint64_t& monitor, bool breakaway = false);
    /** 返回指定的子进程观察结果
    @param [in] monitor 模拟监视
    @param [out] code 模拟退出码
    @return 0 等待，1 退出，负值失败
    */
    static int32_t pollProcessMonitor(uint64_t monitor, int32_t& code);
    /** 记录有效监视关闭一次
    @param [in,out] monitor 清零原值
    */
    static void closeProcessMonitor(uint64_t& monitor);
};

// 固定 ASCII 转换只服务于部署路径预期。
class NetGatewayLaunchString
{
public:
    /** 逐字符扩展固定 ASCII
    @param [in] input 固定 ASCII 路径
    @return 宽字符串
    */
    static std::wstring Utf8ToUnicode(const std::string& input);
};

// 使用当前生产声明，防止测试手抄旧类声明漏掉新增生命周期接口。
#define NetSenderGatewaySupervisor NetGatewayLaunchSupervisor
#define NetSenderGatewayLaunch NetGatewayLaunchSubject
#define NetSenderGatewayPendingProcess NetGatewayLaunchPending
#define NetSenderGatewayPermit NetGatewayLaunchPermit
#include "../../NetSender/NetSender/src/NetSenderGatewayLaunch.h"
#undef NetSenderGatewayPermit
#undef NetSenderGatewayPendingProcess
#undef NetSenderGatewayLaunch
#undef NetSenderGatewaySupervisor