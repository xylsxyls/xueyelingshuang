#pragma once
#include "NetProxyDeadlineTest.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
#include "NetInterface/NetInterfaceAPI.h"
#define NetSenderServiceProxy NetProxyDeadlineSubject
#include "../../NetSender/NetSender/src/NetSenderServiceProxyState.h"
#undef NetSenderServiceProxy

// 单执行者测试时钟；不修改生产SDK的时钟或成功状态。
class NetProxyDeadlineClock : public NetInterface
{
public:
    /** 返回当前受控单调时间
    @return 毫秒，允许起点为零
    */
    static uint64_t monotonicMilliseconds();
    // 仅本场景的正文池增长回调推进。
    static uint64_t m_now;
};

// 保存精确的私有成员地址，不改变生产对象布局或声明。
class NetProxyDeadlineAccess
{
public:
    // 测试改名类的真实状态成员类型。
    typedef NetSenderServiceProxyState* NetProxyDeadlineSubject::*Type;
    // 由同翻译单元的显式实例化登记，使用前检查非空。
    static Type m_member;
};

// 只在测试翻译单元实例化的成员地址登记器。
template<NetProxyDeadlineAccess::Type Member>
class NetProxyDeadlineRegistration
{
public:
    // 显式实例化触发登记的结果。
    static const NetProxyDeadlineAccess::Type m_value;
};
#include "NetProxyDeadlineFixture.inl"
#endif