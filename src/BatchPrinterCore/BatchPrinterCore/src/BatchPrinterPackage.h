#pragma once
#include "BatchPrinterResult.h"
#include <atomic>
#include <map>
#include <vector>
#include <stdint.h>

/** ZIP中央目录中的一个包部件 */
struct BatchPrinterPackageEntry
{
    uint32_t offset;
    uint32_t compressedBytes;
    uint32_t bytes;
    uint32_t crc;
    uint16_t method;
};

/** 有界OOXML包读取；只读内存部件，不解压到文件系统 */
class BatchPrinterPackage
{
public:
    /** 打开ZIP包并校验目录，拒绝加密、多卷和重复部件
    @param [in] path UTF-8文件路径
    @param [in] limit 最大压缩和单部件大小，字节
    @param [in] exitFlag 取消标记
    @param [out] detail 错误原因，非空
    @return 实际读取结果
    */
    BatchPrinterResult open(const std::string& path, uint32_t limit,
        const std::atomic<bool>& exitFlag, std::string* detail);
    /** 读取并验证一个包部件
    @param [in] name 包内规范路径
    @param [in] exitFlag 取消标记
    @param [out] data 完整部件数据，非空
    @return 解压/CRC校验结果
    */
    BatchPrinterResult read(const std::string& name, const std::atomic<bool>& exitFlag, std::string* data) const;
    /** 查询可选部件
    @param [in] name 包路径
    @return 是否存在
    */
    bool contains(const std::string& name) const;
private:
    std::vector<unsigned char> m_bytes;
    std::map<std::string, BatchPrinterPackageEntry> m_entries;
};