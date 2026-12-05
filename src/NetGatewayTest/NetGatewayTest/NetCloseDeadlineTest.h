#pragma once
#include "NetGatewayTestPlatform.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
// 出站 CLOSE 固定期限测试入口。
class NetCloseDeadlineTest
{
public:
    /** 实际 OPEN、detach 和 CLOSE 重试覆盖零与非零起点和三个截止边界。 */
    static void run();
};
#endif