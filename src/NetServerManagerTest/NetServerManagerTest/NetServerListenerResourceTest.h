#pragma once
#include <string>
#include <stdint.h>

class NetHostSocket;
class NetGatewayTask;
struct NetServerResourceConfig;

// 仅测试侧借用任务实际的等待入口，返回任务选择的状态。
struct NetServerTaskWaitAccess
{
    // 指向真实任务的无参数等待操作。
    typedef int32_t (NetGatewayTask::*Type)();
};

// 测试标签按对象和字段类型登记一个真实成员指针，不拥有任何运行时对象。
template<class Owner, class Field>
struct NetServerHandshakeField
{
    // 指向 Owner 中被观察字段的成员指针类型。
    typedef Field Owner::*Type;
};

// 一组监听超时输入与独立预期，用于核对两种协议保存的实际配置。
struct NetServerListenerHandshakeCase
{
    // 协议 3 公网监听的 TLS 握手毫秒数。
    uint32_t m_nodePublicMs;
    // 协议 2 公网监听的 TLS 握手毫秒数。
    uint32_t m_legacyPublicMs;
    // 协议 3 本机监听的覆盖毫秒数，-1 继承，0 选 TLS 默认。
    int32_t m_nodeLocalMs;
    // 协议 2 本机监听的覆盖毫秒数，-1 继承，0 选 TLS 默认。
    int32_t m_legacyLocalMs;
    // 协议 3 本机运输应保存的握手期限，0 保留给 TLS 解释。
    uint32_t m_expectedNodeLocalMs;
    // 协议 2 本机运输应保存的握手期限，0 保留给 TLS 解释。
    uint32_t m_expectedLegacyLocalMs;
    // 协议 3 向本地 IPC 连接池请求的预热槽数。
    uint32_t m_nodePeers;
    // 协议 2 直接监听的预热槽数。
    uint32_t m_legacyPeers;
    // 节点目录在两次尝试写入之间等待的毫秒数。
    uint32_t m_cacheWriteMs;
};

// 只在使用隔离测试根的宿主中检查实际监听器及宿主桥。
class NetServerListenerResourceTest
{
public:
    /** 在独有的回环监听实例上读回运输的 TLS 期限、实际本机预热容量及目录写入间隔
    @param [in] directory 本用例已创建的 QA 节点身份目录
    @return 各组实际监听及相互独立的期限均正确时返回 true
    */
    static bool run(const std::string& directory);

    /** 在独占 QA 子进程中分别检查有事件宿主和无事件源时的实际等待参数
    @param [in] resources 运行时的自定义等待配置，仅在调用中借用
    @return 两种等待路径均传入对应时限且无执行错误时返回 true
    */
    static bool waits(const NetServerResourceConfig& resources);

    /** 启动两种协议并核查各自的依赖配置和替换预检
    @param [in] directory 本轮宿主独占的 QA 节点身份目录
    @return 适用资源已登记、隔离旧租约可继续运行且测试文件已回收时返回 true
    */
    static bool replacement(const std::string& directory);

    /** 用独有的就绪租约核对两种协议的池参数预检；普通文件作身份目录哨兵，不能创建身份或启动服务
    @return 每个非法池均在请求停止前被拒绝、边界及不使用的模板可通过预检时返回 true
    */
    static bool poolReplacement();

    /** 读回测试 Libuv 宿主所属 NetWork 桥的实际接收调度预算
    @param [in] host 启动回调借用的有效测试宿主
    @return 每轮从桥输入队列取得的最大记录数
    */
    static uint32_t bridgeBudget(void* host);

    /** 读回已启动独立套接字的实际宿主桥预算
    @param [in] socket 已启动并持有宿主桥的测试套接字
    @return 每轮从桥输入队列取得的最大记录数
    */
    static uint32_t bridgeBudget(NetHostSocket& socket);

private:
    /** 从已启动的测试对象借用观察字段
    @param [in] owner 持有该字段的监听器或宿主
    @return 被观察字段的引用，有效期由 owner 决定
    */
    template<class Field, class Owner>
    static Field& handshakeField(Owner& owner);
};

#include "NetServerListenerResourceTest.inl"