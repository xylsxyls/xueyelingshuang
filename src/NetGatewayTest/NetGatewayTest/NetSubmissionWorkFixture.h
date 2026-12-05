#pragma once
#include "NetSubmissionWorkTest.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
#include "../../NetInterface/NetInterface/src/NetInterface.h"
#include "../../NetInterface/NetInterface/src/NetExecution.h"
#include "../../NetInterface/NetInterface/src/NetResourceStatus.h"
#include "../../NetInterface/NetInterface/src/NetInterfaceFileGuard.h"
#include <chrono>
#include <cstring>
#include <new>
#include <thread>
#include <cstdio>
#include <stdexcept>
#include <vector>
#define NetSenderSubmissionWait NetWorkProbeWait
#define NetSenderSubmission NetWorkProbeSubmission
#define NetSenderSubmissionState NetWorkProbeState
#define NetSenderSubmissionFront NetWorkProbeFront
#define NetSenderSubmissionPayload NetWorkProbePayload
#define NetSenderSubmissionInput NetWorkProbeInput
#define NetSenderSubmissionReceipt NetWorkProbeReceipt
#define NetSenderSubmissionEntry NetWorkProbeEntry
#define NetSenderSubmissionItem NetWorkProbeItem
#define NetSenderSubmissionAccess NetWorkProbeAccess
#include "../../NetInterface/NetInterface/src/NetSenderSubmissionState.h"
#undef NetSenderSubmissionAccess
#undef NetSenderSubmissionItem
#undef NetSenderSubmissionEntry
#undef NetSenderSubmissionReceipt
#undef NetSenderSubmissionInput
#undef NetSenderSubmissionPayload
#undef NetSenderSubmissionFront
#undef NetSenderSubmissionState
#undef NetSenderSubmission
#undef NetSenderSubmissionWait

// 固定测试时钟；其余静态操作继承实际生产实现
class NetSubmissionWorkClock : public NetInterface
{
public:
    // 本用例显式推进的毫秒，不代表真实耗时
    static uint64_t m_now;

    /** 返回测试单调时间
    @return 当前受控毫秒
    */
    static uint64_t monotonicMilliseconds();
};
#endif