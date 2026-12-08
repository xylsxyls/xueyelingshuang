#pragma once
#include "BatchPrinterResult.h"
#include <stdint.h>

/** 工作表保存值的数字显示格式；不执行公式 */
class BatchPrinterNumberFormat
{
public:
    /** 将保存的数值转换为打印文本
    @param [in] value 数值字符
    @param [in] format 数字格式串
    @param [in] date1904 是否使用1904日期系统
    @param [out] output 非空显示文字
    @return 格式化结果，无法实现的格式明确返回不支持
    */
    static BatchPrinterResult apply(const std::string& value, const std::string& format,
        bool date1904, std::string* output);
    /** 查找标准数字格式
    @param [in] id Excel标准格式身份
    @return 格式串，未知返回空
    */
    static std::string builtin(uint32_t id);
};