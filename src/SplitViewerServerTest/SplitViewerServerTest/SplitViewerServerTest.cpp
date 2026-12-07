#include "SplitViewerServerTestCases.h"
#include "CStringManager/CStringManagerAPI.h"
#include "SplitViewerServerTestGatewayTask.h"
#include <cstdio>
#include <set>
#include <string>

/** 服务瞬时用例入口；不连接真实账户或数据库。
@param [in] argc 参数数量
@param [in] argv --cases=1,8、--instant或--all；运输工具入口另按显式参数校验；无压力用例
@return 0全部通过，1断言失败，2无效或空选择
*/
int main(int argc, char** argv)
{
    if (argc > 1 && std::string(argv[1]) == "--transport-fixture")
    {
        return SplitViewerServerTestGatewayTask::run(argc, argv);
    }
    std::set<uint32_t> selected;
    if (argc == 1 || (argc == 2 && (std::string(argv[1]) == "--instant" || std::string(argv[1]) == "--all")))
    {
        for (uint32_t id = 1; id <= 10; ++id)
        {
            selected.insert(id);
        }
    }
    else if (argc == 2 && std::string(argv[1]).compare(0, 8, "--cases=") == 0)
    {
        const std::string text = std::string(argv[1]).substr(8);
        if (text.empty() || text.front() == ',' || text.back() == ',' || text.find(",,") != std::string::npos)
        {
            return 2;
        }
        const auto items = CStringManager::split(text, ",");
        for (const std::string& item : items)
        {
            const int32_t id = CStringManager::parseInt32(CStringManager::Utf8ToUnicode(item), -1);
            if (id < 1 || id > 10 || item != std::to_string(id))
            {
                return 2;
            }
            selected.insert(static_cast<uint32_t>(id));
        }
    }
    if (selected.empty())
    {
        std::fputs("Use --instant, --all, or --cases=1,2,3,4,5,6,7,8,9,10; no pressure cases are registered\n", stderr);
        return 2;
    }
    uint32_t failures = 0;
    for (uint32_t id : selected)
    {
        bool passed = false;
        try
        {
            passed = SplitViewerServerTestCases::run(id);
        }
        catch (...)
        {
            passed = false;
        }
        failures += passed ? 0 : 1;
        std::printf("%u %s\n", id, passed ? "PASS" : "FAIL");
    }
    std::printf("total=%u failures=%u\n", static_cast<uint32_t>(selected.size()), failures);
    return failures == 0 ? 0 : 1;
}