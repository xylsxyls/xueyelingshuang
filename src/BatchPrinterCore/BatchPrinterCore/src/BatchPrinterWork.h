#ifndef BATCH_PRINTER_WORK_H
#define BATCH_PRINTER_WORK_H

#include "BatchPrinterCoreC.h"
#include "BatchPrinterFileSystem.h"
#include "BatchPrinterBackend.h"

/** 一次操作的拥有型输入和结果；逻辑、IO、完成阶段顺序交接，取消标记原子共享 */
class BatchPrinterWork
{
public:
    /** 初始化空命令；输入复制在submit中完成
    @return 无
    */
    BatchPrinterWork();

public:
    // 请求身份
    uint64_t m_id;
    // 命令标量，所有指针字段复制后置空
    BpcCommand m_command;
    // 复制的输入路径
    std::vector<std::string> m_paths;
    // 复制的目标身份
    std::vector<uint64_t> m_fileIds;
    // 复制的目录
    std::string m_directory;
    // 复制的设备身份
    std::string m_printer;
    // 跨阶段协作取消
    std::atomic<bool> m_exit;
    // 实际结果
    BatchPrinterResult m_result;
    // 动态消息
    std::string m_detail;
    // 文件收集结果
    BatchPrinterScanResult m_scan;
    // 固定批次
    BatchPrinterBatchSnapshot m_batch;
    // 手动预览或编辑目标
    BatchPrinterFileEntry m_file;
    // 页面结果
    BatchPrinterRenderedPage m_page;
    // 打印机枚举结果
    std::vector<BatchPrinterDevice> m_devices;
    // 逐文件实际提交结果
    std::vector<BatchPrinterPrintOutcome> m_printResults;
};

#endif