#pragma once
#include <QString>

/** 正式编号235—240的GUI/CLI共同入口，实际网络只由CTask推进
*/
class SplitViewerGatewayTests
{
public:
    /** 运行指定用例并异步回收所属线程
    @param [in] id 稳定编号235至240
    @param [in] directory 本例独占输出路径
    @return 独立断言和资源收尾均通过为true
    */
    static bool run(int id, const QString& directory);
};