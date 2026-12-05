#pragma once
#include "NetGatewayProcessSystem.h"
#include "NetSender/NetSenderServerLease.h"

// 正式租约仅替换测试根目录；共享文件、创建身份与CAS均为真实实现
class NetGatewayServerLeaseSystem : public CSystem
{
public:
    /** 返回明确隔离根，节点槽模拟不同机器，不回落正式目录
    @return 绝对隔离目录或空串
    */
    static std::string sharedApplicationDataDirectory();

public:
    // 0用于真实单实例夹具，非0用于模拟独立机器的节点进程
    static uint32_t m_slot;
    // 管理器白盒子进程拥有的独立目录；空时必须具备正式夹具作用域
    static std::string m_override;
};

// 多节点用例中的管理器只改变初次打开协调文件的落点
class NetGatewayOwnedServerLease : public NetSenderServerLease
{
public:
    /** 在本节点PID对应的测试槽中调用完整生产取得流程
    @param [in] replace,timeoutMs 原生产替换和总期限
    @return 原生产结果
    */
    int32_t acquire(bool replace, uint32_t timeoutMs);
    /** 按同一测试作用域申请并交付真实存活实例的复用标志。 */
    int32_t acquire(bool replace, uint32_t timeoutMs, bool& existing);
};

// 业务测试以明确PID找到模拟机器的槽；普通真实Server仍使用共享单实例槽
class NetGatewayServerLeaseView
{
public:
    /** 原样查询完整身份和就绪，不用PID存活冒充协议就绪
    @param [in] specified 0只查真实单实例槽，正数先查指定模拟机器再查真实槽
    @param [out] pid 原生产结果
    @return 原生产状态；非法、未知和损坏不转换为成功
    */
    static int32_t findReady(int32_t specified, int32_t& pid);
};