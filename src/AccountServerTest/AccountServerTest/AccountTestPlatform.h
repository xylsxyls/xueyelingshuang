#pragma once
#include <CSystem/CSystemAPI.h>

// 测试设施的能力边界；不把Windows进程指标伪装为跨平台实现。
class AccountTestPlatform
{
public:
    /** 创建独占可观察报告文件
    @param [in] path UTF8文件路径
    @return 有效系统文件句柄或-1
    */
    static intptr_t createObservedOutputFile(const char* path);
    /** 平台具备真实进程捕获能力时启动所属子进程，否则明确拒绝
    @param [in] executable,arguments,output 程序、原始参数和独占日志
    @param [out] pid,monitor 成功的进程及监视句柄，失败清零
    @return 0成功，其他平台或系统错误
    */
    static uint32_t startCapturedProcess(const std::string& executable, const std::vector<std::string>& arguments,
        const std::string& output, uint32_t& pid, uint64_t& monitor);
    /** 读取当前平台提供的真实资源样本；不可用时不生成虚构数值
    @param [in] monitor 0为当前进程，否则为所属监视
    @param [out] privateBytes,workingSet,cpuTime100ns,handles,threads 系统样本
    @return 样本完整可用为true
    */
    static bool queryProcessResources(uint64_t monitor, uint64_t& privateBytes, uint64_t& workingSet,
        uint64_t& cpuTime100ns, uint32_t& handles, uint32_t& threads);
};