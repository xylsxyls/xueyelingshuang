#pragma once
#include <atomic>
#include <stdint.h>
#include <string>

/** 视频处理的内容身份；复用共享SHA256和CSystem文件接口 */
class CookVideoOptimizationFiles
{
public:
    /** 计算UTF8配置或任务身份的SHA256
    @param [in] value 有界文本
    @return 64位小写十六进制，失败为空
    */
    static std::string hash(const std::string& value);
    /** 分块读取原片生成内容标识，不把完整视频复制到内存
    @param [in] path 完整UTF8路径
    @param [in] expected 预期字节数
    @param [in] exit 取消标志
    @param [out] digest SHA256十六进制
    @return 完整读取并完成摘要
    */
    static bool hashFile(const std::string& path, uint64_t expected, const std::atomic<bool>& exit, std::string& digest);

private:
    /** 编码32字节摘要
    @param [in] bytes 借用32字节
    @return 64位小写十六进制
    */
    static std::string hex(const uint8_t* bytes);
};