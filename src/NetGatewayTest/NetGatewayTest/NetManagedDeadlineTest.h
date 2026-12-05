#pragma once
// 当前生产组合原样嵌入的可达请求交付边界测试，不修改SDK时钟。
class NetManagedDeadlineTest
{
public:
    /** 验证业务回调及内部依赖的准备与封装耗时被原始请求期限计入
    */
    static void run();
};