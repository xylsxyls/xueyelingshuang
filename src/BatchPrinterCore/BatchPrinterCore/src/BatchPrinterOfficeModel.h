#pragma once
#include "BatchPrinterBackend.h"

/** 排版使用的字符样式，尺寸单位为点 */
struct BatchPrinterTextStyle
{
    /** 初始化中文正文默认样式 */
    BatchPrinterTextStyle();
    std::string font;
    double size;
    uint32_t color;
    bool bold;
    bool italic;
    bool underline;
    bool strike;
};

/** 页面上已经定位的绘制操作 */
struct BatchPrinterOfficeMark
{
    /** 初始化无内容绘制操作 */
    BatchPrinterOfficeMark();
    // 0文本，1填充，2边框，3图片
    int kind;
    double x;
    double y;
    double width;
    double height;
    double lineWidth;
    BatchPrinterTextStyle style;
    std::string text;
    uint32_t fill;
};

/** 自研排版得到的纸张及绘制顺序 */
struct BatchPrinterOfficePage
{
    /** 初始化A4纸面 */
    BatchPrinterOfficePage();
    double width;
    double height;
    std::vector<BatchPrinterOfficeMark> marks;
};

/** 无Qt字体测量和页面栅格化，文档结构不依赖字体后端 */
class BatchPrinterOfficeCanvas
{
public:
    /** 测量单行文字
    @param [in] text UTF-8文字
    @param [in] style 样式
    @param [out] width 非空，点
    @return 字体测量结果
    */
    static BatchPrinterResult measure(const std::string& text, const BatchPrinterTextStyle& style, double* width);
    /** 栅格化已分页的绘制命令
    @param [in] source 自研排版页
    @param [in] available 输出像素预算矩形
    @param [in] exitFlag 协作取消
    @param [out] page 非空像素目标
    @param [out] detail 非空失败说明
    @return 栅格化结果
    */
    static BatchPrinterResult paint(const BatchPrinterOfficePage& source, const BatchPrinterPixelRect& available,
        const std::atomic<bool>& exitFlag, BatchPrinterRenderedPage* page, std::string* detail);
};