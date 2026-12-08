#pragma once
#include <cups/cups.h>
#include <stdint.h>
#include <vector>

/** 桌面 CUPS 后端先完整生成 PDF，再提交。安装目录只读时在内存预算内生成。 */
class BatchPrinterPrintSpool
{
public:
    explicit BatchPrinterPrintSpool(uint64_t memoryLimit);
    ~BatchPrinterPrintSpool();
    bool append(const void* bytes, size_t count);
    int submit(const char* printer, const char* title, int count, cups_option_t* options);
    const char* error() const;
private:
    BatchPrinterPrintSpool(const BatchPrinterPrintSpool&) = delete;
    BatchPrinterPrintSpool& operator=(const BatchPrinterPrintSpool&) = delete;
    int m_file;
    uint64_t m_limit;
    std::vector<char> m_path;
    std::vector<char> m_bytes;
    const char* m_error;
};
