#pragma once

// 测试进程自己编译监督器实现及隔离存储。只有这个类在本模块内绑定，其他接口使用所选SDK。
#pragma push_macro("NetSenderAPI")
#include "../../NetSender/NetSender/src/NetSenderMacro.h"
#undef NetSenderAPI
#ifdef _MSC_VER
#define NetSenderAPI
#else
#define NetSenderAPI __attribute__((visibility("hidden")))
#endif
#include "../../NetSender/NetSender/src/NetSenderGatewaySupervisor.h"
#pragma pop_macro("NetSenderAPI")