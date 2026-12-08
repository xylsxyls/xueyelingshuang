#pragma once
#include "BatchPrinterResult.h"
#include <atomic>
#include <map>
#include <vector>

/** Microsoft Compound File Binary Format的只读流访问器 */
class BatchPrinterCompoundFile
{
public:
    /** 从磁盘打开并校验CFB目录、FAT和MiniFAT
    @param [in] path UTF-8文件路径
    @param [in] maxBytes 最大文件字节数
    @param [in] exitFlag 协作取消
    @param [out] detail 非空错误详情
    @return 打开结果
    */
    BatchPrinterResult open(const std::string& path, uint32_t maxBytes,
        const std::atomic<bool>& exitFlag, std::string* detail);
    /** 读取命名流
    @param [in] name 流名称
    @param [in] exitFlag 协作取消
    @param [out] data 非空输出
    @return 读取结果
    */
    BatchPrinterResult read(const std::string& name, const std::atomic<bool>& exitFlag, std::string* data) const;
    /** 判断流是否存在
    @param [in] name 流名称
    @return 存在时为true
    */
    bool contains(const std::string& name) const;
private:
    struct Stream
    {
        uint32_t start;
        uint64_t size;
        bool mini;
    };
    std::vector<unsigned char> m_bytes;
    std::vector<uint32_t> m_fat;
    std::vector<uint32_t> m_miniFat;
    std::vector<unsigned char> m_miniStream;
    std::map<std::string, Stream> m_streams;
    uint32_t m_sectorSize;
    uint32_t m_miniSectorSize;
    /** 读取标准扇区链
    @param [in] start 起始扇区
    @param [in] size 目标字节数
    @param [out] data 非空输出
    @return 结果
    */
    BatchPrinterResult readNormal(uint32_t start, uint64_t size, std::string* data) const;
    /** 读取Mini扇区链
    @param [in] start 起始Mini扇区
    @param [in] size 目标字节数
    @param [out] data 非空输出
    @return 结果
    */
    BatchPrinterResult readMini(uint32_t start, uint64_t size, std::string* data) const;
};