#pragma once
#ifdef _WIN32
#define _BatchPrinterCoreAPI
#endif
#ifdef BATCHPRINTERCORE_USE_C_API
#include "BatchPrinterCoreC.h"
#include "BatchPrinterCoreAccountC.h"
#else
#include "BatchPrinterCore.h"
#endif

#ifdef _WIN32
#if defined _DEBUG
#pragma comment(lib,"BatchPrinterCored.lib")
#else
#pragma comment(lib,"BatchPrinterCore.lib")
#endif
#endif