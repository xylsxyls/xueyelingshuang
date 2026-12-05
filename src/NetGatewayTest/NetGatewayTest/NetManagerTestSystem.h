#pragma once
#include "CSystem/CSystemAPI.h"
#include <string>
#include <vector>

// 管理类测试剥离宿主选择参数，其余命令行行为沿用实际系统实现。
class NetManagerTestSystem : public CSystem
{
public:
    /** 读取实际平台命令行并剥离测试程序专用的宿主选择参数
    @param [in] argc 原始参数数量
    @param [in] argv 原始参数，Windows仍由CSystem读取Unicode命令行
    @param [out] arguments 交给生产管理类的参数，不包含--node-host或--client-host
    @return 是否成功读取参数
    */
    static bool commandArguments(int argc, char** argv, std::vector<std::string>& arguments);

};