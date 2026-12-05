#pragma once
#ifdef _WIN32
#define _NetSenderAPI
#endif
#include "NetSender/NetSenderDesktopBackend.h"
#include "NetSender/NetSenderLocal.h"
#include "NetSender/NetSenderLink.h"
#include "NetSender/NetSenderGatewayLaunch.h"
#include "CSystem/CSystemAPI.h"
#include <functional>
#include <memory>
#include <stdexcept>

// 一条受控运输的边界输入和调用轨迹；所有实例拥有独立状态
struct SenderWaitingScript
{
    /** 初始化无限等待许可和握手的场景 */
    SenderWaitingScript();
    // 配置、取得许可、查询许可、物理创建和底层poll各自消耗的毫秒
    uint64_t m_configAdvance, m_acquireAdvance, m_permitAdvance, m_connectAdvance, m_pollAdvance;
    // 许可及TLS可以就绪的绝对时刻，UINT64_MAX表示未放行
    uint64_t m_permitAt, m_tlsAt;
    // 许可失败可注入明确负值，正常为NI_OK
    int32_t m_permitResult;
    // 独立实例固定目标PID
    uint32_t m_pid;
    // 各边界实际执行次数
    uint32_t m_configures, m_acquires, m_queries, m_connects, m_business, m_prepares;
};

// 可控时钟只供改名编译的Adapter读取，未替换真实协议库时钟
class SenderWaitingClock
{
public:
    /** 返回本例受控绝对毫秒
    @return 当前脚本时刻
    */
    static uint64_t monotonicMilliseconds();
};

// 保留真实执行者提示，同时记录Adapter提交的等待参数
class SenderWaitingExecution
{
public:
    /** 记录并转交一次进展提示 */
    static void progress();
    /** 记录精确剩余量并转交真实执行者
    @param [in] expires,now 生产Adapter实际提交的截止和当前时刻
    */
    static void deadline(uint64_t expires, uint64_t now);
};

// 固定许可只借用创建它的场景，避免两个实例串用状态
class SenderWaitingPermit
{
public:
    /** 固定本例脚本
    @param [in,out] script 生命周期覆盖许可
    */
    explicit SenderWaitingPermit(SenderWaitingScript& script);
    /** 在脚本指定时刻发布原固定PID
    @param [out] pid 仅成功时非零
    @return NI_READY、NI_OK或脚本指定错误
    */
    int32_t ready(uint32_t& pid);
private:
    // 本许可独占关联的场景
    SenderWaitingScript* m_script;
};

// 替换启动边界，不启动真实进程；真实进程覆盖保留在ClientManagerTest
class SenderWaitingLaunch
{
public:
    /** 为当前接纳调用捕获固定脚本
    @param [out] permit 新的脚本许可
    @return NI_OK
    */
    static int32_t acquire(std::shared_ptr<SenderWaitingPermit>& permit);
    /** 推进空的启动监视集合。 */
    static void advance();
};

// 底层Local边界仍继承实际类型，因此生产配置回调保持原签名
class SenderWaitingLocal : public NetSenderLocal
{
public:
    /** 绑定当前脚本及真实但停用的收件箱
    @param [in,out] inbox 本例收件箱
    */
    explicit SenderWaitingLocal(NetSenderLocalInbox& inbox);
    /** 收尾仍交给实际Adapter；基类无启动资源 */
    ~SenderWaitingLocal();
    /** 记录监听者，不生成物理peer
    @param [in] options 本例TLS输入
    @param [in,out] listener 真实Adapter监听者
    @return NI_OK
    */
    int32_t prepareConnect(const NetInterfaceTlsOptions& options, NetSenderLocalListener* listener);
    /** 按脚本创建一个物理连接号
    @param [in] pid 生产Adapter发现的PID
    @param [out] peer 固定物理号41
    @return NI_OK，错误PID为NI_INVALID_ARGUMENT
    */
    int32_t connectPrepared(int32_t pid, uint64_t& peer);
    /** 通过真实监听接口交付脚本ready或closed
    @return 尚未关闭时true
    */
    bool poll();
    /** 查询本边界是否正在交付回调
    @return 是否位于poll
    */
    bool polling() const;
    /** 记录首次关闭并在回调返回后交付
    @param [in] peer,reason 物理号及关闭原因
    */
    void close(uint64_t peer, int32_t reason);
    /** 请求取消，poll内部延后交付 */
    void shutdown();
    /** 记录业务方法调用以检测waiting泄漏
    @param [in] peer,frame 仅用于保持真实接口形状
    @return NI_OK
    */
    int32_t send(uint64_t peer, const NetInterfaceFrame& frame);
    /** 记录压缩方法调用
    @param [in] peer,types,count,negotiated 只保持接口形状
    @return NI_OK
    */
    int32_t configureCompression(uint64_t peer, const uint32_t* types, uint32_t count, bool negotiated);
    /** 记录紧凑模式调用
    @param [in] peer,enabled 只保持接口形状
    @return NI_OK
    */
    int32_t configureCompact(uint64_t peer, bool enabled);
    /** 记录输出查询
    @param [in] peer 只保持接口形状
    @return NI_OK
    */
    int32_t outputState(uint64_t peer) const;
private:
    /** 仅在已有物理号且关闭未通知时交付终态 */
    void finish();
    // 本实例对应脚本与借用监听者
    SenderWaitingScript* m_script;
    NetSenderLocalListener* m_listener;
    // 物理连接、ready交付、关闭及回调状态
    bool m_connected, m_ready, m_closed, m_notified, m_polling;
    // 首次关闭原因
    int32_t m_reason;
};

// Link边界保持真实配置参数类型，记录管理连接的独立回调
class SenderWaitingLink : public NetSenderLink
{
public:
    /** 固定当前脚本
    @param [in,out] inbox 本例收件箱
    */
    explicit SenderWaitingLink(NetSenderLocalInbox& inbox);
    /** 无真实已启动资源 */
    ~SenderWaitingLink();
    /** 保存真实Adapter监听者
    @param [in] options 管理TLS输入
    @param [in,out] listener 借用至停止
    @return NI_OK
    */
    int32_t prepareConnect(const NetInterfaceLinkOptions& options, NetLinkTransportListener* listener);
    /** 创建受控物理号41
    @param [in] pid 实际Adapter发现的目标
    @param [out] peer 成功为41
    @return NI_OK或PID错误
    */
    int32_t connectPrepared(int32_t pid, uint64_t& peer);
    /** 通过公开监听者推进ready/closed
    @return 尚未关闭时true
    */
    bool poll();
    /** 保存首次关闭原因
    @param [in] peer,reason 物理号及原因
    */
    void close(uint64_t peer, int32_t reason);
    /** 请求取消并延后回调内终态 */
    void shutdown();
    /** 记录管理帧调用
    @param [in] peer,frame 只保持接口形状
    @return NI_OK
    */
    int32_t sendControl(uint64_t peer, const NetInterfaceFrame& frame);
    /** 记录记录发送调用
    @param [in] peer,record 只保持接口形状
    @return NI_OK
    */
    int32_t sendRecord(uint64_t peer, const NetInterfaceTunnelRecord& record);
    /** 记录输出查询
    @param [in] peer 只保持接口形状
    @return NI_OK
    */
    int32_t outputState(uint64_t peer) const;
private:
    /** 仅交付一次实际物理关闭 */
    void finish();
    // 本实例脚本及真实Adapter借用监听者
    SenderWaitingScript* m_script;
    NetLinkTransportListener* m_listener;
    // 物理创建、ready交付、关闭及回调状态
    bool m_connected, m_ready, m_closed, m_notified, m_polling;
    // 首次关闭原因
    int32_t m_reason;
};

// 同时观察两种公开Adapter；只核对对外事件，不读取生产私有成员
class SenderWaitingObserver : public NetTransportListener, public NetLinkTransportListener
{
public:
    /** 清空观察 */
    SenderWaitingObserver();
    /** 核对唯一逻辑peer
    @param [in] peer 对外代次
    */
    void onReady(uint64_t peer);
    /** 本组不应交付任何业务帧
    @param [in] peer,frame 实际回调
    @return true
    */
    bool onFrame(uint64_t peer, const NetInterfaceFrame& frame);
    /** 保存唯一原因及detail
    @param [in] peer,reason,detail 实际终态
    */
    void onClosed(uint64_t peer, int32_t reason, int32_t detail);
    /** 转交同一ready判定
    @param [in] peer,identity 实际管理回调
    */
    void onLinkReady(uint64_t peer, const NetInterfaceLinkPeer& identity);
    /** 本组不应交付管理帧
    @param [in] peer,frame 实际回调
    @return true
    */
    bool onLinkControl(uint64_t peer, const NetInterfaceFrame& frame);
    /** 本组不应交付业务记录
    @param [in] peer,record 实际回调
    @return true
    */
    bool onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& record);
    /** 转交同一closed判定
    @param [in] peer,reason 管理终态
    */
    void onLinkClosed(uint64_t peer, int32_t reason);
    // 真实对外通知计数及原因
    uint32_t m_ready, m_closed;
    int32_t m_reason;
    // 发生错误代次、重复通知或意外业务回调
    bool m_bad;
};

// 一个测试实例拥有自己的脚本、收件箱和对外观察；Adapter先于监听者析构
class SenderWaitingCase
{
public:
    /** 创建所选运输
    @param [in] service true管理运输，false直连运输
    */
    explicit SenderWaitingCase(bool service);
    /** 先停止运输，再释放借用资源 */
    ~SenderWaitingCase();
    /** 通过实际公开connect接纳100毫秒期限
    @return 实际生产返回码
    */
    int32_t connect();
    /** 推进所选公开运输
    @return 实际运行状态
    */
    bool poll();
    /** 取消当前连接，Direct允许指定首次原因
    @param [in] reason 首次关闭原因，Service固定为取消
    */
    void cancel(int32_t reason = NI_CANCELLED);
    /** 验证等待阶段重复接纳、业务发送和查询均拒绝且不触及底层 */
    void rejectWhileWaiting();
    // 场景输入与轨迹
    SenderWaitingScript m_script;
    // 独立收件箱和对外观察
    NetSenderLocalInbox m_inbox;
    SenderWaitingObserver m_observer;
    // 对外接纳代次
    uint64_t m_peer;
private:
    // 所选实际Adapter的多态拥有者
    std::unique_ptr<NetClientChannel> m_direct;
    std::unique_ptr<NetGatewayTransport> m_service;
};

/** 精确测试两个当前Adapter的固定截止、取消、等待提示和双实例隔离
@return 所有输入场景符合独立预期时0；失败抛出普通测试异常
*/
int SenderWaitingBoundaries();