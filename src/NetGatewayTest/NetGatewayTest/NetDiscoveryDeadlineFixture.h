#pragma once
#include "NetInterfaceTlsTestCases.h"
#include "../../NetServerManager/NetServerManager/NetGatewayAuthority.h"
#include "../../NetPeer/NetPeer/src/NetGatewayDiscoveryState.h"
#include "../../NetPeer/NetPeer/src/NetGatewayDirectoryStoreState.h"
#include "../../NetPeer/NetPeer/src/NetHostSocketState.h"
#include "../../NetPeer/NetPeer/src/NetLinkTransportState.h"
#include "../../NetPeer/NetPeer/src/NetRelayTransportState.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#endif

// 以下成员指针类型只用于测试翻译单元，不改变生产类定义或对象所有权。
template<class Subject> using NetDiscoveryDeadlineStateMember = NetGatewayDiscoveryState* Subject::*;
template<class Subject> using NetDiscoveryDeadlineReadyMember = void (Subject::*)(uint64_t, const NetInterfaceLinkPeer&);
template<class Subject> using NetDiscoveryDeadlineControlMember = bool (Subject::*)(uint64_t, const NetInterfaceFrame&);
template<class Subject> using NetDiscoveryDeadlineRecordMember = bool (Subject::*)(uint64_t, const NetInterfaceTunnelRecord&);
template<class Subject> using NetDiscoveryDeadlineClosedMember = void (Subject::*)(uint64_t, int32_t);
typedef NetLinkTransportState* NetLinkTransport::*NetDiscoveryDeadlineLinkMember;
typedef NetRelayTransportState* NetRelayTransport::*NetDiscoveryDeadlineRelayMember;
typedef NetHostSocketState* NetHostSocket::*NetDiscoveryDeadlineHostMember;
typedef NetGatewayDirectoryStoreState* NetGatewayDirectoryStore::*NetDiscoveryDeadlineCacheMember;

// 区分发现器的State成员地址
template<class Subject>
struct NetDiscoveryDeadlineStateTag
{
    typedef NetDiscoveryDeadlineStateMember<Subject> Type;
};

// 区分发现器的Ready成员地址
template<class Subject>
struct NetDiscoveryDeadlineReadyTag
{
    typedef NetDiscoveryDeadlineReadyMember<Subject> Type;
};

// 区分发现器的Control成员地址
template<class Subject>
struct NetDiscoveryDeadlineControlTag
{
    typedef NetDiscoveryDeadlineControlMember<Subject> Type;
};

// 区分发现器的Record成员地址
template<class Subject>
struct NetDiscoveryDeadlineRecordTag
{
    typedef NetDiscoveryDeadlineRecordMember<Subject> Type;
};

// 区分发现器的Closed成员地址
template<class Subject>
struct NetDiscoveryDeadlineClosedTag
{
    typedef NetDiscoveryDeadlineClosedMember<Subject> Type;
};

// 区分Link对象的状态成员地址
struct NetDiscoveryDeadlineLinkTag
{
    typedef NetDiscoveryDeadlineLinkMember Type;
};

// 区分Relay对象的状态成员地址
struct NetDiscoveryDeadlineRelayTag
{
    typedef NetDiscoveryDeadlineRelayMember Type;
};

// 区分Host对象的状态成员地址
struct NetDiscoveryDeadlineHostTag
{
    typedef NetDiscoveryDeadlineHostMember Type;
};

// 区分Cache对象的状态成员地址
struct NetDiscoveryDeadlineCacheTag
{
    typedef NetDiscoveryDeadlineCacheMember Type;
};

// 测试标签各自拥有成员定位槽，不改变生产类的可见性或布局
template<class Tag>
class NetDiscoveryDeadlineSlot
{
public:
    /** 获取本标签的定位槽，函数局部初始化避免跨翻译单元初始化顺序依赖
    @return 测试拥有的成员指针引用，显式登记前为空
    */
    static typename Tag::Type& value();
};

// 显式实例化只登记编译期指定的成员地址，不创建或修改生产对象
template<class Tag, class MemberType, MemberType Member>
struct NetDiscoveryDeadlineAccess
{
public:
    // 显式实例化时登记的成员地址，使用者仍须自行保证被测对象寿命
    static const MemberType m_member;
};

/** 返回已经登记的白盒成员定位符，未登记时抛出可报告的测试失败
@param [in] tag 区分目标成员的无状态标签
@return 成员指针，不转移被测对象或其状态的所有权
*/
template<class Tag>
typename Tag::Type netDiscoveryDeadlineMember(Tag tag);

/** 校验场景条件，失败时抛出携带原因的runtime_error
@param [in] condition 必须满足的条件
@param [in] message 失败原因，抛出时复制进异常对象
*/
void NetDiscoveryDeadlineRequire(bool condition, const char* message);
/** 读取真实单调时钟，不受源码副本的可控发现时钟影响
@return 当前单调毫秒数
*/
uint64_t NetDiscoveryDeadlineNow();

// 只复制真实运输输出，严格服从读暂停，不解析或制造管理成功状态。
class NetDiscoveryDeadlineWire
{
public:
    /** 初始化未连接、未暂停且没有回调的字节端点
    */
    NetDiscoveryDeadlineWire();

    /** 绑定借用的字节端点及观察回调，不分配实例
    @param [in] context 本场景拥有的NetDiscoveryDeadlineWire
    @param [in] observer 回调观察者，不转移所有权
    @param [in] connected 已连接回调
    @param [in] data 收到字节回调
    @param [in] writable 可写回调
    @param [in] closed 关闭回调
    @param [out] instance 返回context指向的借用端点
    @return 0，创建成功
    */
    static int32_t create(void* context, void* observer, NetHostConnected connected, NetHostData data,
        NetHostWritable writable, NetHostClosed closed, void** instance);

    /** 将字节端点置为活动；本测试不打开操作系统监听端口
    @param [in] instance 借用的字节端点
    @param [in] address 宿主接口地址，本实现不使用
    @param [in] port 宿主接口端口，本实现不使用
    @param [in] backlog 宿主接口积压数，本实现不使用
    @return 0，设置成功
    */
    static int32_t listen(void* instance, const char* address, uint32_t port, uint32_t backlog);

    /** 将字节端点置为活动并返回场景唯一的连接编号
    @param [in] instance 借用的字节端点
    @param [in] address 宿主接口地址，本实现不使用
    @param [in] port 宿主接口端口，本实现不使用
    @param [out] peer 返回连接编号1
    @return 0，设置成功
    */
    static int32_t connect(void* instance, const char* address, uint32_t port, uint64_t* peer);

    /** 查询端点是否仍有活动连接，不主动分发回调
    @param [in] instance 借用的字节端点
    @return 活动为1，否则为0
    */
    static int32_t poll(void* instance);

    /** 复制真实链路输出的密文字节，等待场景传给对端
    @param [in] instance 借用的字节端点
    @param [in] peer 宿主接口连接编号，本实现只有一个连接
    @param [in] bytes 本次输出字节，仅本次调用借用
    @param [in] size 输出字节数，0表示空写入
    @return 活动端点返回0，已关闭返回-1
    */
    static int32_t write(void* instance, uint64_t peer, const uint8_t* bytes, uint32_t size);

    /** 保存读暂停标记，交付字节时服从该标记
    @param [in] instance 借用的字节端点
    @param [in] peer 宿主接口连接编号，本实现只有一个连接
    @param [in] paused 非0暂停，0恢复
    @return 0，设置成功
    */
    static int32_t pause(void* instance, uint64_t peer, int32_t paused);

    /** 计数关闭调用，首次活动关闭时分发真实运输关闭回调
    @param [in] instance 借用的字节端点
    @param [in] peer 回传给观察者的连接编号
    @param [in] reason 回传给观察者的关闭原因
    @return 0，关闭调用完成
    */
    static int32_t close(void* instance, uint64_t peer, int32_t reason);

    /** 若端点活动则以连接1和原因0执行关闭
    @param [in] instance 借用的字节端点
    @return 0，关闭调用完成
    */
    static int32_t shutdown(void* instance);

    /** 记录宿主释放借用端点的次数；端点仍由场景持有
    @param [in] instance 借用的字节端点
    @return 0，释放回调完成
    */
    static int32_t destroy(void* instance);

    /** 返回场景固定的逻辑端口
    @param [in] instance 宿主接口实例，本实现不使用
    @return 9500，不代表操作系统实际监听端口
    */
    static uint32_t port(void* instance);

    /** 查询场景唯一连接是否活动
    @param [in] instance 借用的字节端点
    @return 活动为1，否则为0
    */
    static uint32_t peers(void* instance);

    /** 创建绑定本端点的宿主函数表，熵仍使用真实系统随机源
    @return 借用本对象的函数表，使用期间本对象必须存活
    */
    NetHostFunctions functions();
public:
    // 运输层借用的回调观察者。
    void* m_observer;
    // 已连接回调，由场景显式交付。
    NetHostConnected m_connected;
    // 收到字节回调，交付真实对端密文。
    NetHostData m_data;
    // 运输层提供的可写回调，本场景不主动触发。
    NetHostWritable m_writable;
    // 首次活动关闭时触发的回调。
    NetHostClosed m_closed;
    // 已接受、尚未交付给对端的真实输出。
    std::vector<uint8_t> m_output;
    // 当前借用端点是否活动。
    bool m_live;
    // 运输层要求暂停输入交付的标记。
    bool m_paused;
    // close被调用的总次数，用于检验单次关闭。
    uint32_t m_closes;
    // destroy被调用的总次数，用于检验单次释放。
    uint32_t m_destroys;
};

/** 给未启动链路绑定本场景的字节宿主，已启动则抛出异常
@param [in,out] link 尚未启动的真实管理链路
@param [in,out] wire 借用的字节宿主，必须活到链路停止
*/
void NetDiscoveryDeadlineBindWire(NetLinkTransport& link, NetDiscoveryDeadlineWire& wire);
/** 取得真实缓存状态供回归断言读取
@param [in] cache 场景使用的真实目录缓存
@return 借用状态引用，与cache同生命周期
*/
NetGatewayDirectoryStoreState& NetDiscoveryDeadlineCacheState(NetGatewayDirectoryStore& cache);
/** 端点活动且未暂停时交付至多1024字节真实密文，并移除已交付输出
@param [in,out] from 输出密文的端点
@param [in,out] to 接收密文的端点
*/
void NetDiscoveryDeadlineTransfer(NetDiscoveryDeadlineWire& from, NetDiscoveryDeadlineWire& to);

// 验证节点侧收到的真实TLS身份与发现请求，不制造成功状态。
class NetDiscoveryDeadlineServerListener : public NetLinkTransportListener
{
public:
    /** 初始化请求列表、就绪计数和协议异常标记
    */
    NetDiscoveryDeadlineServerListener();

    /** 记录已认证连接并检查唯一客户端身份
    @param [in] peer 已认证连接编号，应为1
    @param [in] identity 真实链路认证出的对端身份
    */
    void onLinkReady(uint64_t peer, const NetInterfaceLinkPeer& identity) override;
    /** 校验发现请求字段并保存实际请求编号
    @param [in] peer 管理帧所属连接，应为1
    @param [in] frame 真实链路解码的管理帧，仅本次回调借用
    @return true，消费帧；字段异常记录在m_invalid中
    */
    bool onLinkControl(uint64_t peer, const NetInterfaceFrame& frame) override;
    /** 将不应到达的数据帧记录为协议异常
    @param [in] peer 数据帧所属连接，本实现不使用
    @param [in] frame 本次收到的数据帧，本实现不使用内容
    @return true，消费意外的数据帧
    */
    bool onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& frame) override;
    /** 接受节点侧关闭通知，不改变场景断言状态
    @param [in] peer 关闭连接编号，本实现不使用
    @param [in] reason 关闭原因，本实现不使用
    */
    void onLinkClosed(uint64_t peer, int32_t reason) override;
public:
    // 按真实接收顺序保存的发现请求编号。
    std::vector<uint64_t> m_requests;
    // 节点收到的认证完成回调次数。
    uint32_t m_ready;
    // 是否收到不符合本场景协议预期的身份或帧。
    bool m_invalid;
};

// 读取缓存期间拥有文件句柄，异常展开时同样尝试关闭。
class NetDiscoveryDeadlineReadHandle
{
public:
    /** 接管打开结果，不复制或验证句柄
    @param [in] value 文件句柄，-1表示打开失败
    */
    explicit NetDiscoveryDeadlineReadHandle(intptr_t value);

    /** 关闭剩余句柄；关闭失败仅报告，不抛出异常
    */
    ~NetDiscoveryDeadlineReadHandle();
public:
    // 拥有的文件句柄；显式关闭后由文件API改为-1。
    intptr_t m_value;
};

// 用真实文件API独占创建缓存路径，生命周期内只删除自身创建的文件。
class NetDiscoveryDeadlineCacheFile
{
public:
    /** 在系统临时目录独占创建随机缓存文件，失败时抛出异常
    */
    NetDiscoveryDeadlineCacheFile();

    /** 删除仍归本对象所有的缓存文件，失败仅报告
    */
    ~NetDiscoveryDeadlineCacheFile();

    /** 删除拥有的缓存文件并清除所有权，失败时抛出异常
    */
    void remove();

    /** 读取完整缓存并验证文件长度及每次实际读取量
    @return 缓存原始字节；打开、读取或关闭失败时抛出异常
    */
    std::string read() const;
public:
    // UTF8独占缓存路径，存活期间供真实缓存后端借用。
    std::string m_path;
    // 文件仍归本对象所有且需要在退出时删除。
    bool m_owned;
};

// 串联真实发现器、TLS、管理链路和缓存后端，仅字节交付与时钟由场景控制。
template<class Subject> class NetDiscoveryDeadlineFixture : public NetLinkTransportListener
{
public:
    /** 绑定被测发现器并建立不超过5秒的场景期限
    @param [in,out] input 被测发现器，必须比本夹具先构造后析构
    @param [in] totalDeadline 整组测试的真实单调毫秒截止点
    */
    NetDiscoveryDeadlineFixture(Subject& input, uint64_t totalDeadline);

    /** 异常展开时仍排空真实发现器和缓存，再关闭节点链路
    */
    ~NetDiscoveryDeadlineFixture();

    /** 校验真实单调时钟仍早于场景期限，超时抛出异常
    */
    void checkTime() const;
    /** 将真实认证完成通知转交被测发现器
    @param [in] peer 已认证连接编号
    @param [in] identity 本次认证出的对端身份
    */
    void onLinkReady(uint64_t peer, const NetInterfaceLinkPeer& identity) override;
    /** 计数真实解码的管理帧并转交被测发现器
    @param [in] peer 管理帧所属连接
    @param [in] frame 本次管理帧，仅本次回调借用
    @return 被测发现器返回的消费结果
    */
    bool onLinkControl(uint64_t peer, const NetInterfaceFrame& frame) override;
    /** 将真实解码的数据帧转交被测发现器
    @param [in] peer 数据帧所属连接
    @param [in] frame 本次数据帧，仅本次回调借用
    @return 被测发现器返回的消费结果
    */
    bool onLinkRecord(uint64_t peer, const NetInterfaceTunnelRecord& frame) override;
    /** 记录关闭次数和原因后转交被测发现器
    @param [in] peer 关闭连接编号
    @param [in] value 真实关闭原因
    */
    void onLinkClosed(uint64_t peer, int32_t value) override;
    /** 启动节点和客户端真实链路，随后交付双方字节端点连接事件
    @param [in] node 节点身份和TLS配置，底层借用内容须活到停止
    */
    void start(const NetInterfaceLinkOptions& node);

    /** 在期限内推进双方真实链路，并交付服从读暂停的密文字节
    */
    void advance();

    /** 等待指定数量的真实发现请求，并验证连续编号和认证次数
    @param [in] count 预期累计请求数，场景使用1或2
    */
    void request(uint32_t count);

    /** 经真实节点链路编码并发送单节点目录应答
    @param [in] nodeName 证书对应的节点名称，必须适合目录名称字段
    @param [in] port 应答目录中的节点端口
    */
    void respond(const char* nodeName, uint32_t port);

    /** 在期限内排空发现器、关闭节点，验证宿主释放次数并删除缓存
    */
    void stop();
public:
    // 借用的真实或仅替换发现时钟的被测发现器。
    Subject& m_subject;
    // 借用的发现状态，生命周期与m_subject一致。
    NetGatewayDiscoveryState& m_state;
    // 场景独占拥有的真实缓存文件。
    NetDiscoveryDeadlineCacheFile m_file;
    // 发现客户端链路借用的字节端点。
    NetDiscoveryDeadlineWire m_clientWire;
    // 节点链路借用的字节端点。
    NetDiscoveryDeadlineWire m_serverWire;
    // 节点侧真实请求和身份的验证器。
    NetDiscoveryDeadlineServerListener m_listener;
    // 场景拥有的真实节点管理链路。
    NetLinkTransport m_server;
    // 真实单调毫秒截止点，不使用可控发现时钟。
    uint64_t m_deadline;
    // 客户端实际解码并分派的管理帧次数。
    uint32_t m_controls;
    // 客户端实际分派的关闭回调次数。
    uint32_t m_closes;
    // 最近一次客户端关闭原因，初始NI_READY。
    int32_t m_reason;
};

/** 经真实TLS捕获目录应答，验证指定发现期限边界及缓存不变性
@param [in] node 节点身份和TLS配置，借用内容须活到场景结束
@param [in] boundary -1验证截止前，0验证截止当时，1验证截止后
@param [in,out] clock 可控发现时钟；nullptr表示当前SDK和真实时间迟到场景
@param [in] totalDeadline 整组测试的真实单调毫秒截止点
*/
template<class Subject> void NetDiscoveryDeadlineScenario(const NetInterfaceLinkOptions& node, int boundary,
    uint64_t* clock, uint64_t totalDeadline);

// 仅显式实例化被测类的五个成员访问器，不修改生产接口。
#define NET_DISCOVERY_DEADLINE_ACCESS(Subject) \
    template struct NetDiscoveryDeadlineAccess<NetDiscoveryDeadlineStateTag<Subject>, NetDiscoveryDeadlineStateMember<Subject>, &Subject::m_state>; \
    template struct NetDiscoveryDeadlineAccess<NetDiscoveryDeadlineReadyTag<Subject>, NetDiscoveryDeadlineReadyMember<Subject>, &Subject::onLinkReady>; \
    template struct NetDiscoveryDeadlineAccess<NetDiscoveryDeadlineControlTag<Subject>, NetDiscoveryDeadlineControlMember<Subject>, &Subject::onLinkControl>; \
    template struct NetDiscoveryDeadlineAccess<NetDiscoveryDeadlineRecordTag<Subject>, NetDiscoveryDeadlineRecordMember<Subject>, &Subject::onLinkRecord>; \
    template struct NetDiscoveryDeadlineAccess<NetDiscoveryDeadlineClosedTag<Subject>, NetDiscoveryDeadlineClosedMember<Subject>, &Subject::onLinkClosed>;

#include "NetDiscoveryDeadlineFixture.inl"