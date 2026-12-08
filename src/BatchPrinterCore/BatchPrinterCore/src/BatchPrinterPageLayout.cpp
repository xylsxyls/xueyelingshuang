#include "BatchPrinterPageLayout.h"
#include <algorithm>
#include <limits>

// 一英寸固定等于25400微米，与输出DPI无关
static const int64_t kBatchPrinterUmPerInch = 25400;

BatchPrinterPageSpec::BatchPrinterPageSpec() :
m_widthUm(210000),
m_heightUm(297000),
m_leftUm(10160),
m_topUm(10160),
m_rightUm(10160),
m_bottomUm(10160)
{

}

bool BatchPrinterPageSpec::isValid() const
{
    if (m_widthUm <= 0 || m_widthUm > 5000000 || m_heightUm <= 0 || m_heightUm > 5000000 ||
        m_leftUm < 0 || m_topUm < 0 || m_rightUm < 0 || m_bottomUm < 0)
    {
        return false;
    }
    // 先逐项限定，再做减法，避免外部极大边距造成加法溢出
    return m_leftUm < m_widthUm && m_rightUm < m_widthUm - m_leftUm &&
        m_topUm < m_heightUm && m_bottomUm < m_heightUm - m_topUm;
}

BatchPrinterPixelRect::BatchPrinterPixelRect() :
m_x(0),
m_y(0),
m_width(0),
m_height(0)
{

}

BatchPrinterPageGeometry::BatchPrinterPageGeometry() :
m_width(0),
m_height(0)
{

}

/** 检查非负矩形及排他右下坐标能否以32位像素坐标表示
@param [in] rectangle 待校验矩形
@return 有效非空矩形返回true
*/
static bool IsValidPixelRect(const BatchPrinterPixelRect& rectangle)
{
    const int32_t maximum = (std::numeric_limits<int32_t>::max)();
    return rectangle.m_x >= 0 && rectangle.m_y >= 0 &&
        rectangle.m_width > 0 && rectangle.m_height > 0 &&
        rectangle.m_x <= maximum - rectangle.m_width &&
        rectangle.m_y <= maximum - rectangle.m_height;
}

BatchPrinterResult BatchPrinterPageLayout::calculate(const BatchPrinterPageSpec& page,
    uint32_t dpi, uint64_t maxPixels, BatchPrinterPageGeometry* geometry)
{
    if (geometry == nullptr || !page.isValid() || dpi == 0 || dpi > 2400 || maxPixels == 0)
    {
        return BatchPrinterInvalidArgument;
    }
    // 输入上界保证以下乘积不超过12000000000，使用64位中间值
    const int64_t width = (page.m_widthUm * dpi + kBatchPrinterUmPerInch - 1) / kBatchPrinterUmPerInch;
    const int64_t height = (page.m_heightUm * dpi + kBatchPrinterUmPerInch - 1) / kBatchPrinterUmPerInch;
    if (static_cast<uint64_t>(width) > maxPixels / static_cast<uint64_t>(height))
    {
        return BatchPrinterLimitExceeded;
    }
    const int64_t left = (page.m_leftUm * dpi + kBatchPrinterUmPerInch - 1) / kBatchPrinterUmPerInch;
    const int64_t top = (page.m_topUm * dpi + kBatchPrinterUmPerInch - 1) / kBatchPrinterUmPerInch;
    const int64_t right = (page.m_widthUm - page.m_rightUm) * dpi / kBatchPrinterUmPerInch;
    const int64_t bottom = (page.m_heightUm - page.m_bottomUm) * dpi / kBatchPrinterUmPerInch;
    if (right <= left || bottom <= top)
    {
        return BatchPrinterLimitExceeded;
    }
    BatchPrinterPageGeometry copy;
    copy.m_width = static_cast<int32_t>(width);
    copy.m_height = static_cast<int32_t>(height);
    copy.m_content.m_x = static_cast<int32_t>(left);
    copy.m_content.m_y = static_cast<int32_t>(top);
    copy.m_content.m_width = static_cast<int32_t>(right - left);
    copy.m_content.m_height = static_cast<int32_t>(bottom - top);
    *geometry = copy;
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterPageLayout::fitContent(uint32_t sourceWidth, uint32_t sourceHeight,
    const BatchPrinterPixelRect& available, BatchPrinterPixelRect* destination)
{
    if (destination == nullptr || sourceWidth == 0 || sourceWidth > 100000000 ||
        sourceHeight == 0 || sourceHeight > 100000000 || !IsValidPixelRect(available))
    {
        return BatchPrinterInvalidArgument;
    }
    int64_t width = available.m_width;
    int64_t height = available.m_height;
    if (width * sourceHeight <= height * sourceWidth)
    {
        height = width * sourceHeight / sourceWidth;
    }
    else
    {
        width = height * sourceWidth / sourceHeight;
    }
    if (width == 0 || height == 0)
    {
        return BatchPrinterLimitExceeded;
    }
    BatchPrinterPixelRect copy;
    copy.m_width = static_cast<int32_t>(width);
    copy.m_height = static_cast<int32_t>(height);
    copy.m_x = available.m_x + (available.m_width - copy.m_width) / 2;
    copy.m_y = available.m_y + (available.m_height - copy.m_height) / 2;
    *destination = copy;
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterPageLayout::intersect(const BatchPrinterPixelRect& content,
    const BatchPrinterPixelRect& printable, BatchPrinterPixelRect* intersection)
{
    if (intersection == nullptr || !IsValidPixelRect(content) || !IsValidPixelRect(printable))
    {
        return BatchPrinterInvalidArgument;
    }
    const int32_t left = (std::max)(content.m_x, printable.m_x);
    const int32_t top = (std::max)(content.m_y, printable.m_y);
    const int32_t right = (std::min)(content.m_x + content.m_width, printable.m_x + printable.m_width);
    const int32_t bottom = (std::min)(content.m_y + content.m_height, printable.m_y + printable.m_height);
    if (right <= left || bottom <= top)
    {
        return BatchPrinterInvalidArgument;
    }
    BatchPrinterPixelRect copy;
    copy.m_x = left;
    copy.m_y = top;
    copy.m_width = right - left;
    copy.m_height = bottom - top;
    *intersection = copy;
    return BatchPrinterSuccess;
}