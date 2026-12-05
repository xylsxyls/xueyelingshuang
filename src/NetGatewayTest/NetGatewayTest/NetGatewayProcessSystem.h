#pragma once
#include "CSystem/CSystemAPI.h"
#include <string>
#include <vector>

// 多进程夹具专用系统边界：隔离角色、控制目录和登录项，子进程始终留在测试所有权内。
class NetGatewayProcessSystem : public CSystem
{
public:
    /** 读取本批次继承的作用域
    @return 有效的 32 位十六进制作用域，无效时为空串
    */
    static std::string scope();

    /** 使用父测试已创建并通过环境继承的控制根；无效时拒绝，绝不回落正式公共目录
    @return 有效独占测试目录或空串
    */
    static std::string sharedApplicationDataDirectory();

    /** 实际创建测试子进程，保留父测试的Job/进程树所有权，缺省启动只连回环地址
    @param [in] executable,arguments 实际绝对测试程序和原始参数
    @param [out] pid,monitor 实际子PID与独占监视，失败0
    @param [in] breakaway 仅测试边界忽略Windows脱离要求，真实独立性另有专用用例
    @return 实际CSystem结果；测试作用域或独占根缺失时失败
    */
    static uint32_t startChildProcess(const std::string& executable, const std::vector<std::string>& arguments,
        uint32_t& pid, uint64_t& monitor, bool breakaway = false);

#ifndef _WIN32
    /** 查询本夹具实际posix_spawn子进程，不回收或操作无关PID
    @param [in] monitor 本类startChildProcess返回的唯一测试监视
    @param [out] exitCode 实际退出时写入状态
    @return 1已退出、0仍运行、-1观察错误
    */
    static int32_t pollProcessMonitor(uint64_t monitor, int32_t& exitCode);

    /** 仅在实际waitpid完成后销毁测试子监视，活动子进程保留监视
    @param [in,out] monitor 本类唯一监视，成功清零
    */
    static void closeProcessMonitor(uint64_t& monitor);
#endif

#ifdef _WIN32
    /** 测试Guard保留自有Job，正式入口仍调用实际CSystem查询
    @return 有效隔离作用域0，否则-1
    */
    static int32_t windowsProcessJobState();
#endif

    /** 整批自有进程及等待者已全部退出后删除该作用域的POSIX租约；禁止在单次release后调用
    @param [in] token 本批唯一32位十六进制作用域
    @return 全部匹配文件安全删除或不存在时true；锁仍持有或文件身份不符时false
    */
    static bool cleanupScope(const std::string& token);

    /** 为已知管理角色形成本批次独占名称
    @param [in] name NetClientManager、NetServerManager 或 NetClientManagerSupervisor
    @return 隔离角色名；未知角色或无效作用域为空串
    */
    static std::string role(const std::string& name);

    /** 核对当前批次服务端共享原子租约中的就绪进程
    @param [in] pid 本测试拥有的服务端进程号
    @return 当前就绪租约对应此进程时为 true
    */
    static bool isServerReady(uint32_t pid);

    /** 记录生产管理器构造的登录命令，仅写本批次测试键
    @param [in] name 必须为 NetClientManager
    @param [in] command UTF8 命令，空串删除测试值；不写 Run 启动键
    @return Windows 返回 0 或系统错误码，其他平台返回 1
    */
    static uint32_t setUserLoginStartup(const std::string& name, const std::string& command);

    /** 取得当前用户下本批次独占的测试注册表路径
    @return 有效作用域对应的路径；无效作用域为空串
    */
    static std::wstring startupKey();
};

#if defined(NET_GATEWAY_FIXTURE_SERVER)
#include "../../NetServerManager/NetServerManager/NetGatewayNode.h"

// 精确成员指针只在服务端夹具显式实例化，不修改生产声明或访问控制
struct NetFixturePublicListenerTag
{
public:
    typedef NetGatewayNodeListener NetGatewayNode::*Type;
    // 启动期登记的公网监听器成员地址
    static Type m_value;
};

// 服务端公网监听器的原观察者地址
struct NetFixtureListenerOwnerTag
{
public:
    typedef NetLinkTransportListener* NetGatewayNodeListener::*Type;
    // 启动期登记的监听器拥有者成员地址
    static Type m_value;
};

// 本夹具翻译单元显式实例化的成员地址登记器
template<class Tag, typename Tag::Type Member>
struct NetFixtureMember
{
public:
    // 固定登记项，无运行期资源所有权
    static const typename Tag::Type m_value;
};

// 串行观察真实认证后的帧，所有事件继续原样交给生产节点。
class NetFixtureCreditObserver : public NetLinkTransportListener
{
public:
    /** 可选借用已构造节点的公网监听器，节点寿命须覆盖本观察器
    @param [in,out] node 当前真实节点
    */
    explicit NetFixtureCreditObserver(NetGatewayNode& node);
    /** 在节点析构及其兜底回调之前恢复原监听器 */
    ~NetFixtureCreditObserver();
    /** 原样转发认证身份
    @param [in] peer 真实公网连接号
    @param [in] identity 借用到返回的已验证身份
    */
    void onLinkReady(uint64_t peer, const NetInterfaceLinkPeer& identity) override;
    /** 记录输入信用帧的原始正文后交给真实节点判断
    @param [in] peer 真实公网连接号
    @param [in] frame 借用到返回的原始帧，不改写
    @return 原监听器消费结果
    */
    bool onLinkControl(uint64_t peer, const NetInterfaceFrame& frame) override;
    /** 原样转发业务密文，不解密、不复制
    @param [in] peer 真实公网连接号
    @param [in] record 借用到返回的原始记录
    @return 原监听器消费结果
    */
    bool onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& record) override;
    /** 记录真实服务端终态，再执行生产节点回收
    @param [in] peer 真实公网连接号
    @param [in] reason 真实服务端关闭原因
    */
    void onLinkClosed(uint64_t peer, int32_t reason) override;
private:
    /** 禁止复制唯一监听恢复责任
    @param [in] other 不允许复制的观察器
    */
    NetFixtureCreditObserver(const NetFixtureCreditObserver& other) = delete;
    /** 禁止覆盖唯一监听恢复责任
    @param [in] other 不允许赋值的观察器
    @return 不提供赋值操作
    */
    NetFixtureCreditObserver& operator=(const NetFixtureCreditObserver& other) = delete;
    // 借用至本观察器析构的真实公网监听器。
    NetGatewayNodeListener& m_listener;
    // 原生产监听器；未启用观察时为空。
    NetLinkTransportListener* m_previous;
};

// 只为夹具工作线程的栈节点附加观察器；生产节点全部行为原样继承。
class NetFixtureObservedNode : public NetGatewayNode
{
public:
    /** 创建真实节点后可选安装观察器
    @param [in] name,certificate,privateKey 原始节点身份与凭据
    @param [in] resources 原始独立资源配置
    @param [in] useHostPools 原始宿主池选择
    */
    NetFixtureObservedNode(const std::string& name, const std::string& certificate, const std::string& privateKey,
        const NetServerResourceConfig& resources, bool useHostPools);
    /** 先恢复监听器，随后由生产节点析构收敛资源 */
    ~NetFixtureObservedNode();
private:
    // 必须在基类节点析构前恢复监听器，不能跨代保存。
    NetFixtureCreditObserver m_observer;
};
#include "NetGatewayProcessSystem.inl"
#endif

#ifndef _WIN32
// 仅NetGatewayProcessSystem创建并释放的POSIX监视，不能传给生产CSystem。
struct NetGatewayFixtureChild
{
    // 实际posix_spawn得到的直接子PID，waitpid前保持可等待身份。
    int32_t m_pid;
    // 已缓存的退出状态，仍活动时0。
    int32_t m_code;
    // 实际waitpid成功后置true，不重复回收可能复用的PID。
    bool m_reaped;
    // ECHILD等观察错误永久保留为失败。
    bool m_failed;
};
#endif