#include "SplitViewerServer.h"
#include "SplitViewerServerRuntime.h"

/** 启动SplitViewer项目服务，账户规则仍由内部Account处理。
@param [in] argc 参数数量
@param [in] argv 操作系统参数，由CSystem统一转UTF8
@return 0正常收尾，2非法参数，其他值为启动/运行失败
*/
int main(int argc, char** argv)
{
    return SplitViewerServerRuntime::run(argc, argv);
}