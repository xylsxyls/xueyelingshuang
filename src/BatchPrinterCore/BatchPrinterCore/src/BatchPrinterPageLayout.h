#ifndef BATCH_PRINTER_PAGE_LAYOUT_H
#define BATCH_PRINTER_PAGE_LAYOUT_H

#include "BatchPrinterResult.h"
#include <stdint.h>

/** 已确定方向的物理纸张；尺寸与边距单位微米，不保存GUI缩放比例 */
class BatchPrinterPageSpec
{
public:
    /** 初始化A4纵向及四边0.4英寸边距，仅作为无设备预览的默认值
    @return 无
    */
    BatchPrinterPageSpec();

    /** 检查正尺寸、非负边距及非空内容区域
    @return 合法返回true
    */
    bool isValid() const;

public:
    // 已按本次方向确定的纸宽，单位微米，范围1至5000000
    int64_t m_widthUm;
    // 已按本次方向确定的纸高，单位微米，范围1至5000000
    int64_t m_heightUm;
    // 左边距，单位微米
    int64_t m_leftUm;
    // 上边距，单位微米
    int64_t m_topUm;
    // 右边距，单位微米
    int64_t m_rightUm;
    // 下边距，单位微米
    int64_t m_bottomUm;
};

/** 像素坐标矩形；左上包含，右下排他 */
class BatchPrinterPixelRect
{
public:
    /** 初始化空矩形
    @return 无
    */
    BatchPrinterPixelRect();

public:
    // 左端坐标，单位像素
    int32_t m_x;
    // 上端坐标，单位像素
    int32_t m_y;
    // 宽度，单位像素
    int32_t m_width;
    // 高度，单位像素
    int32_t m_height;
};

/** 一个DPI下的页面输出几何，不拥有图像缓冲 */
class BatchPrinterPageGeometry
{
public:
    /** 初始化空页面几何
    @return 无
    */
    BatchPrinterPageGeometry();

public:
    // 整页像素宽度
    int32_t m_width;
    // 整页像素高度
    int32_t m_height;
    // 保守向纸内取整的内容区域，不越过指定边距
    BatchPrinterPixelRect m_content;
};

/** Core共用页面计算；预览及打印传不同DPI，不在Qt中重算业务布局
本模块只处理物理单位与目标矩形，不能代替Word/Excel文本排版
*/
class BatchPrinterPageLayout
{
public:
    /** 计算整页及内容区域；内存分配前检查总像素数
    @param [in] page 已定方向的有效纸张
    @param [in] dpi 输出分辨率，单位像素每英寸，范围1至2400
    @param [in] maxPixels 本次输出最大像素数，大于0
    @param [out] geometry 非空；仅成功时替换
    @return 成功、无效参数或超过输出预算
    */
    static BatchPrinterResult calculate(const BatchPrinterPageSpec& page, uint32_t dpi,
        uint64_t maxPixels, BatchPrinterPageGeometry* geometry);

    /** 在目标区域内居中等比例缩放图片或已排版页面，允许放大
    @param [in] sourceWidth 原始宽度，范围1至100000000，和高度使用同一单位
    @param [in] sourceHeight 原始高度，范围1至100000000
    @param [in] available 有效非负像素矩形
    @param [out] destination 非空；仅成功时输出完整内容的居中矩形
    @return 成功或参数无效；小于一个像素的内容返回LimitExceeded
    */
    static BatchPrinterResult fitContent(uint32_t sourceWidth, uint32_t sourceHeight,
        const BatchPrinterPixelRect& available, BatchPrinterPixelRect* destination);

    /** 求配置内容区与打印机可打印区域的交集
    @param [in] content 配置内容区，相对物理整页原点
    @param [in] printable 驱动提供的可打印区，相对同一原点和DPI
    @param [out] intersection 非空，成功时输出交集
    @return 成功或无有效交集
    */
    static BatchPrinterResult intersect(const BatchPrinterPixelRect& content,
        const BatchPrinterPixelRect& printable, BatchPrinterPixelRect* intersection);
};

#endif