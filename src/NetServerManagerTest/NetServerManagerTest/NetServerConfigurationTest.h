#pragma once

#include "../../NetServerManager/NetServerManager/NetGatewayLocalServer.h"
#include "CSystem/CSystemAPI.h"
#include <atomic>
#include <map>

#if defined(_MSC_VER) && defined(_DEBUG)
// 单次构造在当前线程申请的测试字符串和目标资源尺寸；不读取 CRT 传入的内存。
struct NetServerCopyAllocations
{
    // 人工标记的独立字符串缓冲尺寸，单位字节。
    size_t m_markerBytes;
    // 另一字符串预留或复制时实际申请的字节数。
    size_t m_targetBytes;
    // 标准库缩小容量重试时采用的字节数，含终止符。
    size_t m_retryBytes;
    // 标记缓冲申请次数。
    uint32_t m_markerCalls;
    // 目标尺寸的申请次数。
    uint32_t m_targetCalls;
    // 在第几次目标尺寸申请时拒绝，0 表示只观察。
    uint32_t m_rejectAt;
    // 本轮已经拒绝了目标申请。
    bool m_rejected;
};
#endif

// 测试侧调用已认证服务的真实同步发送入口。
struct NetServerLocalSendAccess
{
    typedef int32_t (NetGatewayLocalServer::*Type)(uint64_t, const NetInterfaceFrame&, const NetInterfaceOrigin&);
};

// 测试侧取得服务与本机通道的映射，以覆盖已登记端点和未连接运输。
struct NetServerLocalRoutesAccess
{
    typedef std::map<uint64_t, uint64_t> NetGatewayLocalServer::*Type;
};

// 读取本次 TLS 就绪后实际登记的单调认证截止时刻。
struct NetServerAuthPeersAccess
{
    typedef std::map<uint64_t, NetGatewayLocalPeer> NetGatewayLocalServer::*Type;
};

// 仅观察返回后的空闲区，核对多次提交是否复用了同一项分配。
struct NetServerLocalBufferAccess
{
    typedef std::unique_ptr<uint8_t[]> NetGatewayLocalServer::*Type;
};

// 每个无状态标签拥有独立成员定位槽；登记不触碰生产对象
template<class Tag>
class NetServerLocalTestSlot
{
public:
    /** 返回本标签的测试成员定位槽
    @return 显式实例化前为空的成员指针引用
    */
    static typename Tag::Type& value();
};

// 显式实例化登记成员地址，不使用友元或运行时生产测试入口
template<class Tag, typename Tag::Type Member>
class NetServerLocalTestMember
{
public:
    // 测试翻译单元登记的真实成员指针
    static const typename Tag::Type m_member;
};

/** 取得已登记的白盒成员，缺失登记作为测试失败报告
@param [in] tag 选择目标成员的无状态标签
@return 真实成员指针，不转移对象所有权
*/
template<class Tag>
typename Tag::Type ServerLocalMember(Tag tag);

// 生产租约只在本测试翻译单元把共享根换成独占控制目录
class NetServerConfigurationSystem : public CSystem
{
public:
    /** 返回当前故障用例的隔离目录；空时拒绝打开，不使用正式根
    @return 本用例控制目录
    */
    static std::string sharedApplicationDataDirectory();
};

// 参数用例可拒绝或模拟复用；冲突用例通过完整生产实现访问损坏的实际控制页
class NetServerConfigurationLease : public NetSenderServerLease
{
public:
    /** 记录到达租约边界的次数，再按场景转交生产实现或返回模拟复用/拒绝
    @param [in] replace,timeoutMs 实际请求类型与总期限
    @return 生产结果或场景预定的复用0、拒绝-1
    */
    int32_t acquire(bool replace, uint32_t timeoutMs);
    /** 按同一测试作用域申请并交付真实存活实例的复用标志。 */
    int32_t acquire(bool replace, uint32_t timeoutMs, bool& existing);
};

#define NetSenderServerLease NetServerConfigurationLease
#include "../../NetServerManager/NetServerManager/NetServerManager.h"
#undef NetSenderServerLease

// 测试客户端从本机 TLS 通道直接观察就绪、服务注册回应和关闭。
class NetServerAuthObserver : public NetSenderLocalListener
{
public:
    /** 从未就绪、未登记且未关闭的状态开始观察本代 TLS 通道
    */
    NetServerAuthObserver();

    /** 记录本代本机 TLS 已就绪
    @param [in] peer,pid 运输代次及对端 PID
    */
    void onLocalReady(uint64_t peer, int32_t pid) override;

    /** 核对注册回执及其后的包装事件，包括来源、消息标记和逐字节正文
    @param [in] peer,frame 本代连接及回调借用的管理帧
    @return true 已消费
    */
    bool onLocalFrame(uint64_t peer, const NetInterfaceFrame& frame) override;

    /** 记录本次连接终态
    @param [in] peer,reason 本代连接和运输关闭原因
    */
    void onLocalClosed(uint64_t peer, int32_t reason) override;

public:
    // 从真实 TLS 就绪回调开始等待产品证明。
    bool m_ready;
    // 已收到一次匹配的注册成功回执。
    bool m_accepted;
    // 按消息类型记录已完整核对的事件，控制队列可优先发送短帧。
    uint32_t m_eventMask;
    // 对端或运输已关闭本代连接。
    bool m_closed;
    // 客户端从真实 IPC/TLS 终态回调取得的结果。
    int32_t m_closeReason;
    // 见到重复就绪或不符合约定的回应。
    bool m_bad;
};

// 在测试任务线程中等待客户端退出，让网关所在线程持续驱动 IPC。
class NetServerAuthChildTask : public CTask
{
public:
    /** 设置子进程本代应观察到的注册结果
    @param [in] expectAccepted 是否预期收到注册回应
    */
    explicit NetServerAuthChildTask(bool expectAccepted);

    /** 在有界时间内执行测试客户端，发布其输出和退出码
    */
    void doTask() override;

public:
    // -1 代表未完成，执行完毕后保存子进程退出码。
    std::atomic<int> m_result;
    // 仅保存测试客户端输出的 TLS 状态、证明提交和结果标记。
    std::string m_output;

private:
    // 这一代服务应接纳或拒绝延迟提交的产品证明。
    bool m_expectAccepted;
};

// 服务端启动配置专项验证，使用本地构造的节点和兼容路由器。
class NetServerConfigurationTest
{
public:
    /** 为当前测试进程的网络桥和执行循环登记 Libuv 宿主
    @return 两项登记均成功时为 true
    */
    static bool registerTestHost();

    /** 在独立子进程核对租约冲突、宿主登记前后的帮助与复用，以及复用通知写入失败
    @return 退出码、租约对象清理和身份目录状态均符合预期时为 0，任一检查失败为 1
    */
    static int commandHostChild();

    /** 默认参数与数值边界。逐项改变等待时间、接收区和主动运输配置，非法值被拒绝，各实例的默认值互不影响
    @return 符合预期返回 0，否则返回 1
    */
    static int resourceBounds();

    /** 产品凭据解析。核对 CRLF、重复项、32/33 项边界，解析失败保留原输出
    @return 符合预期返回 true
    */
    static bool serviceInput();

    /** 签发失败。拒绝签发时返回运行错误 1，空身份目录可直接删除
    @return 符合预期返回 true
    */
    static bool signerFailure();

    /** 身份目录与停止标记。按实际文件系统规则检查保留文件、待创建父目录、大小写和 Unicode 组合形式，原有文件保持不变
    @return 符合预期返回 true
    */
    static bool pathAliases();

    /** 本机服务认证期限。回环两进程在 TLS 就绪后延迟 400 毫秒提交同一证明。100 毫秒窗口不登记服务，3000 毫秒窗口接受证明并登记一项服务
    @return 符合预期返回 true
    */
    static bool authWindow();

    /** 节点独立记录池。分别让每个必要池拒绝分配，监听未发布，本地链路配置未执行
    @return 符合预期返回 0，否则返回 1
    */
    static int nodePools();

    /** 协议 3 本地链路配置。配置回调返回的参数错误原样传播，接收区收回
    @return 符合预期返回 0，否则返回 1
    */
    static int nodeLocal();

    /** 协议 2 路由器配置。路由器拒绝零文件租约限额，未取得监听端口
    @return 符合预期返回 0，否则返回 1
    */
    static int legacyRouter();

    /** 协议 2 服务 IPC 配置。启用服务时，本地配置回调被调用一次，拒绝后回收接收区
    @return 符合预期返回 0，否则返回 1
    */
    static int legacyLocal();

    /** 实际 IPC 接收区。拒绝 16451 字节块，真实创建两个 16453 字节块，有效容量 16441 字节。收尾后线程数及块数恢复
    @return 符合预期返回 0，否则返回 1
    */
    static int receiver();

    /** 配置冻结与重配。非法配置被拒绝，初始化后配置被冻结，收尾后允许重新配置
    @return 符合预期返回 0，否则返回 1
    */
    static int configFreeze();

    /** 网络任务配置副本。更改调用方原配置后，任务仍执行构造时的回调并报告原错误
    @return 符合预期返回 0，否则返回 1
    */
    static int taskCopy();

    /** 连接提供本次测试就绪租约的本机父进程，在 TLS 就绪后延迟提交产品证明
    @param [in] pidText 测试网关的十进制进程号
    @param [in] expectAccepted true 要求收到授权回应，false 要求对端关闭
    @return 观察行为符合预期时返回 0
    */
    static int authClient(const char* pidText, bool expectAccepted);

};

#include "NetServerConfigurationTest.inl"