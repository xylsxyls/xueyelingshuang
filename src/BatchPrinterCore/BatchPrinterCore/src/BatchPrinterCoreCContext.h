#ifndef BATCH_PRINTER_CORE_C_CONTEXT_H
#define BATCH_PRINTER_CORE_C_CONTEXT_H

#include "BatchPrinterCore.h"

/** C句柄的模块内拥有者，不暴露给调用方 */
struct BatchPrinterCoreCContext
{
    // 与C++接口共用同一套运行时
    BatchPrinterCore core;
};

#endif