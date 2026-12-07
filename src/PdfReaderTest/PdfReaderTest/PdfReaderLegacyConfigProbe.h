#pragma once
#define PDFREADERCORE_USE_C_API
#include "PdfReaderCore/PdfReaderCoreAPI.h"

/** 独立旧配置ABI探针；新默认值接口不得写入旧结构之后的标记 */
struct PdfReaderLegacyConfigProbe
{
    PdfReaderCoreCConfig config;
    uint64_t sentinel;
};