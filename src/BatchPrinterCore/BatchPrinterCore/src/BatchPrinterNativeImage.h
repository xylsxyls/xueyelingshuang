#ifndef BATCH_PRINTER_NATIVE_IMAGE_H
#define BATCH_PRINTER_NATIVE_IMAGE_H

#include "BatchPrinterBackend.h"

/** 原生图像解码服务，首帧语义沿用旧版，不持有UI对象 */
class BatchPrinterNativeImage
{
public:
    /** 读取图像第一帧到有界BGRA缓冲
    @param [in] path UTF-8绝对路径
    @param [in] maxPixels 最大源像素数
    @param [in] exitFlag 借用取消标记
    @param [out] image 非空，成功时拥有像素
    @return 实际解码结果
    */
    static BatchPrinterResult load(const std::string& path, uint64_t maxPixels,
        const std::atomic<bool>& exitFlag, BatchPrinterRenderedPage* image);
};

#endif