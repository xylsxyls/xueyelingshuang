#pragma once
#include "NetGatewayTestPlatform.h"

// 只计提交层实际for循环次数，不用运行时耗时充当性能指标
class NetSubmissionWorkTest
{
public:
    /** 固定64/128/256个在途请求，核验新DATA/RPC工作量及取消、到期边界
    */
    static void run();

    /** 测试编译单元的循环计数点；始终true，不改变循环体和控制流
    @return true
    */
    static bool step();
};