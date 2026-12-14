#include "LockFreeMapTest.h"
#include "LockFreeMapTestRunner.h"
#include <cstdio>

/** 执行选定的功能用例并捕获测试入口异常
@param [in] argc 命令行参数个数
@param [in] argv 选择、重复次数和报告位置
@return 成功为零，失败、参数错误、文件错误或取消为非零
*/
int main(int argc, char** argv)
{
    try
    {
        return LockFreeMapTestRunner::run(argc, argv);
    }
    catch (...)
    {
        return 1;
    }
}