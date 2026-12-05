#pragma once
#include "NetSenderTestMembers.h"
#include "NetSender/NetSenderAPI.h"
#include <atomic>
#include <string>
#include <utility>
#include <vector>

// 借用同一个观察者的两套旧接收接口，从 ProcessWork 公开基类进入各自的分发函数。
class SenderLegacyObserver : public ClientReceiveCallback, public ServerReceiveCallback
{
public:
    /** 记录每个业务回调实际收到的消息种类、两项标识及完整正文
    */
    SenderLegacyObserver();

    /** 接收服务标识与客户端初始化应答的正文
    @param [in] server 服务端标识
    @param [in] bytes 二进制正文，仅借用至本次调用返回
    @param [in] size 正文长度，单位字节
    */
    virtual void clientInitResponse(int32_t server, const char* bytes, int32_t size);

    /** 接收服务器发给客户端的带标识消息
    @param [in] server 服务端标识
    @param [in] bytes 二进制正文，仅借用至本次调用返回
    @param [in] size 正文长度，单位字节
    */
    virtual void ServerMessage(int32_t server, const char* bytes, int32_t size);

    /** 接收连接号、客户端 PID 及初始化正文
    @param [in] connection 连接号
    @param [in] client 客户端进程号
    @param [in] bytes 二进制正文，仅借用至本次调用返回
    @param [in] size 正文长度，单位字节
    */
    virtual void clientInit(int32_t connection, int32_t client, const char* bytes, int32_t size);

    /** 接收服务端初始化结果
    @param [in] bytes 二进制正文，仅借用至本次调用返回
    @param [in] size 正文长度，单位字节
    */
    virtual void serverInitResponse(const char* bytes, int32_t size);

    /** 接收客户端发给服务器的带双标识消息
    @param [in] connection 连接号
    @param [in] client 客户端进程号
    @param [in] bytes 二进制正文，仅借用至本次调用返回
    @param [in] size 正文长度，单位字节
    */
    virtual void ClientMessage(int32_t connection, int32_t client, const char* bytes, int32_t size);

    /** 客户端适配器收到的透明消息
    @param [in] bytes 二进制正文，仅借用至本次调用返回
    @param [in] size 正文长度，单位字节
    */
    virtual void NetClientMessage(const char* bytes, int32_t size);

    /** 服务端适配器剥离连接号后的消息
    @param [in] connection 连接号
    @param [in] bytes 二进制正文，仅借用至本次调用返回
    @param [in] size 正文长度，单位字节
    */
    virtual void NetClientMessage(int32_t connection, const char* bytes, int32_t size);

    /** 记录两个适配器分别交付的网络服务消息
    @param [in] bytes 二进制正文，仅借用至本次调用返回
    @param [in] size 正文长度，单位字节
    */
    virtual void NetServerMessage(const char* bytes, int32_t size);

    /** 核对两次检查之间恰有一次指定回调并重置计数
    @param [in] type 消息类型或业务类型
    @param [in] first 当前路由第一项预期标识
    @param [in] second 当前路由第二项预期标识
    @param [in] body 完整预期二进制正文
    @return 恰好一次匹配回调且正文、标识全部一致为 true
    */
    bool take(MessageType type, int32_t first, int32_t second, const std::string& body);

    // 上一次检查后收到的通知数。
    unsigned m_calls;
private:
    /** 复制一次回调的字节，用于退出业务观察者后比较
    @param [in] type 消息类型或业务类型
    @param [in] first 当前路由第一项预期标识
    @param [in] second 当前路由第二项预期标识
    @param [in] bytes 二进制正文，仅借用至本次调用返回
    @param [in] size 正文长度，单位字节
    */
    void record(MessageType type, int32_t first, int32_t second, const char* bytes, int32_t size);
    // 最近回调种类，区分相同正文的不同路由。
    MessageType m_type;
    // 路由约定的两项标识，未使用的位置为 0。
    int32_t m_first, m_second;
    // 回调报告的实际字节数，独立核对空报文的长度。
    int32_t m_size;
    // 按显式长度复制，保留嵌零字节。
    std::string m_body;
};

/** 用例18，核对四种封包重载、两个分发入口及隔离子进程上的同步和异步路由。
@return 0 为通过，1 为断言失败
*/
int SenderLegacyCompatibility();

// 记录真实 ProcessWork 按顺序交付的旧协议报文，标记到达后通知主线程。
class SenderLegacyRegistrationReceipt : public ProcessReceiveCallback
{
public:
    /** 创建空的报文预期并清零接收计数
    */
    SenderLegacyRegistrationReceipt();

    /** 比较消息类型、发送 PID 和全部字节，并记录每个有序标记此前的报文数
    @param [in] sendPid 此次 IPC 消息的发送进程号
    @param [in] buffer 接收正文，仅借用至回调返回
    @param [in] length 接收正文长度，单位字节
    @param [in] type 消息类型或业务类型
    */
    virtual void receive(int32_t sendPid, const char* buffer, int32_t length, MessageType type);

    /** 等待当前阶段的有序标记并为下一阶段复位
    @param [in] expected 标记之前应由该逻辑名收到的累计业务报文数
    */
    void waitMarker(unsigned expected);

    /** 在隔离名称上运行两个同步重载和两个异步重载，核对真实接收监听器
    @param [in] state 测试子进程独有的两个 Manager 名称
    @param [in] clientManager true 接收发往客户端 Manager 的 MESSAGE，false 接收对向报文及 SERVER_INIT
    @param [in] info 已知的嵌零登记内容
    @param [in] registrationBytes 独立构造的客户端登记或服务端登记应答的完整编码
    */
    static void checkRoute(const NetSenderLegacyState& state, bool clientManager, const std::string& info,
        const std::string& registrationBytes);

    // 主线程在启动接收器前填好独立构造的线上的消息类型和字节。
    std::vector<std::pair<MessageType, std::string>> m_expected;
    // 单一接收线程统计的业务报文数，初值 0，在结束标记后交给主线程
    unsigned m_count;
    // 发送 PID、类型、长度及正文是否始终正确，初值 true，在结束标记后读取
    bool m_valid;
    // 接收线程保存标记抵达时的业务条数，再通知主线程。
    std::atomic<unsigned> m_atMarker;
    // 当前同步或异步阶段的最后一条有序标记是否已交付。
    std::atomic<bool> m_finished;
    typedef NetSenderLegacyState* NetSenderLegacy::*StateMember;
};

// 显式实例化只在测试翻译单元取得旧门面的状态成员，供子进程使用隔离名称。
template<NetSenderLegacyState* NetSenderLegacy::*Member>
struct SenderLegacyFixtureAccess
{
    // 显式实例化登记的成员地址
    static const SenderLegacyRegistrationReceipt::StateMember m_member;
};

/** 取得此测试已登记的真实状态成员
@param [in] tag 无状态定位标签，不保存引用
@return 真实成员指针；缺失登记抛出可报告的测试异常
*/
SenderLegacyRegistrationReceipt::StateMember senderLegacyMember(const SenderLegacyRegistrationReceipt& tag);

/** 在子进程的专属 ProcessWork 逻辑名上核对登记、编码超限、八个转发重载和两个监听器。
@return 0 为通过，1 为断言失败
*/
int SenderLegacyRegistrationChild();

#include "NetSenderLegacyCase.inl"