#pragma once
#include "SplitViewerCoreMacro.h"
#include <stdint.h>

/** 运输状态快照，不代表Account身份或远端业务成功
*/
struct SplitViewerCoreAPI SplitViewerCoreGatewayState
{
public:
    // 本地接收资源正在按原总预算准备
    bool m_preparing;
    // SDK仍需推进，包括连接、恢复和停止阶段
    bool m_running;
    // 实际目标TLS和应用握手已完成
    bool m_ready;
    // 宿主已请求停止，不再接纳新的业务
    bool m_closing;
    // 本代已经停止，仍由owner调用uninit确认释放
    bool m_stopped;
    // 最近真实连接代次，0表示尚未就绪
    uint64_t m_generation;
    // 真实NetInterface错误；每次提交仍以该调用直接返回值为准
    int32_t m_error;
    // 关闭回调给出的底层诊断，不写入账户业务结果
    int32_t m_detail;

public:
    /** 初始化无资源、未就绪状态
    */
    SplitViewerCoreGatewayState();
};