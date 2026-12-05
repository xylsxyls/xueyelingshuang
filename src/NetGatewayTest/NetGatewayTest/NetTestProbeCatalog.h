#pragma once
#include <cstdint>
#include <string>
#include <vector>

// 孤儿进程反向夹具的合成目录和报告；不代表这些业务用例已运行
class NetTestProbeCatalog
{
public:
    /** 为POSIX孤儿进程夹具生成独立固定能力目录
    @param [in] macos true包含macOS资源项，false使用Linux能力集
    @return 编号严格升序的合成--list文本，仅供测试基础设施自检
    */
    static std::string listing(bool macos);

    /** 生成与夹具目录一致的合成通过报告，以便继续验证真实遗留进程
    @param [in] macos 与listing选择相同的POSIX平台
    @param [in] durationMs 夹具自身的运行时间，不作为业务性能数据
    @return 仅供反向检查输入的完整CSV，不能作为业务用例通过证据
    */
    static std::string report(bool macos, uint64_t durationMs);

private:
    /** 返回与正式测试登记表独立维护的POSIX夹具编号
    @param [in] macos true增加macOS专用编号
    @return 严格升序且无重复的编号集合
    */
    static std::vector<uint32_t> ids(bool macos);
};