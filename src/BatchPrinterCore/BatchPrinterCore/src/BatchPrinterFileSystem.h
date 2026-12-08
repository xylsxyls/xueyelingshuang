#ifndef BATCH_PRINTER_FILE_SYSTEM_H
#define BATCH_PRINTER_FILE_SYSTEM_H

#include "BatchPrinterCoreConfig.h"
#include "BatchPrinterModels.h"
#include <atomic>

/** 有界扫描结果；取消时由调用方决定丢弃本次候选，不修改现有清单 */
class BatchPrinterScanResult
{
public:
    /** 初始化空结果
    @return 无
    */
    BatchPrinterScanResult();

public:
    // 已核验的支持文件；仍须由Catalog按完整路径去重
    std::vector<BatchPrinterFileInfo> m_files;
    // 单项拒绝及子目录访问错误
    std::vector<BatchPrinterImportItem> m_rejected;
    // 实际检查的目录项数，含不支持文件
    uint32_t m_examinedEntries;
    // 扫描终态；非成功时也可能保留已发现的候选项
    BatchPrinterResult m_result;
};

/** 内部扫描目录节点，显式深度避免递归调用栈溢出 */
class BatchPrinterScanDirectory
{
public:
    /** 保存待扫描目录
    @param [in] path 已标准化的UTF-8绝对路径
    @param [in] depth 根目录为0的深度
    @return 无
    */
    BatchPrinterScanDirectory(const std::string& path, uint32_t depth);

public:
    // 绝对路径
    std::string m_path;
    // 根目录起的深度
    uint32_t m_depth;
};

/** Core文件系统适配；仅工作线程执行，支持Windows及Linux/Apple/Android POSIX文件路径
不跟随扫描中遇到的目录链接，不处理移动端content URI；移动宿主需提供可访问本地路径
*/
class BatchPrinterFileSystem
{
public:
    /** 识别支持类型并输出小写扩展名，不访问文件
    @param [in] name 含扩展名的文件名
    @param [out] extension 非空；输出ASCII小写扩展名
    @return 支持类型或Unknown
    */
    static BatchPrinterFileType classify(const std::string& name, std::string* extension);

    /** 检查拖入的一个文件；拒绝目录，生成平台路径比较键
    @param [in] path UTF-8绝对文件路径，不允许嵌入NUL
    @param [out] info 非空，成功时返回文件信息
    @return 成功或具体路径、格式错误
    */
    static BatchPrinterResult inspectFile(const std::string& path, BatchPrinterFileInfo* info);

    /** 收集系统拖入的文件，保留有效项并报告无效项
    @param [in] paths UTF-8绝对文件路径，目录不递归导入
    @param [in] config 有效的资源预算
    @param [in] exitFlag 借用至函数返回；true请求取消
    @param [out] result 非空；成功、取消或限额均输出本次收集结果
    @return 本次收集终态，不代表已加入清单
    */
    static BatchPrinterResult collectFiles(const std::vector<std::string>& paths,
        const BatchPrinterCoreConfig& config, const std::atomic<bool>& exitFlag,
        BatchPrinterScanResult* result);

    /** 扫描目录；仅做慢IO，不修改Catalog，适合独立执行线程
    @param [in] directory UTF-8绝对目录路径
    @param [in] recursive 是否扫描子目录，不跟随目录链接
    @param [in] config 有效资源预算
    @param [in] exitFlag 借用至函数返回，在目录项及系统调用间检查
    @param [out] result 非空，输出候选和错误；取消不会触碰已有清单
    @return 本次扫描终态，不代表文件已导入
    */
    static BatchPrinterResult scanDirectory(const std::string& directory, bool recursive,
        const BatchPrinterCoreConfig& config, const std::atomic<bool>& exitFlag,
        BatchPrinterScanResult* result);

private:
    /** 查询目录或普通文件并规范化绝对路径
    @param [in] path UTF-8绝对路径
    @param [out] info 非空，路径及元信息
    @param [out] directory 非空，是否目录
    @param [out] link 非空，是否符号链接或重解析点
    @return 查询结果；普通文件格式不支持时返回UnsupportedFormat
    */
    static BatchPrinterResult readInfo(const std::string& path, BatchPrinterFileInfo* info,
        bool* directory, bool* link);

    /** 读取一个目录的名字，立即关闭系统枚举句柄
    @param [in] path 已规范化绝对目录路径
    @param [in] limit 允许返回的目录项上限
    @param [in] exitFlag 借用取消标记
    @param [out] names 非空，输出文件名，排除点及双点
    @return 完成、取消、限额或访问错误
    */
    static BatchPrinterResult listNames(const std::string& path, uint32_t limit,
        const std::atomic<bool>& exitFlag, std::vector<std::string>* names);
};

#endif