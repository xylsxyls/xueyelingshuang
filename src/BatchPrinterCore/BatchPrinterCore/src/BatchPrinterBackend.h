#ifndef BATCH_PRINTER_BACKEND_H
#define BATCH_PRINTER_BACKEND_H

#include "BatchPrinterCoreConfig.h"
#include "BatchPrinterModels.h"
#include "BatchPrinterPageLayout.h"
#include <atomic>
#if defined(__APPLE__)
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE && !defined(BATCHPRINTER_IOS)
#define BATCHPRINTER_IOS 1
#endif
#endif

/** 原生设备信息，不含Qt或平台句柄 */
class BatchPrinterDevice
{
public:
    /** 初始化普通设备
    @return 无
    */
    BatchPrinterDevice();

public:
    // UTF-8设备名称
    std::string m_id;
    // 是否系统默认设备
    bool m_default;
};

/** 独占一页像素，顶向下BGRA，alpha已合成到白纸 */
class BatchPrinterRenderedPage
{
public:
    /** 初始化空页
    @return 无
    */
    BatchPrinterRenderedPage();

public:
    // 像素宽
    int32_t m_width;
    // 像素高
    int32_t m_height;
    // 每行字节数
    int32_t m_stride;
    // 文档总页数
    uint32_t m_pageCount;
    // 唯一拥有的像素
    std::vector<unsigned char> m_pixels;
};

/** 无Qt平台适配层；只由Core的IO执行线程调用，输出内存归Core */
class BatchPrinterBackend
{
public:
    /** 枚举本机打印机
    @param [out] devices 非空，成功时替换
    @param [out] detail 非空，失败说明
    @return 实际枚举结果
    */
    static BatchPrinterResult printers(std::vector<BatchPrinterDevice>* devices, std::string* detail);

    /** 读取所选设备默认纸型并应用文件方向。设备不可用时预览使用 A4。
    @param [in] printer UTF-8 打印机名称，空表示离线预览
    @param [in] orientation 文件方向
    @param [out] media 可空，CUPS 提交所用的纸型名称
    @return 已确定方向的物理纸面
    */
    static BatchPrinterPageSpec paperForPrinter(const std::string& printer,
        BatchPrinterOrientation orientation, std::string* media);

    /** 读取源文件并生成指定预览页，不修改源文件
    @param [in] file 当前文件及选项
    @param [in] pageIndex 从0开始的页号
    @param [in] dpi 输出分辨率
    @param [in] color 是否保留颜色
    @param [in] paper 当前设备与方向对应的纸面
    @param [in] config 不可变运行预算
    @param [in] exitFlag 取消标记，借用到返回
    @param [out] page 非空，成功时替换
    @param [out] detail 非空，错误信息
    @return 页面实际生成结果
    */
    static BatchPrinterResult render(const BatchPrinterFileEntry& file, uint32_t pageIndex,
        uint32_t dpi, bool color, const BatchPrinterPageSpec& paper, const BatchPrinterCoreConfig& config,
        const std::atomic<bool>& exitFlag, BatchPrinterRenderedPage* page, std::string* detail);

    /** 向系统提交一个文件，使用与预览相同的页面内容
    @param [in] file 本批固定的文件设置
    @param [in] settings 本批公共设置
    @param [in] config 不可变运行配置
    @param [in] exitFlag 协作取消标记
    @param [out] detail 非空，提交失败或作业身份说明
    @return 提交成功、失败、取消或提交结果未知
    */
    static BatchPrinterResult print(const BatchPrinterFileEntry& file,
        const BatchPrinterPrintSettings& settings, const BatchPrinterCoreConfig& config,
        const std::atomic<bool>& exitFlag, std::string* detail);

    /** 用系统默认程序打开文件供用户编辑保存，参数不通过shell拼接
    @param [in] path UTF-8绝对路径
    @param [out] detail 非空，失败说明
    @return 启动请求结果，不等同于用户已经完成编辑
    */
    static BatchPrinterResult openForEditing(const std::string& path, std::string* detail);
};

#endif
