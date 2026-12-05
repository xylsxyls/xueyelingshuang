#pragma once
#include "NetSenderMacro.h"
#include "NetInterface/NetInterfaceAPI.h"
#include <stdint.h>
#include <string>
#include <memory>
#include <vector>
#include "NetSenderGatewaySupervisor.h"

// 单个真实启动子进程的本模块回收责任，进程创建前先登记到Launch的owner列表。
class NetSenderGatewayPendingProcess
{
public:
    /** 构造尚未创建的进程记录 */
    NetSenderGatewayPendingProcess();
    /** 只释放可释放的监视；POSIX调用方须先poll完成，不在析构隐藏阻塞线程 */
    ~NetSenderGatewayPendingProcess();

public:
    // 本启动请求的固定代次
    uint64_t m_epoch;
    // 此辅助进程已提交的业务票据，解绑后的新票据不能复用它。
    uint64_t m_ticket;
    // CSystem实际子监视，只有模块唯一生命周期owner推进
    uint64_t m_monitor;
    // 真实直接子PID，POSIX是bootstrap，不能当成实际Guard
    uint32_t m_pid;
    // NI_READY等待移交/回收，NI_OK完成，负数实际失败
    int32_t m_result;
    // 本次是否显式覆盖，自动常驻不复用覆盖请求
    bool m_replace;
    // 本记录自己的只读控制映射，直到监视移交/回收
    NetSenderGatewaySupervisor m_control;
};

// 每次公开连接接纳时捕获的业务许可；同一服务的运输重建只借用此实例，不重新登记。
class NetSenderGatewayPermit
{
public:
    /** 构造尚未取得的许可 */
    NetSenderGatewayPermit();

    /** 单次核验同一快照的业务许可与本地STARTED；不启动、不重新绑定、不等待
    @param [out] pid 成功ManagerPID，未就绪/失败0
    @return NI_OK本地STARTED，NI_READY仍等待，NI_CANCELLED旧资格，或系统错误；不是业务TLS ready
    */
    int32_t ready(uint32_t& pid);

public:
    // 本对象单owner串行查询，缓存head未变时不重复读取快照正文
    NetSenderGatewaySupervisor m_control;
    // 固定实际业务PID
    uint32_t m_pid;
    // 固定业务完整出生身份
    uint64_t m_birth;
    // 连接接纳时的启动隔离代次
    uint64_t m_epoch;
    // 连接接纳时取得的业务资格，之后不更新
    uint64_t m_ticket;
    // 本模块实际创建或复用的启动记录；无本模块创建时为空
    std::shared_ptr<NetSenderGatewayPendingProcess> m_process;
};

// 桌面网关部署与业务使用入口；启动/控制Guard，不读取工作目录或PATH，不直接创建Manager
class NetSenderAPI NetSenderGatewayLaunch
{
public:
    /** 同模块C++部署解析：先查上层NetClientManager目录，再查平铺根目录
    @param [in] businessExecutable UTF8业务EXE完整路径
    @return 存在的Guard标准EXE路径；缺失返回空串；跨DLL使用ensure固定值，不转交字符串释放权
    */
    static std::string find(const std::string& businessExecutable);

    /** 在本机发现唯一已就绪的网关，四种桌面目标均只查询完整控制状态，不启动进程
    @param [out] pid 成功取得网关PID，失败清零
    @return NI_OK、NI_NOT_FOUND、NI_INVALID_STATE候选不唯一，或资源错误
    */
    static int32_t ready(uint32_t& pid);

    /** 自动登记当前业务并触发Guard常驻启动，不覆盖、不将启动接纳当业务ready
    @param [out] pid 已知Manager或Guard进程号；启动尚未登记时也可为0，不返回POSIX bootstrap作为Guard
    @return NI_OK仅接纳启动/复用，NI_NOT_FOUND未部署或其他错误；不等待子进程或网络ready，生命周期owner须持续poll
    */
    static int32_t ensure(uint32_t& pid);

    /** 为一次公开连接登记并捕获固定许可，成功后运输恢复只能复用它
    @param [out] permit 成功替换完整许可，失败保持
    @return NI_OK接纳启动或复用，其他结果未接纳；不等于STARTED
    */
    static int32_t acquire(std::shared_ptr<NetSenderGatewayPermit>& permit);

    /** 模块唯一生命周期owner非阻塞回收启动子进程；已有client poll也会推进
    @return NI_READY仍有本模块未移交/未回收启动进程，NI_OK本模块已清空，负数本次观察到错误
    @note 不表示全机停止或业务就绪；卸载本SDK模块前须取得NI_OK，负数结果后仍须轮询到NI_OK以回收子监视；不修改SIGCHLD或启动隐藏线程
    */
    static int32_t poll();

    /** 由其他生命周期入口推进监视回收；负数保留给下一次显式控制轮询。 */
    static void advance();

    /** 统一业务进程控制；stop/detach/destroy不创建不存在的协调对象或进程
    @param [in] action 共用枚举，作用于当前实际业务身份
    @return NI_OK请求已提交或无对象可操作，非法枚举NI_INVALID_ARGUMENT；不代替会话关闭
    */
    static int32_t control(NetSenderGatewayControl action);

private:
    /** 登记一次当前业务使用并只创建Guard；请求代次和解绑栅栏捕获后固定
    @param [in] automatic 自动连接true，不解除已解绑的禁止状态
    @param [in] replace 是否发起覆盖启动
    @param [out] pid 现有Manager/Guard或0，不将短命bootstrap当Guard
    @param [out] permit 可空，成功时写入固定许可
    @return NetInterface结果码；不承诺真实会话就绪
    */
    static int32_t start(bool automatic, bool replace, uint32_t& pid,
        std::shared_ptr<NetSenderGatewayPermit>* permit = nullptr);

    // 同模块唯一生命周期owner管理的待移交/待回收记录；跨模块登记以共享控制页为准。
    static std::vector<std::shared_ptr<NetSenderGatewayPendingProcess>> m_processes;
    /** 推进本模块的全部待回收启动监视，返回错误或当前清空状态。 */
    static int32_t pollPending();
    // 隐式推进观察到的首个未报告错误；与待回收表同属唯一生命周期owner。
    static int32_t m_controlError;
};