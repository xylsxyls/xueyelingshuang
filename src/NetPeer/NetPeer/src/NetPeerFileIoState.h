#pragma once
#include "NetFileIo.h"

// 一次初始化拥有的宿主后端和回调状态，最后一次释放完成前始终有效。
struct NetPeerFileIoState
{
public:
    // 本实例独占的后端，允许初始化期间暂为空。
    NetFileIoBackend* m_backend;
    // 本次初始化期间最后一次尝试提交的编号，接纳或拒绝都不能再用。
    uint64_t m_lastSubmittedId;
    // 已分配或手工提交过的最大编号；预分配多个编号不妨碍随后按序提交它们。
    uint64_t m_highestId;
    // 当前宿主异常或生命周期错误。
    int32_t m_error;
    // 后端处于初始化、活动、停止或释放阶段。
    NetFileIoPhase m_phase;
    // 正在调用宿主，回入时推迟停止并拒绝释放。
    bool m_calling;

public:
    /** 创建尚未调用工厂的启动状态
    */
    NetPeerFileIoState();
};