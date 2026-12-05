#pragma once
#include "NetGatewayTestPlatform.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)

// 通过实际代理接纳、正文池增长和取消转换观察请求预算及配置的取消宽限。
class NetProxyDeadlineTest
{
public:
    /** 验证六个准备边界、三个饱和边界及八个非默认取消宽限正反例
    */
    static void run();
};
#endif