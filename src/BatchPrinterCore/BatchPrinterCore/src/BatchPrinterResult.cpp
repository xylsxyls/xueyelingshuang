#include "BatchPrinterResult.h"

const char* GetBatchPrinterResultText(BatchPrinterResult result)
{
    const std::map<BatchPrinterResult, std::string>::const_iterator found = kBatchPrinterResultText.find(result);
    if (found != kBatchPrinterResultText.end())
    {
        return found->second.c_str();
    }
    // 未知错误；显式UTF-8字节不依赖VS2013执行字符集
    return "\xe6\x9c\xaa\xe7\x9f\xa5\xe9\x94\x99\xe8\xaf\xaf";
}