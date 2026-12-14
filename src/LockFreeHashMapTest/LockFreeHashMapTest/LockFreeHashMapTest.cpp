#include "LockFreeHashMapTest.h"
#include <cstring>
#if defined(LOCKFREEHASHMAP_PLATFORM_TEST)
#include "PlatformTest/PlatformTestAPI.h"
#include <cstdio>
#endif

/** 统一原生及 Wasm 测试入口，错误由测试模块记录并返回非零
@param [in] argc 命令行参数数量
@param [in] argv 命令行参数，省略编号运行全部用例
@return 0 通过，1 用例失败，2 参数错误，3 未预期异常，77 单线程宿主跳过指定并发用例
*/
int main(int argc, char** argv)
{
    // 通用宿主的计时入口只运行第九项，避免同时触发全部压力场景。
    if (argc == 2 && argv && argv[1] && std::strcmp(argv[1], "--benchmark") == 0)
    {
        char number[] = "9";
        char* arguments[] = { argv[0], number, nullptr };
        return LockFreeHashMapRunTests(2, arguments);
    }
    if (argc == 2 && argv && argv[1] && std::strcmp(argv[1], "--all") == 0)
    {
        return LockFreeHashMapRunTests(1, argv);
    }
#if defined(LOCKFREEHASHMAP_PLATFORM_TEST)
    // 单编号接口继续供进程控制器使用。平台选择器先验证完整清单，随后逐项调用同一测试模块。
    if (argc >= 2 && argv && argv[1] && argv[1][0] == '-' && argv[1][1] == '-')
    {
        try
        {
            const LibraryNamedTestCase cases[] = {
                { 1, false, "池配置与策略" }, { 2, true, "独立模型" }, { 3, false, "版本与快照" },
                { 4, false, "异常与回滚" },
#if !defined(LOCKFREEHASHMAP_TEST_SINGLE_THREAD)
                { 5, true, "同键竞争" }, { 6, false, "暂停与回收" }, { 7, true, "顺序历史" },
                { 8, true, "全碰撞压力" },
#endif
                { 9, false, "读写计时冒烟" },
                { 10, true, "资源与身份边界" },
                { 11, true, "重试与增长通知" }
            };
            // item 是已验证的登记项，同步执行并返回原始退出码。
            return LibraryCaseSelection::run(argc, argv, cases, [&](const LibraryNamedTestCase& item) -> int
            {
                const std::string id = std::to_string(item.id);
                char number[3] = { id[0], id.size() > 1 ? id[1] : char(0), 0 };
                char* arguments[] = { argv[0], number, nullptr };
                std::printf("CASE %u %s\n", item.id, item.name);
                return LockFreeHashMapRunTests(2, arguments);
            });
        }
        catch (...)
        {
            std::fprintf(stderr, "UNEXPECTED case selection failure\n");
            return 3;
        }
    }
#endif
    return LockFreeHashMapRunTests(argc, argv);
}