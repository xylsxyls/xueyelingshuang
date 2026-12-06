// 按业务工程的编译参数检查公开入口及其内联文件。
#include "MysqlCpp/MysqlCppAPI.h"

#ifdef CPPCONN_LIB_BUILD
#error MysqlCpp public headers must not define the Connector/C++ build macro
#endif