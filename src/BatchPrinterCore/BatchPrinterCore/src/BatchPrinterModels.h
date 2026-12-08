#ifndef BATCH_PRINTER_MODELS_H
#define BATCH_PRINTER_MODELS_H

#include "BatchPrinterResult.h"
#include <stdint.h>
#include <string>
#include <vector>

/** 文件类型仅分类输入，不代表对应渲染组件已可用 */
enum BatchPrinterFileType
{
    BatchPrinterFileUnknown = 0,
    BatchPrinterFilePdf = 1,
    BatchPrinterFileImage = 2,
    BatchPrinterFileWord = 3,
    BatchPrinterFileExcel = 4
};

/** 纸张方向 */
enum BatchPrinterOrientation
{
    BatchPrinterPortrait = 0,
    BatchPrinterLandscape = 1
};

/** 双面设置 */
enum BatchPrinterDuplex
{
    BatchPrinterSimplex = 0,
    BatchPrinterDuplexLongEdge = 1,
    BatchPrinterDuplexShortEdge = 2
};

/** Core清单排序模式 */
enum BatchPrinterSortMode
{
    BatchPrinterSortName = 0,
    BatchPrinterSortType = 1,
    BatchPrinterSortModified = 2
};

/** 文件任务状态；Submitted仅代表提交系统，不代表纸张已输出 */
enum BatchPrinterFileStatus
{
    BatchPrinterFileReady = 0,
    BatchPrinterFileQueued = 1,
    BatchPrinterFileProcessing = 2,
    BatchPrinterFileSubmitted = 3,
    BatchPrinterFileFailed = 4,
    BatchPrinterFileCanceled = 5,
    BatchPrinterFileSubmissionUnknown = 6
};

/** 单文件打印选项；不含GUI选中行状态 */
class BatchPrinterFileOptions
{
public:
    /** 填充1份、纵向默认值
    @return 无
    */
    BatchPrinterFileOptions();

    /** 校验份数及方向
    @return 参数有效返回true
    */
    bool isValid() const;

public:
    // 打印份数，范围1至99
    uint32_t m_copies;
    // 纸张方向
    BatchPrinterOrientation m_orientation;
};

/** 批次公共打印设置；创建批次时复制，执行中禁止更改 */
class BatchPrinterPrintSettings
{
public:
    /** 填充单面、黑白及3秒间隔，不选择设备
    @return 无
    */
    BatchPrinterPrintSettings();

    /** 校验已选择打印机和参数范围
    @return 参数有效返回true
    */
    bool isValid() const;

public:
    // 平台打印机标识，UTF-8
    std::string m_printerId;
    // 单双面方式
    BatchPrinterDuplex m_duplex;
    // true彩色，false黑白
    bool m_color;
    // 相邻文件提交间隔，单位毫秒，范围0至120000
    uint32_t m_intervalMs;
};

/** 文件系统适配层产生的值对象；路径和属性不借用外部缓冲 */
class BatchPrinterFileInfo
{
public:
    /** 初始化空文件信息
    @return 无
    */
    BatchPrinterFileInfo();

public:
    // 标准化绝对路径，UTF-8；用于重新读取源文件
    std::string m_path;
    // 平台路径比较键，不使用单独文件名去重
    std::string m_pathKey;
    // 含扩展名的文件名，UTF-8
    std::string m_name;
    // 小写扩展名，不含点
    std::string m_extension;
    // 支持的输入格式分类
    BatchPrinterFileType m_type;
    // 文件大小，单位字节
    uint64_t m_sizeBytes;
    // 修改时间，Unix epoch起的毫秒
    int64_t m_modifiedTimeMs;
};

/** 清单行；稳定ID与GUI行号无关，仅由Core持有可写实例 */
class BatchPrinterFileEntry
{
public:
    /** 初始化未绑定文件的空条目
    @return 无
    */
    BatchPrinterFileEntry();

public:
    // 实例生命周期内唯一且不复用的文件ID，0无效
    uint64_t m_fileId;
    // 首次导入时的源文件属性；预览和打印须重新检查文件
    BatchPrinterFileInfo m_info;
    // 是否勾选参加后续批次
    bool m_checked;
    // 每个文件独立的打印设置
    BatchPrinterFileOptions m_options;
    // 最近批次任务状态；预览不改变它
    BatchPrinterFileStatus m_status;
    // 最近批次的实际结果
    BatchPrinterResult m_result;
    // 可显示的动态错误详情
    std::string m_detail;
};

/** 单项导入报告；支持部分成功并保留失败原因 */
class BatchPrinterImportItem
{
public:
    /** 初始化单项导入报告
    @return 无
    */
    BatchPrinterImportItem();

public:
    // 输入文件路径，UTF-8
    std::string m_path;
    // 新增或重复对应的稳定ID，失败为0
    uint64_t m_fileId;
    // 本项新增、重复或失败结果
    BatchPrinterResult m_result;
    // 错误详情
    std::string m_detail;
};

/** 打印批次快照；源文档内容不在此提前缓存 */
class BatchPrinterBatchSnapshot
{
public:
    /** 初始化无效批次
    @return 无
    */
    BatchPrinterBatchSnapshot();

public:
    // 单实例内递增的批次身份，0无效
    uint64_t m_batchId;
    // 本批次固定的公共设置
    BatchPrinterPrintSettings m_settings;
    // 按当前显示顺序复制的勾选条目
    std::vector<BatchPrinterFileEntry> m_files;
};

#endif