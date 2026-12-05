#pragma once
#include "CSystem/CSystemAPI.h"
#include "NetPeer/NetPeerAPI.h"
#include "LibuvTcp/LibuvTcpAPI.h"
#include "NetSender/NetSenderServerLease.h"
#include "../../NetGatewayTest/NetGatewayTest/NetFileIoTest.h"

// 在隔离身份用例中模拟两个创建者竞争，只跟踪本进程取得的暂存文件。
class NetServerIdentityTestSystem : public CSystem
{
public:
    /** 检查文件是否存在，模拟一次竞争者发布目标之前的查询
    @param [in] path 本次同步查询借用的文件路径
    @return 未发布的模拟目标返回 false，其余返回真实文件状态
    */
    static bool fileExists(const std::wstring& path);

    /** 记录由用例取得的暂存路径并执行真实的排他安装
    @param [in] source,destination 本次同步操作的暂存路径、目标路径
    @return 操作系统是否成功安装目标文件
    */
    static bool installFileIfAbsent(const std::wstring& source, const std::wstring& destination);

    /** 对本次暂存文件模拟删除失败，其余文件使用系统实现
    @param [in] path 本次同步调用借用的待删除文件路径
    @param [out] error 可空，非空时接收系统错误码
    @return 文件删除成功返回 true
    */
    static bool deleteFile(const std::wstring& path, uint32_t* error = nullptr);
};

// 仅测试宿主使用。沿用正式系统后端，按用例隔离本机租约并独立观察 READY 时段。
class NetServerLifetimeSystem : public CSystem
{
public:
    /** 模拟另一启动者先安装身份、本次临时文件暂不能清理，检查失败及同一目录的重试
    @param [in] args 仅含已校验的回环参数和本轮独有目录，其中已保存本轮测试根签发的身份
    @param [in] directory 与参数对应的独占身份目录
    @return 错误得到报告、本次临时文件可回收且赢家身份仍可启动时为 true
    */
    static bool verifyIdentityCleanup(const std::vector<std::string>& args, const std::string& directory);

    /** 监督等待直接沿用系统休眠，同时记录非默认的轮询间隔是否实际使用
    @param [in] milliseconds 本次监督循环算出的等待毫秒数
    */
    static void Sleep(long long milliseconds);

    /** 记录网关执行者选定的等待时长并执行系统精确休眠
    @param [in] milliseconds 无事件源或缓存收尾时的实际等待毫秒数
    */
    static void sleepPrecise(uint32_t milliseconds);

    /** 返回本用例排他创建的控制根，不允许回退正式部署目录
    @return 尚未创建隔离目录时为空，否则为绝对路径
    */
    static std::string sharedApplicationDataDirectory();

public:
    // 唯一生命周期线程是否实际传入本用例设置的 17 毫秒监督间隔。
    static bool m_observedLifecycleWait;
    // 网关执行者实际调用精确休眠时的毫秒数，初值表示尚未观察到调用。
    static std::atomic<uint32_t> m_lastPreciseWaitMs;
    // 生命周期线程最近一次成功发布 READY 时观察到的已登记线程数，初值为零。
    static int32_t m_readyThreads;
    // 最近一次向真实隔离租约发出替换请求时使用的毫秒期限，初值表示尚未请求替换。
    static uint32_t m_lastReplacementWaitMs;
};

// 只在生命周期宿主替换租约调用，底层仍使用正式共享原子存储。
class NetServerLifetimeLease : public NetSenderServerLease
{
public:
    /** 在独占测试目录取得正式租约并观察替换期限
    @param [in] replace 是否请求替换当前实例
    @param [in] timeoutMs 等待毫秒数，沿用正式接口范围
    @return 正式取得、复用或错误结果
    */
    int32_t acquire(bool replace, uint32_t timeoutMs);
    /** 按同一测试作用域申请并交付真实存活实例的复用标志。 */
    int32_t acquire(bool replace, uint32_t timeoutMs, bool& existing);

    /** 记录正式租约的释放结果，空视图不算释放过所有者
    @return 正式释放并关闭视图成功时true
    */
    bool release();

    /** 发布或撤销真实就绪状态，故障用例只拒绝第一次撤销
    @param [in] ready 要发布的状态
    @return 正式更新成功且本轮未注入失败时true
    */
    bool setReady(bool ready);

    /** 查询真实停止状态，故障用例暂时移开本视图句柄后调用原入口
    @param [out] requested 正式查询成功时写入是否请求停止
    @return 正式查询成功时true，视图无效时false
    */
    bool stopRequested(bool& requested);

    /** 供资源预检独立核对是否对旧所有者发出了停止请求
    @return 0继续运行、1停止、-1查询错误
    */
    int32_t stopState();
};

// 所有生命周期宿主翻译单元使用同一种测试租约成员，避免类布局不一致。
#define NetSenderServerLease NetServerLifetimeLease
#include "../../NetServerManager/NetServerManager/NetServerManager.h"
#undef NetSenderServerLease

// 故障子进程使用真实回环宿主，只替换一次等待结果并把运输关闭保持到监督完成观察。
class NetServerLifetimeTcp : public LibuvTcp
{
public:
    // 实际传给 Libuv 事件循环的最近一次等待毫秒数。
    static std::atomic<uint32_t> m_lastEventWaitMs;

public:
    /** 按用例在工作者首次等待时报告错误，或在租约就绪后由工作者发出 SIGTERM，其余等待交给 Libuv
    @param [in] instance,observed,timeoutMs 执行循环、代次及最长等待毫秒
    @return 故障模式为负数，其他模式为真实等待结果
    */
    static int32_t hostLoopWait(void* instance, uint64_t observed, uint32_t timeoutMs);

    /** 在真实运输开始关闭时通知主线程；最多等五秒后继续释放
    @param [in] instance 本代测试运输
    @return 真实宿主关闭结果
    */
    static int32_t hostShutdown(void* instance);
};

// 由网关任务独占的文件后端，直到执行者实际进行一次收尾等待才释放。
class NetServerFixtureFileBackend : public NetFileIoTestBackend
{
public:
    /** 记录停止并开始独立观察其后的收尾等待
    */
    void stop() override;

    /** 查询执行者是否已经按收尾流程等待过
    @return 已经停止且其后观察到精确休眠时返回 true
    */
    bool done() const override;
};

// 由回环用例持有至两个套接字关闭，累计监听端和拨号端实际交付的连接通知。
class NetServerFixtureSocketObserver : public NetHostSocketListener
{
public:
    /** 从零条连接通知开始观察本轮套接字
    */
    NetServerFixtureSocketObserver();

    /** 统计已接到的有效连接通知
    @param [in] peer 所属套接字分配的非零连接号
    */
    void onConnected(uint64_t peer) override;

    /** 接收宿主交付的数据，本连接建立用例不保留正文
    @param [in] peer 所属套接字的连接号
    @param [in] data,size 借用至回调返回的正文及字节数
    */
    void onData(uint64_t peer, const uint8_t* data, uint32_t size) override;

    /** 接收可写通知，本用例没有待提交的数据
    @param [in] peer 所属套接字的连接号
    */
    void onWritable(uint64_t peer) override;

    /** 接收连接终态，保持已观察到的累计连接数
    @param [in] peer 已结束的连接号
    @param [in] reason,detail 归一化的关闭结果和原始宿主诊断码
    */
    void onClosed(uint64_t peer, int32_t reason, int32_t detail) override;

public:
    // 监听端和拨号端共用此观察者，各自建立连接时各计一次。
    uint32_t m_connected;
};