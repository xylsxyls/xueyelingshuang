#pragma once
#include "NetClientGatewayLifetime.h"
#include "NetSender/NetSenderAPI.h"
#include <atomic>
#include <functional>
#include <stdint.h>
#include <string>
#include <vector>

// Guard主线程拥有的Manager监督者；只按实际子进程监视恢复，不以PID枚举或超时强杀
class NetClientGatewaySupervisorProcess
{
public:
    /** 构造空监督者，不创建业务进程 */
    NetClientGatewaySupervisorProcess();

    /** 正常run必须已回收自有子进程；析构不偷偷强杀或启动回收线程 */
    ~NetClientGatewaySupervisorProcess();

    /** 竞争固定代次启动资格并监督本Guard实际创建的Manager
    @param [in] executable Manager绝对路径
    @param [in] arguments 已选择的业务配置，由本方法再次完整校验并规范化
    @param [in] replace true覆盖等待，false常驻竞争失败立即返回
    @param [in] epoch 启动请求最初捕获的固定代次，不从后续快照改写
    @param [in] signal 主入口信号停止位，借用至返回
    @param [in] commandPid,commandBirth 公开命令的完整身份；内部SDK默认0，不要求命令回执
    @param [in] mayClaim 可选的启动委托存活检查，仅在竞争 Guard 资格期间调用
    @param [in] startRevision 公开命令原始观察序号，UINT64_MAX表示内部调用从首次竞争开始观察
    @return 正常退出/复用0，系统或监视错误1，配置无效2
    */
    int run(const std::string& executable, const std::vector<std::string>& arguments,
        bool replace, uint64_t epoch, const std::atomic<bool>& signal,
        uint32_t commandPid = 0, uint64_t commandBirth = 0,
        const std::function<bool()>& mayClaim = std::function<bool()>(), uint64_t startRevision = UINT64_MAX);

private:
    /** 推进已经准备好的监督流程，异常由run收尾
    @param [in] replace 是否覆盖等待
    @param [in] epoch 固定请求代次
    @param [in] signal 主入口停止位
    @param [in] mayClaim 等待取得资格的委托有效性检查，取得资格后不再调用
    @param [in] startRevision 传递给资格竞争的原始观察序号
    @return 正常0，错误1
    */
    int supervise(bool replace, uint64_t epoch, const std::atomic<bool>& signal,
        const std::function<bool()>& mayClaim, uint64_t startRevision);

    /** 从当前完整快照核对本Guard，并记录本代launch
    @param [out] runtime 成功快照，失败保持
    @return NI_OK、NI_CANCELLED或读取错误
    */
    int32_t current(NetSenderGatewayRuntime& runtime);

    /** 只在PendingLaunch许可阶段创建Manager并登记真实身份
    @return NI_OK已授权，NI_READY未创建可退避重试，NI_CANCELLED取消，其他负值为错误；已创建监视始终保留
    */
    int32_t spawn();

    /** 请求本Guard代次停止并等待实际子进程结束；未知监视不会当已退出
    @param [in] failedLaunch 故障子代的握手号，0 表示正常的整代收尾。
    */
    void drain(uint64_t failedLaunch = 0);

    /** 已确认退出后关闭本Guard拥有的监视
    @return 本地监视释放成功true
    */
    bool closeChild();

    /** 禁止复制子进程回收责任
    @param [in] other 原对象
    */
    NetClientGatewaySupervisorProcess(const NetClientGatewaySupervisorProcess& other);

    /** 禁止赋值子进程回收责任
    @param [in] other 原对象
    @return 不提供实现
    */
    NetClientGatewaySupervisorProcess& operator=(const NetClientGatewaySupervisorProcess& other);

private:
    // 本Guard唯一生命周期线程使用的控制对象
    NetSenderGatewaySupervisor m_supervisor;
    // Windows会话窗口；回调目标活到本成员销毁
    NetClientGatewayLifetime m_lifetime;
    // 本次公开启动命令的完整身份，0表示无需回执确认。
    uint32_t m_commandPid;
    // 与m_commandPid对应的完整创建身份。
    uint64_t m_commandBirth;
    // Manager绝对路径，run期间只读
    std::string m_executable;
    // 已规范化且已验证的Manager业务参数
    std::vector<std::string> m_arguments;
    // 固定Guard完整身份
    uint32_t m_pid;
    // 固定Guard出生身份
    uint64_t m_birth;
    // 当前Manager子代握手号
    uint64_t m_launch;
    // 本次实际创建的Manager PID
    uint32_t m_childPid;
    // 与m_childPid匹配的实际完整创建身份
    uint64_t m_childBirth;
    // 本Guard直接创建的唯一子监视，退出后才释放
    uint64_t m_monitor;
    // 主线程已提交Guard或覆盖预留，后续失败也须释放本身份的资格
    bool m_claimed;
    // 生命周期回调请求收尾，阻止后续恢复
    bool m_stopping;
    // 任一系统/监视/收尾错误，最终不能报告成功
    bool m_failed;
};