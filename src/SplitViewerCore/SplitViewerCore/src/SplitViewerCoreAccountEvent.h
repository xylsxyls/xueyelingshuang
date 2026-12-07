#pragma once
#include <stdint.h>
#include <vector>

/** 网络回调的有限副本；只在同一执行者的poll返回后交Account处理。 */
struct SplitViewerCoreAccountEvent
{
    /** 初始化空事件。 */
    SplitViewerCoreAccountEvent();
    /** 擦除独占回包，登录响应可能包含会话凭据。 */
    ~SplitViewerCoreAccountEvent();
    // 1就绪、2请求结果、3会话事件、4连接关闭。
    uint32_t m_kind;
    // 回调来源代次与本代请求编号。
    uint64_t m_generation;
    uint64_t m_request;
    // 原始产品、类型及传输结果，只按匹配请求应用。
    uint32_t m_product;
    uint32_t m_operation;
    uint32_t m_status;
    // 回调字节的本模块副本，最多8192字节。
    std::vector<uint8_t> m_body;
};