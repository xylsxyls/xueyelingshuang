#ifndef BATCH_PRINTER_CORE_CONFIG_H
#define BATCH_PRINTER_CORE_CONFIG_H

#include <stdint.h>

/** Core不可变运行配置；构造仅填默认值，init时复制并校验 */
class BatchPrinterCoreConfig
{
public:
    /** 填充默认资源预算，不创建线程或访问文件
    @return 无
    */
    BatchPrinterCoreConfig();

    /** 检查资源预算及相互约束
    @return 配置有效返回true
    */
    bool isValid() const;

public:
    // 文件清单容量，单位项，范围1至100000
    uint32_t m_maxFiles;
    // 单次扫描最多检查的目录项数，含不支持文件，范围1至1000000
    uint32_t m_maxScanEntries;
    // 子目录最大深度，根目录为0，范围0至128
    uint32_t m_maxDirectoryDepth;
    // 最多排队命令数，范围1至1024
    uint32_t m_maxPendingRequests;
    // 页面像素缓存预算，单位字节，范围4MiB至1GiB
    uint64_t m_maxPageCacheBytes;
    // 单页像素上限，范围1至100000000
    uint64_t m_maxPagePixels;
    // 外部文档处理超时，单位毫秒，范围1000至600000
    uint32_t m_documentTimeoutMs;
};

#endif