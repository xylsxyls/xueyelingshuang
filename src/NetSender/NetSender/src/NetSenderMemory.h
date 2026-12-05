#pragma once
#include <stddef.h>
#include <stdint.h>

// NetSender 内部输出参数与借用输入的地址范围检查。
class NetSenderMemory
{
public:
    /** 比较两个有效存储区间，空区间不重叠，相邻区间允许分别用于输入和输出
    @param [in] left 第一段首地址
    @param [in] leftSize 第一段字节数
    @param [in] right 第二段首地址
    @param [in] rightSize 第二段字节数
    @return 是否共享至少一个字节
    */
    static bool overlaps(const void* left, size_t leftSize, const void* right, size_t rightSize);
};

#include "NetSenderMemory.inl"