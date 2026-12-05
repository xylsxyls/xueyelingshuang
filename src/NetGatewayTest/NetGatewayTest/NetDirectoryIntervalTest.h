#pragma once
#include "NetGatewayTestPlatform.h"
#if NET_GATEWAY_TEST_DESKTOP && defined(STATIC_LIB)
// 实际目录缓存组合的零起点写合并期限。
class NetDirectoryIntervalTest
{
public:
    /** 在已隔离文件宿主进程内验证成功、熵失败及重新打开的写间隔。
    @return true全部符合预期
    */
    static bool run();
};
#endif