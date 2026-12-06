#pragma once
#ifdef _WIN32
#define _MysqlCppAPI
#endif
// Connector/C++在本封装的DLL和LIB构建中均为静态依赖。
// 公开类型首次声明前使用与库实现一致的静态声明规则。
#ifndef CPPCONN_LIB_BUILD
    #define CPPCONN_LIB_BUILD 
#endif
#include "MysqlCppConfig.h"
#include "MysqlCppExecuteResult.h"
#include "MysqlCppPrepareStatement.h"
#include "MysqlCppResultSet.h"
#include "MysqlCpp.h"
#include "MysqlCppTransaction.h"
#include "MysqlCppConnectionPool.h"
#include "MysqlSqlString.h"

#ifdef _WIN32
#if defined _DEBUG
#pragma comment(lib,"MysqlCppd.lib")
#else
#pragma comment(lib,"MysqlCpp.lib")
#endif
#endif