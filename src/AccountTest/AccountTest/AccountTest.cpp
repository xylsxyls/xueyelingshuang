#include "AccountTest.h"
#include "AccountSenderTest.h"
#include "PlatformTest/PlatformTestAPI.h"
#include <cstdio>

/** 返回独立客户端回归的稳定编号
@param [in] context 未使用
@param [in] index 稳定索引0至5
@param [out] stress 第五项为压力用例
@return 用例编号1至6
*/
static unsigned CaseInfo(void* context, size_t index, bool& stress)
{
    (void)context;
    (void)index;
    stress = index == 4;
    return static_cast<unsigned>(index + 1);
}

/** 执行当前用例并报告具体失败检查
@param [in] context 未使用
@param [in] index 稳定索引0至5
@return 0通过，非零失败
*/
static int CaseRun(void* context, size_t index)
{
    (void)context;
    (void)index;
    int result = 1;
    try
    {
        switch (index)
        {
        case 0: result = RunAccountClientRegression(); break;
        case 1: result = RunAccountSenderContract(); break;
        case 2: result = RunAccountSenderFailures(); break;
        case 3: result = RunAccountCBoundaries(); break;
        case 4: result = RunAccountIndependentStress(); break;
        case 5: result = RunAccountPureC(); break;
        }
    }
    catch (...) { result = -1; }
    std::printf("ACCOUNT_CLIENT_REGRESSION case=%u check=%d\n", static_cast<unsigned>(index + 1), result);
    return result;
}

/** 由PlatformTest检查选择并执行，不启动客户端网关
@param [in] argc 参数个数
@param [in] argv 命令行
@return 用例汇总或参数错误码
*/
int main(int argc, char** argv)
{
    return PlatformTest::runCases(argc, argv, 6, nullptr, &CaseInfo, &CaseRun);
}