#pragma once
#if defined(_WIN32) && !defined(STATIC_LIB)
#define _AccountAPI
#endif
#if defined(ACCOUNT_USE_C) || !defined(__cplusplus)
#include "AccountC.h"
#else
#include "Account.h"
#include "AccountNetSender.h"
#endif

// 静态库也记录链接依赖，最终链接时使用before准备的同配置库。
#if defined(_WIN32)
#if defined _DEBUG
#pragma comment(lib, "Accountd.lib")
#else
#pragma comment(lib, "Account.lib")
#endif
#endif