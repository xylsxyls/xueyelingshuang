#pragma once
#include "BatchPrinterServerConfig.h"
#include <vector>

/** 命令行参数转换；通用进程与路径操作仍用CSystem
*/
class BatchPrinterServerHelper
{
public:
    /** 解析无符号数字，拒绝符号、尾随字符及溢出
    */
    static bool number(const std::string& text, uint32_t maximum, uint32_t& value);
    /** 未知或非法参数返回false；--help由入口处理
    */
    static bool arguments(const std::vector<std::string>& arguments, BatchPrinterServerConfig& config);
};