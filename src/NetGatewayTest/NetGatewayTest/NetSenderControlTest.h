#pragma once
#include "NetInterface/NetInterfaceAPI.h"
#include <stdint.h>
#include <type_traits>

// 仅供测试提取统一控制方法的单个枚举参数，不依赖桌面实现
template<class Method>
struct NetSenderControlArgument;

// 只接受非static、非const的单参数公共方法
template<class Result, class Sender, class Argument>
struct NetSenderControlArgument<Result (Sender::*)(Argument)>
{
public:
    // 被测公共方法的实际参数类型
    typedef Argument Type;
};

// 从同一业务调用形式检查三种提供方；接口缺失必须失败而不是跳过
class NetSenderControlTest
{
public:
    /** 调用统一非阻塞启动回收入口
    @param [in,out] sender 实际提供方
    @param [in] selected 编译期选择
    @return 真实int32返回值，缺少接口或签名不符必须失败
    */
    template<class Sender>
    static auto progress(Sender& sender, int selected) -> decltype(sender.pollGatewayControl(), int32_t());

    /** 缺少统一回收入口时失败
    @param [in,out] sender 被测提供方
    @param [in] selected 编译期选择
    @return NI_NOT_SUPPORTED
    */
    template<class Sender>
    static int32_t progress(Sender& sender, long selected);

    /** 调用真实公共控制方法并核对枚举参数及返回类型
    @param [in,out] sender 实际提供方门面
    @param [in] action 0常驻启动、1覆盖、2stop、3detach、4destroy，其他值非法
    @param [in] selected 优先选择有实际公共方法的重载
    @return 被测方法结果；签名不符合契约时NI_INVALID_STATE
    */
    template<class Sender>
    static auto invoke(Sender& sender, int32_t action, int selected) ->
        decltype(sender.controlGateway(static_cast<typename NetSenderControlArgument<decltype(&Sender::controlGateway)>::Type>(action)), int32_t());

    /** 当前SDK没有统一入口时明确返回失败，不能伪造控制操作成功
    @param [in,out] sender 缺少所需公共方法的提供方
    @param [in] action 待执行操作，本重载不会执行它
    @param [in] selected 仅用于低优先级重载选择
    @return NI_NOT_SUPPORTED，所有正向调用方必须将其判为失败
    */
    template<class Sender>
    static int32_t invoke(Sender& sender, int32_t action, long selected);
};

#include "NetSenderControlTest.inl"