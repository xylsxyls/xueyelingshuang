#pragma once
#include "NetInterface/NetInterfaceAPI.h"

// 只在测试编译的发现器源码副本中替换时钟，其他接口仍继承真实SDK实现。
class NetDiscoveryDeadlineInterface : public NetInterface
{
public:
    /** 返回当前边界场景设置的发现器时钟
    @return 场景控制的单调毫秒值，仅用于测试源码副本
    */
    static uint64_t monotonicMilliseconds();
};

/** 对当前发现器源码依次运行截止前、截止当时和截止后的真实TLS场景
@param [in] node 节点身份和TLS配置，借用内容须活到三个场景结束
@param [in] deadline 整组测试的真实单调毫秒截止点
*/
void netDiscoveryDeadlineClockCases(const NetInterfaceLinkOptions& node, uint64_t deadline);