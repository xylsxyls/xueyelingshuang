#pragma once
#include <string>

// 在独立子进程用真实运输注入宿主轮询终止与异常，不影响其他用例的宿主表。
class NetGatewayTaskTest
{
public:
    /** 在独立子进程检查任务就绪、外部停止和宿主故障，超时回收子进程和本轮目录
    */
    static void run();

    /** 使用独占宿主表分别经 std::thread 和真实 CTask 调度验证两种协议的六种终态，共 24 场景；核对线程注销和任务释放
    @param [in] token 父进程已排他创建的身份目录标记，必须是 32 位小写十六进制
    @return 0通过，非0失败
    */
    static int check(const std::string& token);
};