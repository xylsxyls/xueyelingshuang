#include "BatchPrinterOffice.h"
#include "BatchPrinterBiff.h"
#include "CStringManager/CStringManagerAPI.h"
#include <algorithm>
#include "BatchPrinterNumberFormat.h"
#include <cmath>
#include <memory>
#include <stdio.h>
#include <stdlib.h>
#include <map>
#include <set>
#include <sstream>
#include <iomanip>

/** 读取可选数值，非法值不参与尺寸计算
@param [in] value 数值文本
@param [in] fallback 缺省值
@return 有限数值或缺省
*/
static double OfficeNumber(const std::string& value, double fallback)
{
    if (value.empty()) return fallback;
    char* end = nullptr;
    const double result = strtod(value.c_str(), &end);
    return end != value.c_str() && *end == '\0' && result > -1e10 && result < 1e10 ? result : fallback;
}

/** 按字宽选择可容纳的 UTF-8 片段，短行只测量一次
@param [in] text UTF-8 单行文字
@param [in] offset 起始字节位置
@param [in] style 字符样式
@param [in] width 可绘制宽度，单位点
@param [in] exitFlag 取消标记
@param [out] bytes 非空，返回完整字符的字节数
@return 字体测量或字符边界错误
*/
static BatchPrinterResult OfficeFitText(const std::string& text, size_t offset,
    const BatchPrinterTextStyle& style, double width, const std::atomic<bool>& exitFlag, size_t* bytes)
{
    if (bytes == nullptr || offset >= text.size() || !(width > 0))
    {
        return BatchPrinterInvalidArgument;
    }
    *bytes = 0;
    if (exitFlag.load())
    {
        return BatchPrinterCanceled;
    }
    const size_t end = (std::min)(text.size(), offset + 4096);
    std::vector<size_t> boundaries(1, 0);
    for (size_t cursor = offset; cursor < end;)
    {
        const unsigned char first = static_cast<unsigned char>(text[cursor]);
        const size_t count = first < 0x80 ? 1 : (first >= 0xc2 && first < 0xe0 ? 2 :
            (first >= 0xe0 && first < 0xf0 ? 3 : (first >= 0xf0 && first <= 0xf4 ? 4 : 0)));
        if (count == 0 || count > text.size() - cursor)
        {
            return BatchPrinterRenderFailed;
        }
        if (count > end - cursor)
        {
            break;
        }
        for (size_t index = 1; index < count; ++index)
        {
            if ((static_cast<unsigned char>(text[cursor + index]) & 0xc0) != 0x80)
            {
                return BatchPrinterRenderFailed;
            }
        }
        cursor += count;
        boundaries.push_back(cursor - offset);
    }
    if (boundaries.size() < 2)
    {
        return BatchPrinterRenderFailed;
    }
    double measured = 0;
    BatchPrinterResult result = BatchPrinterOfficeCanvas::measure(
        text.substr(offset, boundaries.back()), style, &measured);
    if (result != BatchPrinterSuccess)
    {
        return result;
    }
    if (measured <= width)
    {
        *bytes = boundaries.back();
        return BatchPrinterSuccess;
    }
    size_t low = 1, high = boundaries.size() - 2;
    while (low <= high)
    {
        if (exitFlag.load())
        {
            return BatchPrinterCanceled;
        }
        const size_t middle = low + (high - low) / 2;
        result = BatchPrinterOfficeCanvas::measure(text.substr(offset, boundaries[middle]), style, &measured);
        if (result != BatchPrinterSuccess)
        {
            return result;
        }
        if (measured <= width)
        {
            *bytes = boundaries[middle];
            low = middle + 1;
        }
        else
        {
            high = middle - 1;
        }
    }
    return *bytes == 0 ? BatchPrinterRenderFailed : BatchPrinterSuccess;
}

/** 将单元格正文按显式换行和可选自动换行拆为完整文字行
@param [in] text UTF-8 正文
@param [in] style 字符样式
@param [in] width 单元格正文宽度，单位点
@param [in] wrap 是否按宽度换行
@param [in] exitFlag 取消标记
@param [out] lines 非空行列表
@return 拆行结果
*/
static BatchPrinterResult OfficeCellLines(const std::string& text, const BatchPrinterTextStyle& style,
    double width, bool wrap, const std::atomic<bool>& exitFlag, std::vector<std::string>* lines)
{
    lines->clear();
    size_t position = 0;
    while (position <= text.size())
    {
        if (exitFlag.load())
        {
            return BatchPrinterCanceled;
        }
        const size_t end = text.find_first_of("\r\n", position);
        const std::string source = text.substr(position, end == std::string::npos ? end : end - position);
        if (!wrap || source.empty())
        {
            lines->push_back(source);
        }
        else
        {
            for (size_t offset = 0; offset < source.size();)
            {
                size_t bytes = 0;
                const BatchPrinterResult result = OfficeFitText(source, offset, style, width, exitFlag, &bytes);
                if (result != BatchPrinterSuccess)
                {
                    return result;
                }
                size_t consumed = bytes;
                if (offset + bytes < source.size())
                {
                    const size_t space = source.find_last_of(" \t", offset + bytes - 1);
                    if (space != std::string::npos && space > offset)
                    {
                        bytes = space - offset;
                        consumed = bytes + 1;
                    }
                }
                lines->push_back(source.substr(offset, bytes));
                offset += consumed;
                if (lines->size() > 10000)
                {
                    return BatchPrinterLimitExceeded;
                }
            }
        }
        if (lines->size() > 10000)
        {
            return BatchPrinterLimitExceeded;
        }
        if (end == std::string::npos)
        {
            break;
        }
        position = end + 1;
        if (text[end] == '\r' && position < text.size() && text[position] == '\n')
        {
            ++position;
        }
    }
    return BatchPrinterSuccess;
}

/** 读取包中的XML部件
@param [in] package 输入包
@param [in] path 部件路径
@param [in] exitFlag 协作取消
@param [out] root 非空节点输出
@param [out] detail 非空动态详情
@return 读取或解析结果
*/
static BatchPrinterResult OfficeXml(const BatchPrinterPackage& package, const std::string& path,
    const std::atomic<bool>& exitFlag, std::shared_ptr<BatchPrinterXmlNode>* root, std::string* detail)
{
    std::string xml;
    const BatchPrinterResult result = package.read(path, exitFlag, &xml);
    return result == BatchPrinterSuccess ? BatchPrinterXml::parse(xml, exitFlag, root, detail) : result;
}

/** 解析RGB颜色
@param [in] text 十六进制RGB或ARGB
@param [in] fallback 主题/自动色缺省
@return 0xRRGGBB
*/
static uint32_t OfficeRgb(const std::string& text, uint32_t fallback)
{
    if (text.size() != 6 && text.size() != 8) return fallback;
    const std::string rgb = text.substr(text.size() - 6);
    if (rgb.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) return fallback;
    return static_cast<uint32_t>(strtoul(rgb.c_str(), nullptr, 16));
}

/** 读取Word开关值
@param [in] node 属性节点，可空
@return 节点开启时为true
*/
static bool WordEnabled(const BatchPrinterXmlNode* node)
{
    return node != nullptr && node->attr("val") != "0" && node->attr("val") != "false" && node->attr("val") != "off";
}

/** 合并直接字符属性
@param [in] properties 属性节点，可空
@param [in,out] style 非空样式
*/
static void WordStyle(const BatchPrinterXmlNode* properties, BatchPrinterTextStyle* style)
{
    if (properties == nullptr) return;
    const BatchPrinterXmlNode* fonts = properties->child("rFonts");
    if (fonts != nullptr) style->font = fonts->attr("eastAsia", fonts->attr("ascii", style->font));
    const BatchPrinterXmlNode* size = properties->child("sz");
    if (size != nullptr) style->size = OfficeNumber(size->attr("val"), style->size * 2) / 2;
    const BatchPrinterXmlNode* color = properties->child("color");
    if (color != nullptr) style->color = OfficeRgb(color->attr("val"), style->color);
    if (properties->child("b") != nullptr) style->bold = WordEnabled(properties->child("b"));
    if (properties->child("i") != nullptr) style->italic = WordEnabled(properties->child("i"));
    if (properties->child("u") != nullptr) style->underline = properties->child("u")->attr("val") != "none";
    if (properties->child("strike") != nullptr) style->strike = WordEnabled(properties->child("strike"));
}

BatchPrinterWordSection::BatchPrinterWordSection() :
firstPage(0),
lastPage(0),
startNumber(1),
left(72),
right(72),
top(72),
bottom(72),
headerDistance(36),
footerDistance(36),
differentFirst(false),
oddEven(false),
numberFormat("decimal")
{
}

BatchPrinterWordLayout::BatchPrinterWordLayout(const BatchPrinterPackage& package, const std::atomic<bool>& exitFlag) :
m_package(package),
m_exit(exitFlag),
m_pages(nullptr),
m_detail(nullptr),
m_left(72),
m_right(72),
m_top(72),
m_bottom(72),
m_y(72),
m_pagePartMode(false),
m_fieldStage(0),
m_fieldNumber(1),
m_fieldTotalPages(1),
m_fieldSectionPages(1)
{
}

void BatchPrinterWordLayout::applyStyle(const std::string& id, BatchPrinterTextStyle* style, uint32_t depth) const
{
    if (!m_styles || depth > 32 || id.empty()) return;
    for (size_t index = 0; index < m_styles->children.size(); ++index)
    {
        const BatchPrinterXmlNode& node = *m_styles->children[index];
        if (BatchPrinterXml::localName(node.name) != "style" || node.attr("styleId") != id) continue;
        const BatchPrinterXmlNode* base = node.child("basedOn");
        if (base != nullptr) applyStyle(base->attr("val"), style, depth + 1);
        WordStyle(node.child("rPr"), style);
        return;
    }
}

BatchPrinterResult BatchPrinterWordLayout::ensureSpace(double height)
{
    if (m_exit.load()) return BatchPrinterCanceled;
    if (!(height >= 0 && height <= m_paper.height - m_top - m_bottom))
    {
        *m_detail = "Word line height exceeds the printable page height";
        return BatchPrinterRenderFailed;
    }
    if (m_y + height > m_paper.height - m_bottom && m_y > m_top)
    {
        if (m_pages->size() >= 10000) return BatchPrinterLimitExceeded;
        m_pages->push_back(m_paper);
        m_y = m_top;
    }
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterWordLayout::readRuns(const BatchPrinterXmlNode& node,
    const BatchPrinterTextStyle& inherited, std::vector<BatchPrinterOfficeRun>* runs)
{
    if (m_exit.load()) return BatchPrinterCanceled;
    const std::string name = BatchPrinterXml::localName(node.name);
    if (name == "pPr" || name == "rPr" || name == "bookmarkStart" || name == "bookmarkEnd" ||
        name == "proofErr" || name == "lastRenderedPageBreak" || name == "del") return BatchPrinterSuccess;
    BatchPrinterTextStyle style = inherited;
    if (name == "r")
    {
        const BatchPrinterXmlNode* properties = node.child("rPr");
        if (properties != nullptr && WordEnabled(properties->child("vanish"))) return BatchPrinterSuccess;
        if (properties != nullptr && properties->child("rStyle") != nullptr)
            applyStyle(properties->child("rStyle")->attr("val"), &style, 0);
        WordStyle(properties, &style);
    }
    if (m_pagePartMode && name == "fldSimple")
    {
        if (m_fieldStage != 0) return BatchPrinterUnsupportedFormat;
        BatchPrinterOfficeRun run;
        run.style = style;
        const BatchPrinterResult result = pageField(node.attr("instr"), &run.text);
        if (result == BatchPrinterSuccess) runs->push_back(run);
        return result;
    }
    if (m_pagePartMode && name == "fldChar")
    {
        const std::string type = node.attr("fldCharType");
        if (type == "begin" && m_fieldStage == 0)
        {
            m_fieldStage = 1;
            m_fieldCode.clear();
            return BatchPrinterSuccess;
        }
        if (type == "separate" && m_fieldStage == 1)
        {
            BatchPrinterOfficeRun run;
            run.style = style;
            const BatchPrinterResult result = pageField(m_fieldCode, &run.text);
            if (result != BatchPrinterSuccess) return result;
            runs->push_back(run);
            m_fieldStage = 2;
            return BatchPrinterSuccess;
        }
        if (type == "end" && m_fieldStage != 0)
        {
            if (m_fieldStage == 1)
            {
                BatchPrinterOfficeRun run;
                run.style = style;
                const BatchPrinterResult result = pageField(m_fieldCode, &run.text);
                if (result != BatchPrinterSuccess) return result;
                runs->push_back(run);
            }
            m_fieldStage = 0;
            m_fieldCode.clear();
            return BatchPrinterSuccess;
        }
        *m_detail = "Word header/footer field markers are invalid or nested";
        return BatchPrinterUnsupportedFormat;
    }
    if (m_pagePartMode && name == "instrText")
    {
        if (m_fieldStage != 1) return BatchPrinterUnsupportedFormat;
        m_fieldCode += node.content();
        return m_fieldCode.size() <= 4096 ? BatchPrinterSuccess : BatchPrinterLimitExceeded;
    }
    if (name == "t" || name == "tab" || name == "br" || name == "cr" || name == "noBreakHyphen" || name == "softHyphen")
    {
        if (m_pagePartMode && m_fieldStage != 0) return BatchPrinterSuccess;
        BatchPrinterOfficeRun run;
        run.style = style;
        run.text = name == "t" ? node.content() : (name == "tab" ? "\t" :
            (name == "noBreakHyphen" ? "\xe2\x80\x91" : (name == "softHyphen" ? "\xc2\xad" :
            (node.attr("type") == "page" ? "\f" : "\n"))));
        runs->push_back(run);
        return BatchPrinterSuccess;
    }
    if (name == "drawing" || name == "pict" || name == "object" || name == "oMath" || name == "oMathPara" ||
        name == "footnoteReference" || name == "endnoteReference" || name == "fldChar" || name == "instrText")
    {
        *m_detail = "Unsupported Word layout element: " + name;
        return BatchPrinterUnsupportedFormat;
    }
    for (size_t index = 0; index < node.children.size(); ++index)
    {
        const BatchPrinterResult result = readRuns(*node.children[index], style, runs);
        if (result != BatchPrinterSuccess) return result;
    }
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterWordLayout::paragraph(const BatchPrinterXmlNode& node, double left, double width)
{
    const BatchPrinterXmlNode* properties = node.child("pPr");
    BatchPrinterTextStyle style = m_defaultStyle;
    const BatchPrinterXmlNode* styleNode = properties == nullptr ? nullptr : properties->child("pStyle");
    applyStyle(styleNode == nullptr ? "Normal" : styleNode->attr("val"), &style, 0);
    WordStyle(properties == nullptr ? nullptr : properties->child("rPr"), &style);
    const BatchPrinterXmlNode* spacing = properties == nullptr ? nullptr : properties->child("spacing");
    const BatchPrinterXmlNode* indent = properties == nullptr ? nullptr : properties->child("ind");
    const BatchPrinterXmlNode* alignment = properties == nullptr ? nullptr : properties->child("jc");
    const std::string align = alignment == nullptr ? "left" : alignment->attr("val");
    const double before = spacing == nullptr ? 0 : OfficeNumber(spacing->attr("before"), 0) / 20;
    const double after = spacing == nullptr ? 0 : OfficeNumber(spacing->attr("after"), 0) / 20;
    const double first = indent == nullptr ? 0 :
        (OfficeNumber(indent->attr("firstLine"), 0) - OfficeNumber(indent->attr("hanging"), 0)) / 20;
    if (indent != nullptr)
    {
        const double inset = OfficeNumber(indent->attr("left"), 0) / 20;
        left += inset;
        width -= inset + OfficeNumber(indent->attr("right"), 0) / 20;
    }
    if (!(width > 1 && style.size > 0 && style.size <= 4096)) return BatchPrinterRenderFailed;
    if (properties != nullptr && properties->child("numPr") != nullptr)
    {
        *m_detail = "Word list numbering requires numbering layout";
        return BatchPrinterUnsupportedFormat;
    }
    if (properties != nullptr && WordEnabled(properties->child("pageBreakBefore")) && m_y > m_top)
    {
        if (m_pages->size() >= 10000) return BatchPrinterLimitExceeded;
        m_pages->push_back(m_paper);
        m_y = m_top;
    }
    m_y += before;
    std::vector<BatchPrinterOfficeRun> runs;
    BatchPrinterResult result = readRuns(node, style, &runs);
    if (result != BatchPrinterSuccess) return result;
    if (m_pagePartMode && m_fieldStage != 0)
    {
        *m_detail = "Word header/footer field is not closed in its paragraph";
        return BatchPrinterUnsupportedFormat;
    }
    std::vector<BatchPrinterOfficeMark> line;
    double used = 0;
    double lineFont = style.size;
    bool firstLine = true;
    const auto flushLine = [&](bool last) -> BatchPrinterResult
    {
        double height = lineFont * 1.2;
        if (spacing != nullptr)
        {
            const std::string rule = spacing->attr("lineRule", "auto");
            const double amount = OfficeNumber(spacing->attr("line"), 240);
            if (rule == "exact") height = amount / 20;
            else if (rule == "atLeast") height = (std::max)(height, amount / 20);
            else height *= amount / 240;
        }
        const BatchPrinterResult room = ensureSpace(height);
        if (room != BatchPrinterSuccess) return room;
        const double inset = firstLine ? first : 0;
        const double free = (std::max)(0.0, width - inset - used);
        double x = left + inset + (align == "center" ? free / 2 : (align == "right" ? free : 0));
        size_t gaps = 0;
        for (size_t index = 0; index < line.size(); ++index) if (line[index].text == " ") ++gaps;
        for (size_t index = 0; index < line.size(); ++index)
        {
            BatchPrinterOfficeMark mark = line[index];
            mark.x = x;
            mark.y = m_y + (lineFont - mark.style.size);
            mark.height = (std::max)(height, mark.style.size * 1.4);
            mark.width += 1.5;
            m_pages->back().marks.push_back(mark);
            x += line[index].width;
            if (!last && align == "both" && gaps != 0 && mark.text == " ") x += free / gaps;
        }
        m_y += height;
        line.clear();
        used = 0;
        lineFont = style.size;
        firstLine = false;
        return BatchPrinterSuccess;
    };
    for (size_t runIndex = 0; runIndex < runs.size(); ++runIndex)
    {
        const BatchPrinterOfficeRun& run = runs[runIndex];
        for (size_t position = 0; position < run.text.size();)
        {
            if (m_exit.load()) return BatchPrinterCanceled;
            const unsigned char ch = static_cast<unsigned char>(run.text[position]);
            if (ch == '\n' || ch == '\f')
            {
                result = flushLine(true);
                if (result != BatchPrinterSuccess) return result;
                ++position;
                if (ch == '\f')
                {
                    if (m_pages->size() >= 10000) return BatchPrinterLimitExceeded;
                    m_pages->push_back(m_paper);
                    m_y = m_top;
                }
                continue;
            }
            size_t count = ch < 128 ? 1 : (ch < 224 ? 2 : (ch < 240 ? 3 : 4));
            if (ch > 32 && ch < 128)
            {
                while (position + count < run.text.size() && static_cast<unsigned char>(run.text[position + count]) > 32 &&
                    static_cast<unsigned char>(run.text[position + count]) < 128) ++count;
            }
            count = (std::min)(count, run.text.size() - position);
            BatchPrinterOfficeMark mark;
            mark.style = run.style;
            mark.text = run.text.substr(position, count);
            if (ch == '\t')
            {
                mark.text.clear();
                mark.width = 36 - fmod(used, 36);
            }
            else
            {
                result = BatchPrinterOfficeCanvas::measure(mark.text, mark.style, &mark.width);
                if (result != BatchPrinterSuccess) return result;
            }
            const double usable = width - (firstLine ? first : 0);
            if (used + mark.width > usable && !line.empty())
            {
                result = flushLine(false);
                if (result != BatchPrinterSuccess) return result;
            }
            if (mark.width > width && count > 1 && ch < 128)
            {
                count = 1;
                mark.text = run.text.substr(position, count);
                result = BatchPrinterOfficeCanvas::measure(mark.text, mark.style, &mark.width);
                if (result != BatchPrinterSuccess) return result;
            }
            if (mark.width > width)
            {
                *m_detail = "Word glyph is wider than its paragraph or table cell";
                return BatchPrinterRenderFailed;
            }
            position += count;
            used += mark.width;
            lineFont = (std::max)(lineFont, run.style.size);
            line.push_back(mark);
        }
    }
    result = flushLine(true);
    m_y += after;
    return result;
}

BatchPrinterResult BatchPrinterWordLayout::table(const BatchPrinterXmlNode& node)
{
    const BatchPrinterXmlNode* grid = node.child("tblGrid");
    if (grid == nullptr) return BatchPrinterRenderFailed;
    std::vector<double> widths;
    double totalWidth = 0;
    for (size_t index = 0; index < grid->children.size(); ++index)
    {
        if (BatchPrinterXml::localName(grid->children[index]->name) != "gridCol") continue;
        const double width = OfficeNumber(grid->children[index]->attr("w"), 0) / 20;
        if (!(width > 0)) return BatchPrinterRenderFailed;
        widths.push_back(width);
        totalWidth += width;
    }
    if (widths.empty())
    {
        *m_detail = "Word table has no valid column grid";
        return BatchPrinterRenderFailed;
    }
    // Respect explicit table width (twips or 1/50 percent); auto tables may extend into margins.
    const BatchPrinterXmlNode* tableProperties = node.child("tblPr");
    const BatchPrinterXmlNode* tableWidth = tableProperties == nullptr ? nullptr : tableProperties->child("tblW");
    double desiredWidth = totalWidth;
    if (tableWidth != nullptr && tableWidth->attr("type") == "pct")
    {
        desiredWidth = (m_paper.width - m_left - m_right) * OfficeNumber(tableWidth->attr("w"), 5000) / 5000;
    }
    else if (tableWidth != nullptr && tableWidth->attr("type") == "dxa")
    {
        desiredWidth = OfficeNumber(tableWidth->attr("w"), totalWidth * 20) / 20;
    }
    if (!(desiredWidth > 0 && desiredWidth <= m_paper.width - m_left + 1))
    {
        *m_detail = "Word table extends beyond the paper edge";
        return BatchPrinterRenderFailed;
    }
    for (size_t column = 0; column < widths.size(); ++column)
    {
        widths[column] *= desiredWidth / totalWidth;
    }
    for (size_t rowIndex = 0; rowIndex < node.children.size(); ++rowIndex)
    {
        const BatchPrinterXmlNode& row = *node.children[rowIndex];
        if (BatchPrinterXml::localName(row.name) != "tr") continue;
        std::vector<BatchPrinterOfficeMark> rowMarks;
        double rowHeight = 16;
        double x = m_left;
        size_t col = 0;
        for (size_t cellIndex = 0; cellIndex < row.children.size(); ++cellIndex)
        {
            const BatchPrinterXmlNode& cell = *row.children[cellIndex];
            if (BatchPrinterXml::localName(cell.name) != "tc") continue;
            const BatchPrinterXmlNode* properties = cell.child("tcPr");
            const BatchPrinterXmlNode* spanNode = properties == nullptr ? nullptr : properties->child("gridSpan");
            const int span = spanNode == nullptr ? 1 : static_cast<int>(OfficeNumber(spanNode->attr("val"), 1));
            if (span < 1 || col + span > widths.size()) return BatchPrinterRenderFailed;
            if (properties != nullptr && properties->child("vMerge") != nullptr)
            {
                *m_detail = "Word vertical table merge requires merged-row layout";
                return BatchPrinterUnsupportedFormat;
            }
            double width = 0;
            for (int part = 0; part < span; ++part) width += widths[col++];
            std::vector<BatchPrinterOfficePage> scratch(1, m_paper);
            std::vector<BatchPrinterOfficePage>* actual = m_pages;
            const double savedY = m_y;
            const double savedTop = m_top;
            const double savedBottom = m_bottom;
            const double savedHeight = m_paper.height;
            m_pages = &scratch;
            m_y = 3;
            m_top = m_bottom = 0;
            // Measure the entire row before splitting it onto real pages.
            m_paper.height = 10000000;
            BatchPrinterResult result = BatchPrinterSuccess;
            for (size_t childIndex = 0; childIndex < cell.children.size(); ++childIndex)
            {
                const BatchPrinterXmlNode& child = *cell.children[childIndex];
                if (BatchPrinterXml::localName(child.name) == "p") result = paragraph(child, x + 4, width - 8);
                else if (BatchPrinterXml::localName(child.name) == "tbl") result = BatchPrinterUnsupportedFormat;
                if (result != BatchPrinterSuccess) break;
            }
            rowHeight = (std::max)(rowHeight, m_y + 3);
            m_pages = actual;
            m_y = savedY;
            m_top = savedTop;
            m_bottom = savedBottom;
            m_paper.height = savedHeight;
            if (result != BatchPrinterSuccess || scratch.size() != 1)
            {
                if (result == BatchPrinterSuccess)
                {
                    *m_detail = "Word table cell contains an unsupported explicit page break";
                }
                return result == BatchPrinterSuccess ? BatchPrinterUnsupportedFormat : result;
            }
            const BatchPrinterXmlNode* shading = properties == nullptr ? nullptr : properties->child("shd");
            BatchPrinterOfficeMark fill;
            fill.kind = 1;
            fill.x = x;
            fill.width = width;
            fill.fill = shading == nullptr ? 0xffffff : OfficeRgb(shading->attr("fill"), 0xffffff);
            rowMarks.push_back(fill);
            rowMarks.insert(rowMarks.end(), scratch[0].marks.begin(), scratch[0].marks.end());
            BatchPrinterOfficeMark border;
            border.kind = 2;
            border.x = x;
            border.width = width;
            rowMarks.push_back(border);
            x += width;
        }
        const double pageHeight = m_paper.height - m_top - m_bottom;
        // Keep ordinary rows together, and paginate rows longer than a page.
        if (rowHeight <= pageHeight)
        {
            const BatchPrinterResult room = ensureSpace(rowHeight);
            if (room != BatchPrinterSuccess)
            {
                return room;
            }
        }
        double consumed = 0;
        while (consumed < rowHeight)
        {
            if (m_exit.load())
            {
                return BatchPrinterCanceled;
            }
            double capacity = m_paper.height - m_bottom - m_y;
            double cut = (std::min)(rowHeight, consumed + capacity);
            // Cut at a line boundary so no text mark is lost or rendered twice.
            bool adjusted = true;
            while (adjusted && cut > consumed)
            {
                adjusted = false;
                for (size_t index = 0; index < rowMarks.size(); ++index)
                {
                    const BatchPrinterOfficeMark& mark = rowMarks[index];
                    if (mark.kind == 0 && mark.y >= consumed && mark.y < cut && mark.y + mark.style.size * 1.2 > cut)
                    {
                        cut = mark.y;
                        adjusted = true;
                    }
                }
            }
            if (cut <= consumed + 0.01)
            {
                if (m_y <= m_top)
                {
                    *m_detail = "Word table line is taller than a page";
                    return BatchPrinterRenderFailed;
                }
            }
            else
            {
                for (size_t index = 0; index < rowMarks.size(); ++index)
                {
                    BatchPrinterOfficeMark mark = rowMarks[index];
                    if (mark.kind == 0)
                    {
                        if (mark.y < consumed || mark.y >= cut)
                        {
                            continue;
                        }
                        mark.y += m_y - consumed;
                    }
                    else
                    {
                        mark.y = m_y;
                        mark.height = cut - consumed;
                    }
                    m_pages->back().marks.push_back(mark);
                }
                m_y += cut - consumed;
                consumed = cut;
            }
            if (consumed < rowHeight)
            {
                if (m_pages->size() >= 10000)
                {
                    *m_detail = "Word page count exceeds 10000";
                    return BatchPrinterLimitExceeded;
                }
                m_pages->push_back(m_paper);
                m_y = m_top;
            }
        }
    }
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterWordLayout::pageField(const std::string& instruction, std::string* text) const
{
    if (text == nullptr) return BatchPrinterInvalidArgument;
    std::istringstream tokens(instruction);
    std::string word;
    if (!(tokens >> word))
    {
        *m_detail = "Word header/footer field has no instruction";
        return BatchPrinterUnsupportedFormat;
    }
    for (size_t index = 0; index < word.size(); ++index)
        if (word[index] >= 'a' && word[index] <= 'z') word[index] -= 'a' - 'A';
    uint32_t number = 0;
    if (word == "PAGE") number = m_fieldNumber;
    else if (word == "NUMPAGES") number = m_fieldTotalPages;
    else if (word == "SECTIONPAGES") number = m_fieldSectionPages;
    else
    {
        *m_detail = "Unsupported Word header/footer field: " + word;
        return BatchPrinterUnsupportedFormat;
    }
    std::string format = word == "PAGE" ? m_fieldNumberFormat : "decimal";
    while (tokens >> word)
    {
        if (word != "\\*" || !(tokens >> word))
        {
            *m_detail = "Unsupported Word header/footer field switch";
            return BatchPrinterUnsupportedFormat;
        }
        for (size_t index = 0; index < word.size(); ++index)
            if (word[index] >= 'a' && word[index] <= 'z') word[index] -= 'a' - 'A';
        if (word == "ARABIC") format = "decimal";
        else if (word == "NUMBERINDASH") format = "numberInDash";
        else if (word != "MERGEFORMAT")
        {
            *m_detail = "Unsupported Word header/footer page number format: " + word;
            return BatchPrinterUnsupportedFormat;
        }
    }
    if (format == "decimal") *text = std::to_string(number);
    else if (format == "numberInDash") *text = "- " + std::to_string(number) + " -";
    else
    {
        *m_detail = "Unsupported Word page number format: " + format;
        return BatchPrinterUnsupportedFormat;
    }
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterWordLayout::loadSection(const BatchPrinterXmlNode* properties,
    const BatchPrinterWordSection* previous,
    const std::map<std::string, std::pair<std::string, std::string> >& relations,
    bool oddEven, BatchPrinterWordSection* section)
{
    if (section == nullptr) return BatchPrinterInvalidArgument;
    *section = previous == nullptr ? BatchPrinterWordSection() : *previous;
    if (previous != nullptr)
        section->startNumber = previous->startNumber +
            static_cast<uint32_t>(previous->lastPage - previous->firstPage);
    section->oddEven = oddEven;
    section->differentFirst = properties != nullptr && WordEnabled(properties->child("titlePg"));
    if (properties == nullptr) return BatchPrinterSuccess;
    const BatchPrinterXmlNode* size = properties->child("pgSz");
    const BatchPrinterXmlNode* margins = properties->child("pgMar");
    if (size != nullptr)
    {
        section->paper.width = OfficeNumber(size->attr("w"), section->paper.width * 20) / 20;
        section->paper.height = OfficeNumber(size->attr("h"), section->paper.height * 20) / 20;
    }
    if (margins != nullptr)
    {
        section->left = OfficeNumber(margins->attr("left"), section->left * 20) / 20;
        section->right = OfficeNumber(margins->attr("right"), section->right * 20) / 20;
        section->top = OfficeNumber(margins->attr("top"), section->top * 20) / 20;
        section->bottom = OfficeNumber(margins->attr("bottom"), section->bottom * 20) / 20;
        section->headerDistance = OfficeNumber(margins->attr("header"), section->headerDistance * 20) / 20;
        section->footerDistance = OfficeNumber(margins->attr("footer"), section->footerDistance * 20) / 20;
    }
    if (!(section->paper.width > section->left + section->right &&
        section->paper.height > section->top + section->bottom &&
        section->headerDistance >= 0 && section->footerDistance >= 0))
    {
        *m_detail = "Word section paper size or margins are invalid";
        return BatchPrinterRenderFailed;
    }
    const BatchPrinterXmlNode* pageNumber = properties->child("pgNumType");
    if (pageNumber != nullptr)
    {
        section->numberFormat = pageNumber->attr("fmt", section->numberFormat);
        const std::string start = pageNumber->attr("start");
        if (!start.empty())
        {
            char* end = nullptr;
            const unsigned long value = strtoul(start.c_str(), &end, 10);
            if (end == start.c_str() || *end != '\0' || value == 0 || value > 100000)
            {
                *m_detail = "Word section page number start is invalid";
                return BatchPrinterRenderFailed;
            }
            section->startNumber = static_cast<uint32_t>(value);
        }
    }
    std::set<std::string> referencedTypes;
    for (size_t index = 0; index < properties->children.size(); ++index)
    {
        if (m_exit.load()) return BatchPrinterCanceled;
        const BatchPrinterXmlNode& reference = *properties->children[index];
        const std::string kind = BatchPrinterXml::localName(reference.name);
        if (kind != "headerReference" && kind != "footerReference") continue;
        const std::string id = reference.attr("id");
        const std::string type = reference.attr("type");
        const auto relation = relations.find(id);
        if (id.empty() || (type != "default" && type != "first" && type != "even") ||
            relation == relations.end() || relation->second.first != (kind == "headerReference" ? "header" : "footer") ||
            !referencedTypes.insert(kind + type).second)
        {
            *m_detail = "Word header/footer relationship is missing or invalid";
            return BatchPrinterRenderFailed;
        }
        std::string target = relation->second.second;
        if (target.compare(0, 2, "./") == 0) target.erase(0, 2);
        if (!target.empty() && target[0] == '/') target.erase(0, 1);
        else target = "word/" + target;
        if (target.find("..") != std::string::npos || target.find('\\') != std::string::npos ||
            target.find(':') != std::string::npos || target.find('?') != std::string::npos ||
            !m_package.contains(target))
        {
            *m_detail = "Word header/footer target is outside the package or missing";
            return BatchPrinterRenderFailed;
        }
        std::shared_ptr<BatchPrinterXmlNode> part;
        const BatchPrinterResult result = OfficeXml(m_package, target, m_exit, &part, m_detail);
        if (result != BatchPrinterSuccess) return result;
        if (BatchPrinterXml::localName(part->name) != (kind == "headerReference" ? "hdr" : "ftr"))
        {
            *m_detail = "Word header/footer part has an unexpected root";
            return BatchPrinterRenderFailed;
        }
        std::map<std::string, std::shared_ptr<BatchPrinterXmlNode> >& parts =
            kind == "headerReference" ? section->headers : section->footers;
        parts[type] = part;
    }
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterWordLayout::renderPagePart(const BatchPrinterXmlNode& part,
    const BatchPrinterWordSection& section, bool footer, uint32_t number, uint32_t totalPages,
    uint32_t sectionPages, std::vector<BatchPrinterOfficeMark>* marks, double* used)
{
    if (marks == nullptr || used == nullptr) return BatchPrinterInvalidArgument;
    std::vector<BatchPrinterOfficePage> scratch(1, section.paper);
    std::vector<BatchPrinterOfficePage>* savedPages = m_pages;
    const BatchPrinterOfficePage savedPaper = m_paper;
    const double savedLeft = m_left, savedRight = m_right, savedTop = m_top;
    const double savedBottom = m_bottom, savedY = m_y;
    m_pages = &scratch;
    m_paper = section.paper;
    m_paper.height = 10000000;
    m_left = section.left;
    m_right = section.right;
    m_top = m_bottom = 0;
    m_y = footer ? 0 : section.headerDistance;
    m_pagePartMode = true;
    m_fieldStage = 0;
    m_fieldCode.clear();
    m_fieldNumber = number;
    m_fieldTotalPages = totalPages;
    m_fieldSectionPages = sectionPages;
    m_fieldNumberFormat = section.numberFormat;
    BatchPrinterResult result = BatchPrinterSuccess;
    for (size_t index = 0; index < part.children.size(); ++index)
    {
        if (m_exit.load()) { result = BatchPrinterCanceled; break; }
        const BatchPrinterXmlNode& child = *part.children[index];
        const std::string name = BatchPrinterXml::localName(child.name);
        if (name == "p") result = paragraph(child, m_left, section.paper.width - m_left - m_right);
        else if (name == "tbl") result = table(child);
        else if (!name.empty() && name != "bookmarkStart" && name != "bookmarkEnd")
        {
            *m_detail = "Unsupported Word header/footer element: " + name;
            result = BatchPrinterUnsupportedFormat;
        }
        if (result != BatchPrinterSuccess) break;
    }
    const double height = m_y - (footer ? 0 : section.headerDistance);
    m_pagePartMode = false;
    m_fieldStage = 0;
    m_pages = savedPages;
    m_paper = savedPaper;
    m_left = savedLeft; m_right = savedRight; m_top = savedTop;
    m_bottom = savedBottom; m_y = savedY;
    if (result != BatchPrinterSuccess) return result;
    if (scratch.size() != 1 || height < 0 || height > section.paper.height)
    {
        *m_detail = "Word header/footer exceeds the paper height";
        return BatchPrinterRenderFailed;
    }
    const double offset = footer ? section.paper.height - section.footerDistance - height : 0;
    if (offset < 0 || (!footer && section.headerDistance + height > section.paper.height))
    {
        *m_detail = "Word header/footer extends outside the paper";
        return BatchPrinterRenderFailed;
    }
    *marks = scratch.front().marks;
    for (size_t index = 0; index < marks->size(); ++index) (*marks)[index].y += offset;
    *used = height;
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterWordLayout::prepareSection(BatchPrinterWordSection* section)
{
    if (section == nullptr) return BatchPrinterInvalidArgument;
    m_paper = section->paper;
    m_left = section->left;
    m_right = section->right;
    m_top = section->top;
    m_bottom = section->bottom;
    for (int kind = 0; kind < 2; ++kind)
    {
        const std::map<std::string, std::shared_ptr<BatchPrinterXmlNode> >& parts =
            kind == 0 ? section->headers : section->footers;
        for (auto item = parts.begin(); item != parts.end(); ++item)
        {
            if ((item->first == "first" && !section->differentFirst) ||
                (item->first == "even" && !section->oddEven)) continue;
            std::vector<BatchPrinterOfficeMark> marks;
            double used = 0;
            const BatchPrinterResult result = renderPagePart(*item->second, *section, kind == 1,
                section->startNumber, 1, 1, &marks, &used);
            if (result != BatchPrinterSuccess) return result;
            if (kind == 0) m_top = (std::max)(m_top, section->headerDistance + used);
            else m_bottom = (std::max)(m_bottom, section->footerDistance + used);
        }
    }
    if (!(m_paper.width > m_left + m_right && m_paper.height > m_top + m_bottom))
    {
        *m_detail = "Word header/footer leaves no printable body area";
        return BatchPrinterRenderFailed;
    }
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterWordLayout::run(std::vector<BatchPrinterOfficePage>* pages, std::string* detail)
{
    if (pages == nullptr || detail == nullptr) return BatchPrinterInvalidArgument;
    m_pages = pages;
    m_detail = detail;
    std::shared_ptr<BatchPrinterXmlNode> document;
    BatchPrinterResult result = OfficeXml(m_package, "word/document.xml", m_exit, &document, detail);
    if (result != BatchPrinterSuccess) return result;
    const BatchPrinterXmlNode* body = document->child("body");
    if (body == nullptr) return BatchPrinterRenderFailed;
    if (m_package.contains("word/styles.xml"))
    {
        result = OfficeXml(m_package, "word/styles.xml", m_exit, &m_styles, detail);
        if (result != BatchPrinterSuccess) return result;
        const BatchPrinterXmlNode* defaults = m_styles->child("docDefaults");
        const BatchPrinterXmlNode* run = defaults == nullptr ? nullptr : defaults->child("rPrDefault");
        WordStyle(run == nullptr ? nullptr : run->child("rPr"), &m_defaultStyle);
    }
    bool oddEven = false;
    if (m_package.contains("word/settings.xml"))
    {
        std::shared_ptr<BatchPrinterXmlNode> settings;
        result = OfficeXml(m_package, "word/settings.xml", m_exit, &settings, detail);
        if (result != BatchPrinterSuccess) return result;
        oddEven = WordEnabled(settings->child("evenAndOddHeaders"));
    }
    std::map<std::string, std::pair<std::string, std::string> > relations;
    if (m_package.contains("word/_rels/document.xml.rels"))
    {
        std::shared_ptr<BatchPrinterXmlNode> links;
        result = OfficeXml(m_package, "word/_rels/document.xml.rels", m_exit, &links, detail);
        if (result != BatchPrinterSuccess) return result;
        for (size_t index = 0; index < links->children.size(); ++index)
        {
            const BatchPrinterXmlNode& link = *links->children[index];
            if (BatchPrinterXml::localName(link.name) != "Relationship") continue;
            const std::string type = link.attr("Type");
            const std::string kind = type.size() >= 7 && type.compare(type.size() - 7, 7, "/header") == 0 ?
                "header" : (type.size() >= 7 && type.compare(type.size() - 7, 7, "/footer") == 0 ? "footer" : "");
            if (kind.empty()) continue;
            if (link.attr("TargetMode", "Internal") != "Internal" ||
                !relations.insert(std::make_pair(link.attr("Id"),
                    std::make_pair(kind, link.attr("Target")))).second)
            {
                *detail = "Word header/footer relationship is external or duplicated";
                return BatchPrinterUnsupportedFormat;
            }
        }
    }
    std::vector<const BatchPrinterXmlNode*> declarations;
    for (size_t index = 0; index < body->children.size(); ++index)
    {
        const BatchPrinterXmlNode& node = *body->children[index];
        if (BatchPrinterXml::localName(node.name) != "p") continue;
        const BatchPrinterXmlNode* properties = node.child("pPr");
        const BatchPrinterXmlNode* section = properties == nullptr ? nullptr : properties->child("sectPr");
        if (section != nullptr) declarations.push_back(section);
    }
    declarations.push_back(body->child("sectPr"));
    BatchPrinterWordSection active;
    result = loadSection(declarations.front(), nullptr, relations, oddEven, &active);
    if (result != BatchPrinterSuccess) return result;
    result = prepareSection(&active);
    if (result != BatchPrinterSuccess) return result;
    pages->clear();
    pages->push_back(m_paper);
    m_y = m_top;
    std::vector<BatchPrinterWordSection> sections;
    size_t declaration = 0;
    for (size_t index = 0; index < body->children.size(); ++index)
    {
        if (m_exit.load()) return BatchPrinterCanceled;
        const BatchPrinterXmlNode& node = *body->children[index];
        const std::string name = BatchPrinterXml::localName(node.name);
        if (name == "p") result = paragraph(node, m_left, m_paper.width - m_left - m_right);
        else if (name == "tbl") result = table(node);
        else if (!name.empty() && name != "sectPr" && name != "bookmarkStart" && name != "bookmarkEnd")
        {
            *detail = "Unsupported Word body element: " + name;
            result = BatchPrinterUnsupportedFormat;
        }
        if (result != BatchPrinterSuccess) return result;
        const BatchPrinterXmlNode* paragraphProperties = name == "p" ? node.child("pPr") : nullptr;
        if (paragraphProperties != nullptr && paragraphProperties->child("sectPr") != nullptr)
        {
            active.lastPage = pages->size();
            sections.push_back(active);
            if (++declaration >= declarations.size() || pages->size() >= 10000)
                return BatchPrinterLimitExceeded;
            const BatchPrinterXmlNode* nextProperties = declarations[declaration];
            const BatchPrinterXmlNode* nextType = nextProperties == nullptr ? nullptr : nextProperties->child("type");
            if (nextType != nullptr && nextType->attr("val", "nextPage") != "nextPage")
            {
                *detail = "Word continuous or odd/even section breaks need separate layout";
                return BatchPrinterUnsupportedFormat;
            }
            BatchPrinterWordSection next;
            result = loadSection(nextProperties, &active, relations, oddEven, &next);
            if (result != BatchPrinterSuccess) return result;
            next.firstPage = pages->size();
            result = prepareSection(&next);
            if (result != BatchPrinterSuccess) return result;
            pages->push_back(m_paper);
            m_y = m_top;
            active = next;
        }
    }
    active.lastPage = pages->size();
    sections.push_back(active);
    for (size_t sectionIndex = 0; sectionIndex < sections.size(); ++sectionIndex)
    {
        const BatchPrinterWordSection& section = sections[sectionIndex];
        for (size_t pageIndex = section.firstPage; pageIndex < section.lastPage; ++pageIndex)
        {
            if (m_exit.load()) return BatchPrinterCanceled;
            const uint32_t number = section.startNumber + static_cast<uint32_t>(pageIndex - section.firstPage);
            const uint32_t total = static_cast<uint32_t>(pages->size());
            const uint32_t count = static_cast<uint32_t>(section.lastPage - section.firstPage);
            const std::string type = section.differentFirst && pageIndex == section.firstPage ?
                "first" : (section.oddEven && number % 2 == 0 ? "even" : "default");
            for (int kind = 0; kind < 2; ++kind)
            {
                const std::map<std::string, std::shared_ptr<BatchPrinterXmlNode> >& parts =
                    kind == 0 ? section.headers : section.footers;
                const auto part = parts.find(type);
                if (part == parts.end()) continue;
                std::vector<BatchPrinterOfficeMark> marks;
                double used = 0;
                result = renderPagePart(*part->second, section, kind == 1,
                    number, total, count, &marks, &used);
                if (result != BatchPrinterSuccess) return result;
                pages->at(pageIndex).marks.insert(pages->at(pageIndex).marks.end(), marks.begin(), marks.end());
            }
        }
    }
    return BatchPrinterSuccess;
}

static void LegacyAppendUtf8(uint32_t value, std::string* text);

static std::string PlainLower(const std::string& value)
{
    std::string lower = value;
    for (size_t index = 0; index < lower.size(); ++index)
        if (lower[index] >= 'A' && lower[index] <= 'Z') lower[index] += 'a' - 'A';
    return lower;
}

/** 将文档中的 GBK 文本转换为 UTF-8，拒绝作为正文显示的二进制控制字符。
@param [in] source 原始文档字节
@param [out] output 转换成功的正文
@return 文本和编码均有效时返回 true
*/
static bool PlainDecodeGbk(const std::string& source, std::string* output)
{
    for (size_t index = 0; index < source.size(); ++index)
    {
        const unsigned char byte = static_cast<unsigned char>(source[index]);
        if (byte < 0x20 && byte != '\t' && byte != '\n' && byte != '\r') return false;
    }
    return CStringManager::GbkToUtf8(source, *output);
}

static BatchPrinterResult PlainHtmlText(const std::string& source, std::string* output, std::string* detail)
{
    output->clear();
    const std::string lower = PlainLower(source);
    for (size_t index = 0; index < source.size();)
    {
        if (source[index] == '<')
        {
            if (lower.compare(index, 4, "<!--") == 0)
            {
                const size_t end = lower.find("-->", index + 4);
                if (end == std::string::npos) return BatchPrinterRenderFailed;
                index = end + 3; continue;
            }
            size_t end = index + 1;
            char quote = 0;
            for (; end < source.size(); ++end)
            {
                if (quote != 0) { if (source[end] == quote) quote = 0; }
                else if (source[end] == '"' || source[end] == '\'') quote = source[end];
                else if (source[end] == '>') break;
            }
            if (end == source.size()) { *detail = "HTML tag is not closed"; return BatchPrinterRenderFailed; }
            size_t start = index + 1;
            while (start < end && (lower[start] == '/' || lower[start] == ' ')) ++start;
            size_t stop = start;
            while (stop < end && ((lower[stop] >= 'a' && lower[stop] <= 'z') ||
                (lower[stop] >= '0' && lower[stop] <= '9'))) ++stop;
            const std::string name = lower.substr(start, stop - start);
            if (name == "script" || name == "style" || name == "head")
            {
                if (source[index + 1] != '/')
                {
                    const size_t close = lower.find("</" + name, end + 1);
                    if (close == std::string::npos) return BatchPrinterRenderFailed;
                    index = close; continue;
                }
            }
            if (name == "br" || name == "p" || name == "div" || name == "tr" ||
                name == "li" || name == "h1" || name == "h2" || name == "h3")
            {
                if (!output->empty() && output->back() != '\n') output->push_back('\n');
            }
            else if ((name == "td" || name == "th") && source[index + 1] == '/') *output += "  |  ";
            index = end + 1;
        }
        else if (source[index] == '&')
        {
            const size_t end = source.find(';', index + 1);
            if (end != std::string::npos && end - index <= 12)
            {
                const std::string entity = source.substr(index + 1, end - index - 1);
                uint32_t code = 0;
                if (entity == "amp") code = '&';
                else if (entity == "lt") code = '<';
                else if (entity == "gt") code = '>';
                else if (entity == "quot") code = '"';
                else if (entity == "apos") code = '\'';
                else if (entity == "nbsp") code = ' ';
                else if (!entity.empty() && entity[0] == '#')
                {
                    const bool hex = entity.size() > 2 && (entity[1] == 'x' || entity[1] == 'X');
                    const size_t first = hex ? 2 : 1;
                    code = 0;
                    for (size_t pos = first; pos < entity.size(); ++pos)
                    {
                        const char ch = entity[pos];
                        const int digit = ch >= '0' && ch <= '9' ? ch - '0' :
                            (hex && ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 :
                            (hex && ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1));
                        if (digit < 0) { code = 0; break; }
                        code = code * (hex ? 16 : 10) + digit;
                        if (code > 0x10ffff) { code = 0; break; }
                    }
                }
                if (code != 0 && !(code >= 0xd800 && code <= 0xdfff))
                { LegacyAppendUtf8(code, output); index = end + 1; continue; }
            }
            output->push_back(source[index++]);
        }
        else output->push_back(source[index++]);
        if (output->size() > 16u * 1024 * 1024) return BatchPrinterLimitExceeded;
    }
    return BatchPrinterSuccess;
}

static BatchPrinterResult PlainRtfText(const std::string& source, std::string* output, std::string* detail)
{
    output->clear();
    if (source.compare(0, 5, "{\\rtf") != 0)
    { *detail = "RTF header is missing"; return BatchPrinterUnsupportedFormat; }
    struct State { bool hidden; int uc; State() : hidden(false), uc(1) {} };
    std::vector<State> stack(1);
    int codePage = 0;
    std::string escaped;
    const auto flushEscaped = [&]() -> BatchPrinterResult
    {
        if (escaped.empty()) return BatchPrinterSuccess;
        if (codePage != 936)
        { *detail = "RTF escaped bytes use an unsupported code page"; return BatchPrinterUnsupportedFormat; }
        std::string decoded;
        if (!PlainDecodeGbk(escaped, &decoded))
        { *detail = "RTF contains an invalid GBK byte sequence"; return BatchPrinterRenderFailed; }
        *output += decoded;
        escaped.clear();
        return BatchPrinterSuccess;
    };
    for (size_t index = 0; index < source.size();)
    {
        const char value = source[index++];
        if (value != '\\')
        {
            const BatchPrinterResult flushed = flushEscaped();
            if (flushed != BatchPrinterSuccess) return flushed;
        }
        if (value == '{')
        {
            if (stack.size() >= 64) return BatchPrinterLimitExceeded;
            stack.push_back(stack.back()); continue;
        }
        if (value == '}')
        {
            if (stack.size() <= 1) return BatchPrinterRenderFailed;
            stack.pop_back(); continue;
        }
        if (value != '\\')
        {
            if (!stack.back().hidden && value != '\r' && value != '\n') output->push_back(value);
            continue;
        }
        if (index >= source.size()) return BatchPrinterRenderFailed;
        const char next = source[index++];
        if (next != '\'')
        {
            const BatchPrinterResult flushed = flushEscaped();
            if (flushed != BatchPrinterSuccess) return flushed;
        }
        if (next == '\\' || next == '{' || next == '}')
        { if (!stack.back().hidden) output->push_back(next); continue; }
        if (next == '*') { stack.back().hidden = true; continue; }
        if (next == '\'')
        {
            if (source.size() - index < 2) return BatchPrinterRenderFailed;
            const std::string hex = source.substr(index, 2); index += 2;
            char* end = nullptr;
            const unsigned long code = strtoul(hex.c_str(), &end, 16);
            if (*end != '\0') return BatchPrinterRenderFailed;
            if (!stack.back().hidden)
            {
                if (codePage == 936)
                {
                    // GBK 的尾字节可以小于 0x80，连续转义字节须整体解码。
                    escaped.push_back(static_cast<char>(code));
                }
                else if (code >= 0x80)
                {
                    *detail = "RTF escaped bytes use an unsupported code page";
                    return BatchPrinterUnsupportedFormat;
                }
                else
                {
                    const BatchPrinterResult flushed = flushEscaped();
                    if (flushed != BatchPrinterSuccess) return flushed;
                    output->push_back(static_cast<char>(code));
                }
            }
            continue;
        }
        if (!((next >= 'a' && next <= 'z') || (next >= 'A' && next <= 'Z')))
        {
            if (!stack.back().hidden && next == '~') output->push_back(' ');
            continue;
        }
        const size_t start = index - 1;
        while (index < source.size() && ((source[index] >= 'a' && source[index] <= 'z') ||
            (source[index] >= 'A' && source[index] <= 'Z'))) ++index;
        const std::string word = source.substr(start, index - start);
        bool negative = false;
        if (index < source.size() && source[index] == '-') { negative = true; ++index; }
        int number = 0;
        const size_t numberStart = index;
        while (index < source.size() && source[index] >= '0' && source[index] <= '9')
        {
            if (number > 1000000) return BatchPrinterLimitExceeded;
            number = number * 10 + source[index++] - '0';
        }
        const bool hasNumber = index != numberStart;
        if (index < source.size() && source[index] == ' ') ++index;
        if (word == "ansicpg" && hasNumber) codePage = number;
        if (word == "fonttbl" || word == "colortbl" || word == "stylesheet" || word == "info" ||
            word == "pict" || word == "object" || word == "header" || word == "footer")
            stack.back().hidden = true;
        if (word == "uc" && hasNumber) stack.back().uc = (std::min)(number, 8);
        if (word == "bin" && hasNumber)
        {
            if (static_cast<size_t>(number) > source.size() - index) return BatchPrinterRenderFailed;
            index += number;
        }
        if (stack.back().hidden) continue;
        if (word == "par" || word == "line" || word == "row") output->push_back('\n');
        else if (word == "tab") output->append("    ");
        else if (word == "cell") output->append("  |  ");
        else if (word == "u" && hasNumber)
        {
            const uint32_t code = static_cast<uint16_t>(negative ? -number : number);
            if (code >= 0xd800 && code <= 0xdfff)
            { *detail = "RTF surrogate pair needs Unicode sequence support"; return BatchPrinterUnsupportedFormat; }
            LegacyAppendUtf8(code, output);
            for (int skip = 0; skip < stack.back().uc && index < source.size(); ++skip)
            {
                if (source[index] == '\\' && index + 3 < source.size() && source[index + 1] == '\'') index += 4;
                else ++index;
            }
        }
        if (output->size() > 16u * 1024 * 1024) return BatchPrinterLimitExceeded;
    }
    if (stack.size() != 1) return BatchPrinterRenderFailed;
    const BatchPrinterResult flushed = flushEscaped();
    if (flushed != BatchPrinterSuccess) return flushed;
    return BatchPrinterSuccess;
}

static uint16_t LegacyU16(const unsigned char* data);
static uint32_t LegacyU32(const unsigned char* data);
static bool PlainUtf8Valid(const std::string& text);

static BatchPrinterResult PlainDbfText(const std::string& bytes, std::string* output, std::string* detail)
{
    output->clear();
    if (bytes.size() < 33 || (static_cast<unsigned char>(bytes[0]) != 0x03 &&
        static_cast<unsigned char>(bytes[0]) != 0x83))
    { *detail = "Only dBASE III DBF tables are currently supported"; return BatchPrinterUnsupportedFormat; }
    const unsigned char* data = reinterpret_cast<const unsigned char*>(bytes.data());
    const uint32_t records = LegacyU32(data + 4);
    const size_t headerSize = LegacyU16(data + 8);
    const size_t recordSize = LegacyU16(data + 10);
    if (headerSize < 65 || headerSize > bytes.size() || recordSize < 2 ||
        (headerSize - 33) % 32 != 0 || data[headerSize - 1] != 0x0d ||
        records > 100000 || records > (bytes.size() - headerSize) / recordSize)
    { *detail = "DBF header, field descriptors or record count is invalid"; return BatchPrinterRenderFailed; }
    const size_t fields = (headerSize - 33) / 32;
    if (fields == 0 || fields > 128) return BatchPrinterLimitExceeded;
    size_t totalWidth = 1;
    std::vector<size_t> widths;
    for (size_t field = 0; field < fields; ++field)
    {
        const unsigned char* descriptor = data + 32 + field * 32;
        const char kind = static_cast<char>(descriptor[11]);
        const size_t width = descriptor[16];
        if (width == 0 || (kind != 'C' && kind != 'N' && kind != 'F' && kind != 'D' && kind != 'L'))
        { *detail = "DBF has an unsupported field type"; return BatchPrinterUnsupportedFormat; }
        totalWidth += width;
        widths.push_back(width);
        size_t length = 0;
        while (length < 11 && descriptor[length] != 0) ++length;
        std::string name(reinterpret_cast<const char*>(descriptor), length);
        if (data[29] == 0x4d || data[29] == 0x7a)
        {
            std::string decoded;
            if (!PlainDecodeGbk(name, &decoded)) return BatchPrinterRenderFailed;
            name.swap(decoded);
        }
        else if (!PlainUtf8Valid(name)) return BatchPrinterUnsupportedFormat;
        if (field != 0) *output += "  |  ";
        *output += name;
    }
    if (totalWidth != recordSize)
    { *detail = "DBF record width does not match fields"; return BatchPrinterRenderFailed; }
    for (uint32_t row = 0; row < records; ++row)
    {
        const size_t start = headerSize + static_cast<size_t>(row) * recordSize;
        if (bytes[start] == '*') continue;
        if (bytes[start] != ' ') return BatchPrinterRenderFailed;
        output->push_back('\n');
        size_t position = start + 1;
        for (size_t field = 0; field < fields; ++field)
        {
            if (field != 0) *output += "  |  ";
            std::string value = bytes.substr(position, widths[field]);
            position += widths[field];
            const size_t first = value.find_first_not_of(' ');
            const size_t last = value.find_last_not_of(' ');
            if (first != std::string::npos) value = value.substr(first, last - first + 1);
            else value.clear();
            if (data[29] == 0x4d || data[29] == 0x7a)
            {
                std::string decoded;
                if (!PlainDecodeGbk(value, &decoded)) return BatchPrinterRenderFailed;
                value.swap(decoded);
            }
            else if (!PlainUtf8Valid(value))
            { *detail = "DBF character encoding is not UTF-8 or tagged CP936"; return BatchPrinterUnsupportedFormat; }
            *output += value;
        }
        if (output->size() > 16u * 1024 * 1024) return BatchPrinterLimitExceeded;
    }
    return BatchPrinterSuccess;
}

static int PlainHex(char value)
{
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    return -1;
}

static BatchPrinterResult PlainMhtmlPart(const std::string& source, std::string* html, std::string* detail)
{
    const std::string lower = PlainLower(source);
    const size_t part = lower.find("content-type: text/html");
    if (part == std::string::npos)
    { *detail = "MHTML has no text/html part"; return BatchPrinterUnsupportedFormat; }
    size_t body = source.find("\r\n\r\n", part);
    const size_t alternate = source.find("\n\n", part);
    size_t separator = 4;
    if (body == std::string::npos || (alternate != std::string::npos && alternate < body))
    { body = alternate; separator = 2; }
    if (body == std::string::npos) return BatchPrinterRenderFailed;
    const std::string headers = lower.substr(part, body - part);
    body += separator;
    std::string boundary;
    const size_t marker = lower.find("boundary=");
    if (marker != std::string::npos && marker < part)
    {
        size_t start = marker + 9;
        char quote = 0;
        if (start < source.size() && (source[start] == '"' || source[start] == '\'')) quote = source[start++];
        size_t end = start;
        while (end < source.size() && (quote ? source[end] != quote :
            (source[end] != ';' && source[end] != '\r' && source[end] != '\n' && source[end] != ' '))) ++end;
        boundary = source.substr(start, end - start);
    }
    size_t end = boundary.empty() ? std::string::npos : source.find("\n--" + boundary, body);
    if (end == std::string::npos) end = source.size();
    const std::string encoded = source.substr(body, end - body);
    html->clear();
    if (headers.find("base64") != std::string::npos)
    {
        uint32_t bits = 0;
        int count = 0;
        for (size_t index = 0; index < encoded.size(); ++index)
        {
            const char ch = encoded[index];
            if (ch == '=') break;
            if (ch == '\r' || ch == '\n' || ch == ' ' || ch == '\t') continue;
            const int digit = ch >= 'A' && ch <= 'Z' ? ch - 'A' :
                (ch >= 'a' && ch <= 'z' ? ch - 'a' + 26 :
                (ch >= '0' && ch <= '9' ? ch - '0' + 52 : (ch == '+' ? 62 : (ch == '/' ? 63 : -1))));
            if (digit < 0) return BatchPrinterRenderFailed;
            bits = (bits << 6) | digit;
            count += 6;
            if (count >= 8) { count -= 8; html->push_back(static_cast<char>(bits >> count)); }
            if (html->size() > 16u * 1024 * 1024) return BatchPrinterLimitExceeded;
        }
    }
    else if (headers.find("quoted-printable") != std::string::npos)
    {
        for (size_t index = 0; index < encoded.size(); ++index)
        {
            if (encoded[index] != '=') { html->push_back(encoded[index]); continue; }
            if (index + 1 < encoded.size() && encoded[index + 1] == '\n') { ++index; continue; }
            if (index + 2 < encoded.size() && encoded[index + 1] == '\r' && encoded[index + 2] == '\n')
            { index += 2; continue; }
            if (index + 2 >= encoded.size()) return BatchPrinterRenderFailed;
            const int high = PlainHex(encoded[index + 1]), low = PlainHex(encoded[index + 2]);
            if (high < 0 || low < 0) return BatchPrinterRenderFailed;
            html->push_back(static_cast<char>((high << 4) | low)); index += 2;
            if (html->size() > 16u * 1024 * 1024) return BatchPrinterLimitExceeded;
        }
    }
    else *html = encoded;
    return BatchPrinterSuccess;
}

static void PlainXmlWalk(const BatchPrinterXmlNode& node, std::string* output)
{
    const std::string name = BatchPrinterXml::localName(node.name);
    if (name == "t" || name == "Data" || name == "v") *output += node.content();
    else
    {
        if (node.children.empty() && (name == "p" || name == "Paragraph")) *output += node.text;
        for (size_t index = 0; index < node.children.size(); ++index)
            PlainXmlWalk(*node.children[index], output);
    }
    if (name == "Cell" || name == "c") *output += "  |  ";
    else if (name == "Row" || name == "row" || name == "p" || name == "Paragraph") output->push_back('\n');
}

static BatchPrinterResult PlainXmlText(const std::string& source, const std::atomic<bool>& exitFlag,
    std::string* output, std::string* detail)
{
    std::shared_ptr<BatchPrinterXmlNode> root;
    const BatchPrinterResult result = BatchPrinterXml::parse(source, exitFlag, &root, detail);
    if (result != BatchPrinterSuccess) return result;
    const std::string name = BatchPrinterXml::localName(root->name);
    if (name != "wordDocument" && name != "Workbook" && name != "document" && name != "worksheet")
    { *detail = "XML is not a supported Word or spreadsheet document"; return BatchPrinterUnsupportedFormat; }
    output->clear();
    const BatchPrinterXmlNode* content = root->child("body");
    PlainXmlWalk(content == nullptr ? *root : *content, output);
    return output->size() > 16u * 1024 * 1024 ? BatchPrinterLimitExceeded : BatchPrinterSuccess;
}

static BatchPrinterResult PlainDifText(const std::string& source, std::string* output, std::string* detail)
{
    output->clear();
    std::vector<std::string> lines;
    for (size_t start = 0; start < source.size();)
    {
        const size_t end = source.find('\n', start);
        std::string line = source.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
        if (end == std::string::npos) break;
        start = end + 1;
    }
    const auto marker = std::find(lines.begin(), lines.end(), "DATA");
    if (marker == lines.end() || lines.end() - marker < 3)
    { *detail = "DIF DATA section is missing"; return BatchPrinterRenderFailed; }
    size_t index = static_cast<size_t>(marker - lines.begin()) + 3;
    bool inRow = false, any = false;
    for (; index + 1 < lines.size(); index += 2)
    {
        const std::string& type = lines[index];
        const std::string& value = lines[index + 1];
        if (type == "-1,0")
        {
            if (value == "EOD") return any ? BatchPrinterSuccess : BatchPrinterNotFound;
            if (value != "BOT") return BatchPrinterRenderFailed;
            if (inRow) output->push_back('\n');
            inRow = true; any = false;
            continue;
        }
        if (!inRow) return BatchPrinterRenderFailed;
        if (any) *output += "  |  ";
        if (type == "1,0")
        {
            if (value.size() < 2 || value.front() != '"' || value.back() != '"') return BatchPrinterRenderFailed;
            for (size_t pos = 1; pos + 1 < value.size(); ++pos)
            {
                if (value[pos] == '"' && pos + 2 < value.size() && value[pos + 1] == '"') ++pos;
                output->push_back(value[pos]);
            }
        }
        else if (type.compare(0, 2, "0,") == 0) *output += type.substr(2);
        else return BatchPrinterUnsupportedFormat;
        any = true;
        if (output->size() > 16u * 1024 * 1024) return BatchPrinterLimitExceeded;
    }
    *detail = "DIF EOD marker is missing";
    return BatchPrinterRenderFailed;
}

static BatchPrinterResult PlainTextRender(const BatchPrinterFileEntry& file, uint32_t pageIndex,
    const BatchPrinterPixelRect& available, const BatchPrinterCoreConfig& config,
    const std::atomic<bool>& exitFlag, BatchPrinterRenderedPage* page, std::string* detail);

BatchPrinterResult BatchPrinterOffice::render(const BatchPrinterFileEntry& file, uint32_t pageIndex,
    const BatchPrinterPixelRect& available, const BatchPrinterCoreConfig& config,
    const std::atomic<bool>& exitFlag, BatchPrinterRenderedPage* page, std::string* detail)
{
    if (page == nullptr || detail == nullptr) return BatchPrinterInvalidArgument;
    if (file.m_info.m_extension == "txt" || file.m_info.m_extension == "csv" ||
        file.m_info.m_extension == "prn" || file.m_info.m_extension == "rtf" ||
        file.m_info.m_extension == "html" || file.m_info.m_extension == "htm" ||
        file.m_info.m_extension == "mht" || file.m_info.m_extension == "mhtml" ||
        file.m_info.m_extension == "xml" || file.m_info.m_extension == "dif" ||
        file.m_info.m_extension == "dbf")
        return PlainTextRender(file, pageIndex, available, config, exitFlag, page, detail);
    BatchPrinterPackage package;
    BatchPrinterResult result = package.open(file.m_info.m_path,
        static_cast<uint32_t>((std::min<uint64_t>)(config.m_maxPageCacheBytes, 128u * 1024 * 1024)), exitFlag, detail);
    if (result == BatchPrinterUnsupportedFormat || result == BatchPrinterRenderFailed)
    {
        // 扩展名不决定 Office 容器：WPS/模板/改名文件均按实际 ZIP 或 OLE 内容读取。
        BatchPrinterCompoundFile compound;
        std::string compoundDetail;
        const BatchPrinterResult compoundResult = compound.open(file.m_info.m_path,
            static_cast<uint32_t>((std::min<uint64_t>)(config.m_maxPageCacheBytes, 128u * 1024 * 1024)),
                exitFlag, &compoundDetail);
        if (compoundResult == BatchPrinterSuccess)
        {
            BatchPrinterFileEntry legacy = file;
            if (compound.contains("EncryptedPackage") || compound.contains("EncryptionInfo"))
            {
                *detail = "This Office document is encrypted; save an unencrypted copy before previewing";
                return BatchPrinterUnsupportedFormat;
            }
            if (!compound.contains("WordDocument") && !compound.contains("Workbook") && !compound.contains("Book"))
            {
                *detail = "Office compound file has no supported WordDocument or Workbook stream; this native format needs a dedicated reader";
                return BatchPrinterUnsupportedFormat;
            }
            legacy.m_info.m_extension = compound.contains("WordDocument") ? "doc" : "xls";
            *detail = "Legacy Office preview and print use simplified text layout; verify tables, pictures and page breaks";
            return BatchPrinterLegacyOffice::render(legacy, pageIndex, available, config, exitFlag, page, detail);
        }
        return result;
    }
    if (result != BatchPrinterSuccess) return result;
    std::vector<BatchPrinterOfficePage> pages;
    if (package.contains("word/document.xml"))
    {
        BatchPrinterWordLayout layout(package, exitFlag);
        result = layout.run(&pages, detail);
    }
    else if (package.contains("xl/workbook.xml"))
    {
        BatchPrinterExcelLayout layout(package, exitFlag);
        result = layout.run(&pages, detail);
    }
    else
    {
        *detail = "The package has no supported document or workbook part";
        return BatchPrinterUnsupportedFormat;
    }
    if (result != BatchPrinterSuccess) return result;
    if (pageIndex >= pages.size()) return BatchPrinterInvalidArgument;
    result = BatchPrinterOfficeCanvas::paint(pages[pageIndex], available, exitFlag, page, detail);
    if (result == BatchPrinterSuccess) page->m_pageCount = static_cast<uint32_t>(pages.size());
    return result;
}

/** 读取BIFF小端浮点数
@param [in] data 至少8字节
@return数值
*/
static double LegacyDouble(const unsigned char* data)
{
    double value = 0;
    memcpy(&value, data, sizeof(value));
    return value;
}

static uint16_t LegacyU16(const unsigned char* data)
{
    return static_cast<uint16_t>(data[0] | (static_cast<uint16_t>(data[1]) << 8));
}

static uint32_t LegacyU32(const unsigned char* data)
{
    return static_cast<uint32_t>(LegacyU16(data)) | (static_cast<uint32_t>(LegacyU16(data + 2)) << 16);
}

static void LegacyAppendUtf8(uint32_t value, std::string* text)
{
    if (value < 0x80) text->push_back(static_cast<char>(value));
    else if (value < 0x800)
    {
        text->push_back(static_cast<char>(0xc0 | (value >> 6)));
        text->push_back(static_cast<char>(0x80 | (value & 63)));
    }
    else if (value < 0x10000)
    {
        text->push_back(static_cast<char>(0xe0 | (value >> 12)));
        text->push_back(static_cast<char>(0x80 | ((value >> 6) & 63)));
        text->push_back(static_cast<char>(0x80 | (value & 63)));
    }
    else
    {
        text->push_back(static_cast<char>(0xf0 | (value >> 18)));
        text->push_back(static_cast<char>(0x80 | ((value >> 12) & 63)));
        text->push_back(static_cast<char>(0x80 | ((value >> 6) & 63)));
        text->push_back(static_cast<char>(0x80 | (value & 63)));
    }
}

/** Word 二进制格式的压缩字符为单字节 Unicode，0x80-0x9f 使用规范映射。 */
static uint32_t LegacyCompressedChar(unsigned char value)
{
    static const uint16_t mapped[] = { 0x20ac, 0x0081, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021,
        0x02c6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008d, 0x017d, 0x008f,
        0x0090, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014,
        0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0x009d, 0x017e, 0x0178 };
    return value >= 0x80 && value <= 0x9f ? mapped[value - 0x80] : value;
}

/** 按 FIB/CLX/Piece Table 读取主文档，绝不扫描 WordDocument 中的非正文数据。 */
static BatchPrinterResult LegacyWordText(const std::string& word, const std::string& table,
    const std::atomic<bool>& exitFlag, std::string* text, std::string* detail)
{
    text->clear();
    const unsigned char* header = reinterpret_cast<const unsigned char*>(word.data());
    if (word.size() < 0x1aa || LegacyU16(header) != 0xa5ec)
    {
        *detail = "DOC FIB is missing or invalid";
        return BatchPrinterUnsupportedFormat;
    }
    const uint16_t flags = LegacyU16(header + 10);
    if ((flags & 0x0100) != 0)
    {
        *detail = "Encrypted DOC cannot be previewed";
        return BatchPrinterUnsupportedFormat;
    }
    size_t offset = 32;
    const uint16_t csw = LegacyU16(header + offset);
    offset += 2 + static_cast<size_t>(csw) * 2;
    if (csw < 14 || offset + 2 > word.size()) return BatchPrinterRenderFailed;
    const uint16_t cslw = LegacyU16(header + offset);
    offset += 2;
    if (cslw < 22 || offset + static_cast<size_t>(cslw) * 4 + 2 > word.size()) return BatchPrinterRenderFailed;
    const uint32_t mainChars = LegacyU32(header + offset + 12);
    offset += static_cast<size_t>(cslw) * 4;
    const uint16_t pairCount = LegacyU16(header + offset);
    offset += 2;
    if (pairCount <= 33 || offset + static_cast<size_t>(pairCount) * 8 > word.size() ||
        mainChars == 0 || mainChars > 4000000)
    {
        *detail = "DOC main text size or FIB table is unsupported";
        return BatchPrinterUnsupportedFormat;
    }
    const uint32_t clxOffset = LegacyU32(header + offset + 33 * 8);
    const uint32_t clxSize = LegacyU32(header + offset + 33 * 8 + 4);
    const std::string& source = table;
    if (clxSize < 21 || clxOffset > source.size() || clxSize > source.size() - clxOffset)
    {
        *detail = "DOC piece table is missing or outside the Table stream";
        return BatchPrinterRenderFailed;
    }
    size_t cursor = clxOffset;
    const size_t clxEnd = cursor + clxSize;
    while (cursor < clxEnd && static_cast<unsigned char>(source[cursor]) == 1)
    {
        if (clxEnd - cursor < 3) return BatchPrinterRenderFailed;
        const size_t skip = LegacyU16(reinterpret_cast<const unsigned char*>(source.data()) + cursor + 1);
        if (skip > clxEnd - cursor - 3) return BatchPrinterRenderFailed;
        cursor += skip + 3;
    }
    if (clxEnd - cursor < 5 || static_cast<unsigned char>(source[cursor]) != 2)
    {
        *detail = "DOC CLX has no piece table";
        return BatchPrinterRenderFailed;
    }
    const size_t plcSize = LegacyU32(reinterpret_cast<const unsigned char*>(source.data()) + cursor + 1);
    cursor += 5;
    if (plcSize < 16 || (plcSize - 4) % 12 != 0 || plcSize > clxEnd - cursor)
    {
        *detail = "DOC piece table size is invalid";
        return BatchPrinterRenderFailed;
    }
    const size_t pieces = (plcSize - 4) / 12;
    const unsigned char* plc = reinterpret_cast<const unsigned char*>(source.data()) + cursor;
    const unsigned char* chars = reinterpret_cast<const unsigned char*>(word.data());
    const size_t pcdOffset = (pieces + 1) * 4;
    uint32_t expected = 0;
    uint16_t high = 0;
    std::vector<bool> fields;
    for (size_t piece = 0; piece < pieces && expected < mainChars; ++piece)
    {
        if (exitFlag.load()) return BatchPrinterCanceled;
        const uint32_t begin = LegacyU32(plc + piece * 4);
        const uint32_t end = LegacyU32(plc + (piece + 1) * 4);
        if (begin != expected || end <= begin)
        {
            *detail = "DOC piece character positions are invalid";
            return BatchPrinterRenderFailed;
        }
        const uint32_t count = (std::min)(end, mainChars) - begin;
        const uint32_t rawFc = LegacyU32(plc + pcdOffset + piece * 8 + 2);
        const bool compressed = (rawFc & 0x40000000u) != 0;
        const uint64_t start = compressed ? (rawFc & 0x3fffffffu) / 2 : (rawFc & 0x3fffffffu);
        const uint64_t bytes = static_cast<uint64_t>(count) * (compressed ? 1 : 2);
        if (start > word.size() || bytes > word.size() - start)
        {
            *detail = "DOC piece text is outside WordDocument";
            return BatchPrinterRenderFailed;
        }
        for (uint32_t index = 0; index < count; ++index)
        {
            const uint32_t value = compressed ? LegacyCompressedChar(chars[start + index]) :
                LegacyU16(chars + start + static_cast<size_t>(index) * 2);
            if (value >= 0xd800 && value <= 0xdbff) { high = static_cast<uint16_t>(value); continue; }
            if (high != 0)
            {
                LegacyAppendUtf8(value >= 0xdc00 && value <= 0xdfff ?
                    0x10000 + ((high - 0xd800) << 10) + (value - 0xdc00) : 0xfffd, text);
                high = 0;
                if (value >= 0xdc00 && value <= 0xdfff) continue;
            }
            if (value == 0x13) { fields.push_back(false); continue; }
            if (value == 0x14) { if (!fields.empty()) fields.back() = true; continue; }
            if (value == 0x15) { if (!fields.empty()) fields.pop_back(); continue; }
            if (std::find(fields.begin(), fields.end(), false) != fields.end()) continue;
            if (value == 0x0c) text->push_back('\f');
            else if (value == 0x0d || value == 0x0a || value == 0x0b || value == 0x07)
                text->push_back('\n');
            else if (value == 0x09) text->push_back('\t');
            else if (value >= 0x20 && !(value >= 0xdc00 && value <= 0xdfff))
                LegacyAppendUtf8(value, text);
        }
        expected += count;
    }
    if (expected != mainChars || text->empty())
    {
        *detail = "DOC main text is incomplete";
        return BatchPrinterRenderFailed;
    }
    return BatchPrinterSuccess;
}

/** 以固定网格分页旧版文字，明确保留页面顺序
@param [in] text UTF-8文字
@param [out] pages 非空分页
@param [in] exitFlag 取消标记
@return 分页结果
*/
static BatchPrinterResult LegacyTextPages(const std::string& text, std::vector<BatchPrinterOfficePage>* pages,
    const std::atomic<bool>& exitFlag)
{
    BatchPrinterOfficePage current;
    const double left = 54, top = 54, width = current.width - 108;
    double y = top;
    BatchPrinterTextStyle style;
    style.font = "SimSun";
    style.size = 10.5;
    std::string line;
    const auto flush = [&]() -> BatchPrinterResult
    {
        if (!line.empty())
        {
            BatchPrinterOfficeMark mark;
            mark.text = line; mark.style = style; mark.x = left; mark.y = y; mark.width = width; mark.height = 18;
            current.marks.push_back(mark);
        }
        y += line.empty() ? style.size * 1.3 : 18;
        line.clear();
        if (y > current.height - top)
        {
            if (pages->size() >= 10000) return BatchPrinterLimitExceeded;
            pages->push_back(current); current = BatchPrinterOfficePage(); y = top;
        }
        return BatchPrinterSuccess;
    };
    size_t position = 0;
    while (position < text.size())
    {
        if (exitFlag.load()) return BatchPrinterCanceled;
        const size_t end = text.find_first_of("\n\f", position);
        const std::string source = text.substr(position, end == std::string::npos ? std::string::npos : end - position);
        size_t offset = 0;
        while (offset < source.size())
        {
            size_t bytes = 0;
            const BatchPrinterResult fitted = OfficeFitText(source, offset, style, width, exitFlag, &bytes);
            if (fitted != BatchPrinterSuccess)
            {
                return fitted;
            }
            line = source.substr(offset, bytes);
            offset += bytes;
            const BatchPrinterResult result = flush();
            if (result != BatchPrinterSuccess) return result;
        }
        if (source.empty())
        {
            const BatchPrinterResult result = flush();
            if (result != BatchPrinterSuccess) return result;
        }
        if (end != std::string::npos && text[end] == '\f' && end + 1 < text.size())
        {
            if (pages->size() >= 10000) return BatchPrinterLimitExceeded;
            pages->push_back(current);
            current = BatchPrinterOfficePage();
            y = top;
        }
        position = end == std::string::npos ? text.size() : end + 1;
    }
    if (!current.marks.empty() || pages->empty()) pages->push_back(current);
    return BatchPrinterSuccess;
}

static bool PlainUtf8Valid(const std::string& text)
{
    for (size_t position = 0; position < text.size();)
    {
        const unsigned char first = static_cast<unsigned char>(text[position]);
        if (first == 0 || (first < 0x20 && first != 9 && first != 10 && first != 13)) return false;
        if (first < 0x80) { ++position; continue; }
        const size_t width = first >= 0xc2 && first <= 0xdf ? 2 :
            (first >= 0xe0 && first <= 0xef ? 3 : (first >= 0xf0 && first <= 0xf4 ? 4 : 0));
        if (width == 0 || width > text.size() - position) return false;
        uint32_t code = first & (width == 2 ? 0x1f : (width == 3 ? 0x0f : 0x07));
        for (size_t index = 1; index < width; ++index)
        {
            const unsigned char next = static_cast<unsigned char>(text[position + index]);
            if ((next & 0xc0) != 0x80) return false;
            code = (code << 6) | (next & 0x3f);
        }
        if (code < (width == 2 ? 0x80u : (width == 3 ? 0x800u : 0x10000u)) ||
            code > 0x10ffffu || (code >= 0xd800 && code <= 0xdfff)) return false;
        position += width;
    }
    return true;
}

static BatchPrinterResult PlainTextRender(const BatchPrinterFileEntry& file, uint32_t pageIndex,
    const BatchPrinterPixelRect& available, const BatchPrinterCoreConfig& config,
    const std::atomic<bool>& exitFlag, BatchPrinterRenderedPage* page, std::string* detail)
{
#if defined(_WIN32)
    FILE* raw = _wfopen(CStringManager::Utf8ToUnicode(file.m_info.m_path).c_str(), L"rb");
#else
    FILE* raw = fopen(file.m_info.m_path.c_str(), "rb");
#endif
    if (raw == nullptr) return BatchPrinterAccessDenied;
    std::unique_ptr<FILE, int(*)(FILE*)> input(raw, &fclose);
    if (fseek(raw, 0, SEEK_END) != 0) return BatchPrinterAccessDenied;
    const long length = ftell(raw);
    if (length < 0 || fseek(raw, 0, SEEK_SET) != 0) return BatchPrinterAccessDenied;
    if (static_cast<uint64_t>(length) > (std::min<uint64_t>)(config.m_maxPageCacheBytes, 4u * 1024 * 1024))
        return BatchPrinterLimitExceeded;
    std::string bytes(static_cast<size_t>(length), '\0');
    if (length > 0 && fread(&bytes[0], 1, static_cast<size_t>(length), raw) != static_cast<size_t>(length))
        return BatchPrinterAccessDenied;
    if (exitFlag.load()) return BatchPrinterCanceled;
    if (file.m_info.m_extension == "mht" || file.m_info.m_extension == "mhtml")
    {
        std::string html;
        const BatchPrinterResult extracted = PlainMhtmlPart(bytes, &html, detail);
        if (extracted != BatchPrinterSuccess) return extracted;
        bytes.swap(html);
    }
    std::string text;
    if (file.m_info.m_extension == "dbf")
    {
        const BatchPrinterResult parsed = PlainDbfText(bytes, &text, detail);
        if (parsed != BatchPrinterSuccess) return parsed;
    }
    else if (bytes.size() >= 2 && ((static_cast<unsigned char>(bytes[0]) == 0xff &&
        static_cast<unsigned char>(bytes[1]) == 0xfe) ||
        (static_cast<unsigned char>(bytes[0]) == 0xfe && static_cast<unsigned char>(bytes[1]) == 0xff)))
    {
        const bool little = static_cast<unsigned char>(bytes[0]) == 0xff;
        if ((bytes.size() & 1) != 0) { *detail = "Invalid UTF-16 text length"; return BatchPrinterRenderFailed; }
        uint16_t high = 0;
        for (size_t index = 2; index < bytes.size(); index += 2)
        {
            if ((index & 65535) == 2 && exitFlag.load()) return BatchPrinterCanceled;
            const unsigned char first = static_cast<unsigned char>(bytes[index]);
            const unsigned char second = static_cast<unsigned char>(bytes[index + 1]);
            const uint32_t code = little ? first | (static_cast<uint32_t>(second) << 8) :
                (static_cast<uint32_t>(first) << 8) | second;
            if (code == 0 || (code < 0x20 && code != 9 && code != 10 && code != 13))
            { *detail = "Text contains a binary control character"; return BatchPrinterUnsupportedFormat; }
            if (code >= 0xd800 && code <= 0xdbff)
            {
                if (high != 0) return BatchPrinterRenderFailed;
                high = static_cast<uint16_t>(code);
                continue;
            }
            if (high != 0)
            {
                if (code < 0xdc00 || code > 0xdfff) return BatchPrinterRenderFailed;
                LegacyAppendUtf8(0x10000u + ((high - 0xd800u) << 10) + code - 0xdc00u, &text);
                high = 0;
                continue;
            }
            if (code >= 0xdc00 && code <= 0xdfff) return BatchPrinterRenderFailed;
            LegacyAppendUtf8(code, &text);
        }
        if (high != 0) return BatchPrinterRenderFailed;
    }
    else
    {
        const size_t start = bytes.size() >= 3 && bytes.compare(0, 3, "\xef\xbb\xbf") == 0 ? 3 : 0;
        text = bytes.substr(start);
        if (!PlainUtf8Valid(text))
        {
            if (start != 0)
            {
                *detail = "Text has a UTF-8 BOM but contains invalid UTF-8 data";
                return BatchPrinterRenderFailed;
            }
            std::string decoded;
            if (!PlainDecodeGbk(text, &decoded))
            {
                *detail = "Text is not valid UTF-8, UTF-16 or GBK";
                return BatchPrinterUnsupportedFormat;
            }
            text.swap(decoded);
        }
    }
    if (file.m_info.m_extension == "rtf" || file.m_info.m_extension == "html" ||
        file.m_info.m_extension == "htm" || file.m_info.m_extension == "mht" ||
        file.m_info.m_extension == "mhtml" || file.m_info.m_extension == "xml" ||
        file.m_info.m_extension == "dif")
    {
        std::string converted;
        BatchPrinterResult parsed = BatchPrinterSuccess;
        if (file.m_info.m_extension == "rtf") parsed = PlainRtfText(text, &converted, detail);
        else if (file.m_info.m_extension == "xml") parsed = PlainXmlText(text, exitFlag, &converted, detail);
        else if (file.m_info.m_extension == "dif") parsed = PlainDifText(text, &converted, detail);
        else parsed = PlainHtmlText(text, &converted, detail);
        if (parsed != BatchPrinterSuccess) return parsed;
        text.swap(converted);
    }
    std::string formatted;
    bool quoted = false, first = true;
    bool closedQuote = false;
    const bool csv = file.m_info.m_extension == "csv";
    for (size_t index = 0; index < text.size(); ++index)
    {
        if ((index & 65535) == 0 && exitFlag.load()) return BatchPrinterCanceled;
        const char value = text[index];
        if (csv && closedQuote && value != ',' && value != '\r' && value != '\n')
        {
            *detail = "CSV has text after a closing quote";
            return BatchPrinterRenderFailed;
        }
        if (csv && quoted)
        {
            if (value == '"')
            {
                if (index + 1 < text.size() && text[index + 1] == '"') { formatted += '"'; ++index; }
                else
                {
                    quoted = false;
                    closedQuote = true;
                }
            }
            else if (value == '\r' || value == '\n')
            {
                formatted += ' ';
                if (value == '\r' && index + 1 < text.size() && text[index + 1] == '\n') ++index;
            }
            else formatted += value;
        }
        else if (csv && value == '"' && first) { quoted = true; first = false; }
        else if (csv && value == ',')
        {
            formatted += "  |  ";
            first = true;
            closedQuote = false;
        }
        else if (value == '\r' || value == '\n')
        {
            formatted += '\n';
            first = true;
            closedQuote = false;
            if (value == '\r' && index + 1 < text.size() && text[index + 1] == '\n') ++index;
        }
        else if (csv && value == '"')
        {
            *detail = "CSV has a quote inside an unquoted field";
            return BatchPrinterRenderFailed;
        }
        else if (value == '\t') { formatted += "    "; first = false; }
        else { formatted += value; first = false; }
        if (formatted.size() > 16u * 1024 * 1024) return BatchPrinterLimitExceeded;
    }
    if (quoted) { *detail = "CSV has an unclosed quoted field"; return BatchPrinterRenderFailed; }
    std::vector<BatchPrinterOfficePage> pages;
    const BatchPrinterResult result = LegacyTextPages(formatted, &pages, exitFlag);
    if (result != BatchPrinterSuccess) return result;
    if (pageIndex >= pages.size()) return BatchPrinterInvalidArgument;
    const BatchPrinterResult painted = BatchPrinterOfficeCanvas::paint(pages[pageIndex], available, exitFlag, page, detail);
    if (painted == BatchPrinterSuccess) page->m_pageCount = static_cast<uint32_t>(pages.size());
    return painted;
}

BatchPrinterResult BatchPrinterLegacyOffice::render(const BatchPrinterFileEntry& file, uint32_t pageIndex,
    const BatchPrinterPixelRect& available, const BatchPrinterCoreConfig& config,
    const std::atomic<bool>& exitFlag, BatchPrinterRenderedPage* page, std::string* detail)
{
    BatchPrinterCompoundFile compound;
    BatchPrinterResult result = compound.open(file.m_info.m_path,
        static_cast<uint32_t>((std::min<uint64_t>)(config.m_maxPageCacheBytes, 128u * 1024 * 1024)), exitFlag, detail);
    if (result != BatchPrinterSuccess)
    {
        if (detail->empty()) *detail = "Legacy compound file open failed: " + std::string(GetBatchPrinterResultText(result));
        return result;
    }
    std::vector<BatchPrinterOfficePage> pages;
    if (file.m_info.m_extension == "doc")
    {
        std::string stream;
        if (!compound.contains("WordDocument") || compound.read("WordDocument", exitFlag, &stream) != BatchPrinterSuccess)
        {
            *detail = "Legacy WordDocument stream is missing or invalid";
            return BatchPrinterRenderFailed;
        }
        if (stream.size() < 12)
        {
            *detail = "Legacy DOC header is truncated";
            return BatchPrinterRenderFailed;
        }
        const uint16_t flags = LegacyU16(reinterpret_cast<const unsigned char*>(stream.data()) + 10);
        const std::string tableName = (flags & 0x0200) != 0 ? "1Table" : "0Table";
        std::string table;
        if (compound.read(tableName, exitFlag, &table) != BatchPrinterSuccess)
        {
            *detail = "Legacy DOC Table stream is missing or invalid";
            return BatchPrinterRenderFailed;
        }
        std::string text;
        result = LegacyWordText(stream, table, exitFlag, &text, detail);
        if (result == BatchPrinterSuccess && text.find_first_not_of(" \t\r\n\f") == std::string::npos)
        {
            *detail = "Legacy Word document has no printable text; blank or drawing-only pages cannot be previewed";
            return BatchPrinterRenderFailed;
        }
        if (result == BatchPrinterSuccess) result = LegacyTextPages(text, &pages, exitFlag);
    }
    else
    {
        std::string stream;
        const std::string name = compound.contains("Workbook") ? "Workbook" : "Book";
        result = compound.read(name, exitFlag, &stream);
        if (result == BatchPrinterSuccess)
        {
            BatchPrinterPackage unused;
            BatchPrinterExcelLayout layout(unused, exitFlag);
            result = layout.runLegacy(stream, &pages, detail);
        }
    }
    if (result != BatchPrinterSuccess) return result;
    if (pageIndex >= pages.size()) return BatchPrinterInvalidArgument;
    result = BatchPrinterOfficeCanvas::paint(pages[pageIndex], available, exitFlag, page, detail);
    if (result == BatchPrinterSuccess) page->m_pageCount = static_cast<uint32_t>(pages.size());
    return result;
}

/** 取得同类型直接子元素，排除保留的空白节点
@param [in] parent 父节点，可空
@param [in] local 本地名称
@return 借用节点数组
*/
static std::vector<const BatchPrinterXmlNode*> OfficeElements(const BatchPrinterXmlNode* parent, const std::string& local)
{
    std::vector<const BatchPrinterXmlNode*> nodes;
    if (parent == nullptr) return nodes;
    for (size_t index = 0; index < parent->children.size(); ++index)
        if (BatchPrinterXml::localName(parent->children[index]->name) == local) nodes.push_back(parent->children[index].get());
    return nodes;
}

/** 解析A1或绝对单元格引用
@param [in] reference 引用
@param [out] row 非空，0基
@param [out] col 非空，0基
@return 是否为有效工作表坐标
*/
static bool ExcelReference(const std::string& reference, int* row, int* col)
{
    size_t position = 0;
    if (position < reference.size() && reference[position] == '$') ++position;
    uint32_t column = 0;
    while (position < reference.size() && reference[position] >= 'A' && reference[position] <= 'Z')
    {
        column = column * 26 + reference[position++] - 'A' + 1;
        if (column > 16384) return false;
    }
    if (position < reference.size() && reference[position] == '$') ++position;
    uint32_t line = 0;
    while (position < reference.size() && reference[position] >= '0' && reference[position] <= '9')
    {
        line = line * 10 + reference[position++] - '0';
        if (line > 1048576) return false;
    }
    if (position != reference.size() || column == 0 || line == 0) return false;
    *row = static_cast<int>(line - 1);
    *col = static_cast<int>(column - 1);
    return true;
}

/** 读取一个连续单元格区域
@param [in] reference A1:B2，可含工作表限定名
@param [out] range 四项分别为起始行列和结束行列
@return 是否有效
*/
static bool ExcelRange(const std::string& reference, std::vector<int>* range)
{
    const size_t separator = reference.rfind('!');
    const std::string value = reference.substr(separator == std::string::npos ? 0 : separator + 1);
    const size_t colon = value.find(':');
    range->resize(4);
    return ExcelReference(value.substr(0, colon), &(*range)[0], &(*range)[1]) &&
        ExcelReference(colon == std::string::npos ? value : value.substr(colon + 1), &(*range)[2], &(*range)[3]) &&
        (*range)[0] <= (*range)[2] && (*range)[1] <= (*range)[3];
}

BatchPrinterExcelLayout::BatchPrinterExcelLayout(const BatchPrinterPackage& package, const std::atomic<bool>& exitFlag) :
m_package(package),
m_exit(exitFlag),
m_date1904(false)
{
}

BatchPrinterResult BatchPrinterExcelLayout::run(std::vector<BatchPrinterOfficePage>* pages, std::string* detail)
{
    if (pages == nullptr || detail == nullptr) return BatchPrinterInvalidArgument;
    std::shared_ptr<BatchPrinterXmlNode> workbook;
    BatchPrinterResult result = OfficeXml(m_package, "xl/workbook.xml", m_exit, &workbook, detail);
    if (result != BatchPrinterSuccess) return result;
    m_date1904 = workbook->child("workbookPr") != nullptr && workbook->child("workbookPr")->attr("date1904") == "1";
    std::shared_ptr<BatchPrinterXmlNode> relationships;
    result = OfficeXml(m_package, "xl/_rels/workbook.xml.rels", m_exit, &relationships, detail);
    if (result != BatchPrinterSuccess) return result;
    if (m_package.contains("xl/sharedStrings.xml"))
    {
        std::shared_ptr<BatchPrinterXmlNode> strings;
        result = OfficeXml(m_package, "xl/sharedStrings.xml", m_exit, &strings, detail);
        if (result != BatchPrinterSuccess) return result;
        const auto entries = OfficeElements(strings.get(), "si");
        for (size_t index = 0; index < entries.size(); ++index)
        {
            std::string value;
            for (size_t childIndex = 0; childIndex < entries[index]->children.size(); ++childIndex)
            {
                const BatchPrinterXmlNode& child = *entries[index]->children[childIndex];
                const std::string local = BatchPrinterXml::localName(child.name);
                if (local == "t") value += child.content();
                else if (local == "r" && child.child("t") != nullptr) value += child.child("t")->content();
            }
            m_strings.push_back(value);
        }
    }
    if (m_package.contains("xl/styles.xml"))
    {
        result = OfficeXml(m_package, "xl/styles.xml", m_exit, &m_styles, detail);
        if (result != BatchPrinterSuccess) return result;
    }
    const auto sheets = OfficeElements(workbook->child("sheets"), "sheet");
    const auto relations = OfficeElements(relationships.get(), "Relationship");
    const auto names = OfficeElements(workbook->child("definedNames"), "definedName");
    pages->clear();
    for (size_t index = 0; index < sheets.size(); ++index)
    {
        if (m_exit.load()) return BatchPrinterCanceled;
        if (sheets[index]->attr("state", "visible") != "visible") continue;
        std::string target;
        for (size_t relation = 0; relation < relations.size(); ++relation)
        {
            if (relations[relation]->attr("Id") != sheets[index]->attr("id")) continue;
            if (relations[relation]->attr("TargetMode") == "External") return BatchPrinterUnsupportedFormat;
            target = relations[relation]->attr("Target");
        }
        if (target.empty() || target.find("..") != std::string::npos) return BatchPrinterRenderFailed;
        target = target[0] == '/' ? target.substr(1) : "xl/" + target;
        std::string area;
        for (size_t name = 0; name < names.size(); ++name)
        {
            if (static_cast<size_t>(OfficeNumber(names[name]->attr("localSheetId"), -1)) != index) continue;
            if (names[name]->attr("name") == "_xlnm.Print_Area") area = names[name]->content();
            if (names[name]->attr("name") == "_xlnm.Print_Titles")
            {
                *detail = "Workbook repeated print titles require repeated-row/column layout";
                return BatchPrinterUnsupportedFormat;
            }
        }
        std::shared_ptr<BatchPrinterXmlNode> xml;
        result = OfficeXml(m_package, target, m_exit, &xml, detail);
        if (result != BatchPrinterSuccess) return result;
        result = sheet(*xml, area, pages, detail);
        if (result != BatchPrinterSuccess) return result;
    }
    if (pages->empty())
    {
        *detail = "Workbook has no printable worksheet content";
        return BatchPrinterRenderFailed;
    }
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterExcelLayout::sheet(const BatchPrinterXmlNode& sheet, const std::string& area,
    std::vector<BatchPrinterOfficePage>* pages, std::string* detail)
{
    if (sheet.child("drawing") != nullptr || sheet.child("legacyDrawing") != nullptr)
    {
        *detail = "Workbook drawing/chart layout is required by this sheet";
        return BatchPrinterUnsupportedFormat;
    }
    std::map<std::pair<int, int>, const BatchPrinterXmlNode*> cells;
    const auto rows = OfficeElements(sheet.child("sheetData"), "row");
    int firstRow = 1048576, firstCol = 16384, lastRow = -1, lastCol = -1;
    for (size_t rowIndex = 0; rowIndex < rows.size(); ++rowIndex)
    {
        const auto values = OfficeElements(rows[rowIndex], "c");
        for (size_t cellIndex = 0; cellIndex < values.size(); ++cellIndex)
        {
            int row = 0, col = 0;
            if (!ExcelReference(values[cellIndex]->attr("r"), &row, &col)) return BatchPrinterRenderFailed;
            if (!cells.insert(std::make_pair(std::make_pair(row, col), values[cellIndex])).second) return BatchPrinterRenderFailed;
            firstRow = (std::min)(firstRow, row); firstCol = (std::min)(firstCol, col);
            lastRow = (std::max)(lastRow, row); lastCol = (std::max)(lastCol, col);
        }
    }
    if (cells.empty()) return BatchPrinterSuccess;
    if (cells.size() > 200000) return BatchPrinterLimitExceeded;
    if (!area.empty())
    {
        std::vector<int> bounds;
        if (!ExcelRange(area, &bounds)) { *detail = "Invalid or multiple workbook print areas"; return BatchPrinterUnsupportedFormat; }
        firstRow = bounds[0]; firstCol = bounds[1]; lastRow = bounds[2]; lastCol = bounds[3];
    }
    const auto mergeNodes = OfficeElements(sheet.child("mergeCells"), "mergeCell");
    std::vector<std::vector<int> > merges;
    for (size_t index = 0; index < mergeNodes.size(); ++index)
    {
        std::vector<int> bounds;
        if (!ExcelRange(mergeNodes[index]->attr("ref"), &bounds)) return BatchPrinterRenderFailed;
        merges.push_back(bounds);
        if (area.empty()) { lastRow = (std::max)(lastRow, bounds[2]); lastCol = (std::max)(lastCol, bounds[3]); }
    }
    if (lastRow - firstRow > 100000 || static_cast<uint64_t>(lastRow - firstRow + 1) * (lastCol - firstCol + 1) > 2000000)
        return BatchPrinterLimitExceeded;
    const BatchPrinterXmlNode* format = sheet.child("sheetFormatPr");
    const double defaultHeight = format == nullptr ? 15 : OfficeNumber(format->attr("defaultRowHeight"), 15);
    const double defaultWidth = format == nullptr ? 8.43 : OfficeNumber(format->attr("defaultColWidth"), 8.43);
    std::vector<double> heights(lastRow + 1, defaultHeight);
    std::vector<double> widths(lastCol + 1, (defaultWidth * 7 + 5) * 0.75);
    for (size_t index = 0; index < rows.size(); ++index)
    {
        const int row = static_cast<int>(OfficeNumber(rows[index]->attr("r"), 0)) - 1;
        if (row < 0 || row > lastRow) continue;
        heights[row] = rows[index]->attr("hidden") == "1" ? 0 : OfficeNumber(rows[index]->attr("ht"), defaultHeight);
        if (!(heights[row] >= 0 && heights[row] < 10000)) return BatchPrinterRenderFailed;
    }
    const auto columns = OfficeElements(sheet.child("cols"), "col");
    for (size_t index = 0; index < columns.size(); ++index)
    {
        const int from = static_cast<int>(OfficeNumber(columns[index]->attr("min"), 0)) - 1;
        const int to = static_cast<int>(OfficeNumber(columns[index]->attr("max"), 0)) - 1;
        if (from < 0 || to < from || to >= 16384) return BatchPrinterRenderFailed;
        const double width = columns[index]->attr("hidden") == "1" ? 0 :
            (OfficeNumber(columns[index]->attr("width"), defaultWidth) * 7 + 5) * 0.75;
        if (!(width >= 0 && width < 10000)) return BatchPrinterRenderFailed;
        for (int col = from; col <= to && col <= lastCol; ++col) widths[col] = width;
    }
    BatchPrinterOfficePage paper;
    const BatchPrinterXmlNode* setup = sheet.child("pageSetup");
    if (setup != nullptr)
    {
        const int paperId = static_cast<int>(OfficeNumber(setup->attr("paperSize"), 9));
        if (paperId == 1) { paper.width = 612; paper.height = 792; }
        else if (paperId == 5) { paper.width = 612; paper.height = 1008; }
        else if (paperId == 8) { paper.width = 841.89; paper.height = 1190.55; }
        else if (paperId != 9) { *detail = "Unsupported workbook paper size"; return BatchPrinterUnsupportedFormat; }
        if (setup->attr("orientation") == "landscape") std::swap(paper.width, paper.height);
    }
    const BatchPrinterXmlNode* margins = sheet.child("pageMargins");
    const double left = margins == nullptr ? 50.4 : OfficeNumber(margins->attr("left"), 0.7) * 72;
    const double right = margins == nullptr ? 50.4 : OfficeNumber(margins->attr("right"), 0.7) * 72;
    const double top = margins == nullptr ? 54 : OfficeNumber(margins->attr("top"), 0.75) * 72;
    const double bottom = margins == nullptr ? 54 : OfficeNumber(margins->attr("bottom"), 0.75) * 72;
    const double bodyWidth = paper.width - left - right;
    const double bodyHeight = paper.height - top - bottom;
    if (!(bodyWidth > 1 && bodyHeight > 1)) return BatchPrinterRenderFailed;
    double totalWidth = 0, totalHeight = 0;
    for (int col = firstCol; col <= lastCol; ++col) totalWidth += widths[col];
    for (int row = firstRow; row <= lastRow; ++row) totalHeight += heights[row];
    double scale = setup == nullptr ? 1 : OfficeNumber(setup->attr("scale"), 100) / 100;
    const BatchPrinterXmlNode* sheetProperties = sheet.child("sheetPr");
    const BatchPrinterXmlNode* pageProperties = sheetProperties == nullptr ? nullptr : sheetProperties->child("pageSetUpPr");
    if (pageProperties != nullptr && pageProperties->attr("fitToPage") == "1" && setup != nullptr)
    {
        const double fitWidth = OfficeNumber(setup->attr("fitToWidth"), 1);
        const double fitHeight = OfficeNumber(setup->attr("fitToHeight"), 1);
        scale = 1;
        if (fitWidth > 0 && totalWidth > 0) scale = (std::min)(scale, fitWidth * bodyWidth / totalWidth);
        if (fitHeight > 0 && totalHeight > 0) scale = (std::min)(scale, fitHeight * bodyHeight / totalHeight);
    }
    if (!(scale > 0 && scale <= 4)) return BatchPrinterRenderFailed;
    const auto fonts = OfficeElements(m_styles ? m_styles->child("fonts") : nullptr, "font");
    const auto xfs = OfficeElements(m_styles ? m_styles->child("cellXfs") : nullptr, "xf");
    const auto fills = OfficeElements(m_styles ? m_styles->child("fills") : nullptr, "fill");
    const auto borders = OfficeElements(m_styles ? m_styles->child("borders") : nullptr, "border");
    const BatchPrinterXmlNode* printOptions = sheet.child("printOptions");
    const bool grids = printOptions != nullptr && printOptions->attr("gridLines") == "1";
    std::vector<int> rowEnds, colEnds;
    for (int row = firstRow; row <= lastRow;)
    {
        double height = 0;
        const int start = row;
        while (row <= lastRow && (row == start || height + heights[row] * scale <= bodyHeight)) height += heights[row++] * scale;
        rowEnds.push_back(row);
    }
    for (int col = firstCol; col <= lastCol;)
    {
        double width = 0;
        const int start = col;
        while (col <= lastCol && (col == start || width + widths[col] * scale <= bodyWidth)) width += widths[col++] * scale;
        colEnds.push_back(col);
    }
    if (rowEnds.size() * colEnds.size() + pages->size() > 10000) return BatchPrinterLimitExceeded;
    for (size_t rowPage = 0; rowPage < rowEnds.size(); ++rowPage)
    {
        const int rowStart = rowPage == 0 ? firstRow : rowEnds[rowPage - 1];
        for (size_t colPage = 0; colPage < colEnds.size(); ++colPage)
        {
            if (m_exit.load()) return BatchPrinterCanceled;
            const int colStart = colPage == 0 ? firstCol : colEnds[colPage - 1];
            BatchPrinterOfficePage page = paper;
            double y = top;
            for (int row = rowStart; row < rowEnds[rowPage]; ++row)
            {
                if (heights[row] == 0) continue;
                double x = left;
                for (int col = colStart; col < colEnds[colPage]; ++col)
                {
                    const double cellWidth = widths[col] * scale;
                    const double cellHeight = heights[row] * scale;
                    if (cellWidth == 0) continue;
                    double width = cellWidth, height = cellHeight;
                    bool covered = false;
                    for (size_t merged = 0; merged < merges.size(); ++merged)
                    {
                        const std::vector<int>& bounds = merges[merged];
                        if (row < bounds[0] || row > bounds[2] || col < bounds[1] || col > bounds[3]) continue;
                        if (row != bounds[0] || col != bounds[1]) { covered = true; break; }
                        width = height = 0;
                        for (int mergedCol = col; mergedCol <= bounds[3] && mergedCol <= lastCol; ++mergedCol) width += widths[mergedCol] * scale;
                        for (int mergedRow = row; mergedRow <= bounds[2] && mergedRow <= lastRow; ++mergedRow) height += heights[mergedRow] * scale;
                        if (col + 1 > colEnds[colPage] || width + x > paper.width - right + 0.1 || height + y > paper.height - bottom + 0.1)
                        { *detail = "Merged workbook cell crosses a print page"; return BatchPrinterUnsupportedFormat; }
                    }
                    const auto found = cells.find(std::make_pair(row, col));
                    if (!covered && (found != cells.end() || grids))
                    {
                        const BatchPrinterXmlNode* cell = found == cells.end() ? nullptr : found->second;
                        const size_t styleId = cell == nullptr ? 0 : static_cast<size_t>(OfficeNumber(cell->attr("s"), 0));
                        const BatchPrinterXmlNode* xf = styleId < xfs.size() ? xfs[styleId] : nullptr;
                        BatchPrinterTextStyle style;
                        style.font = "Calibri";
                        if (xf != nullptr)
                        {
                            const size_t fontId = static_cast<size_t>(OfficeNumber(xf->attr("fontId"), 0));
                            if (fontId < fonts.size())
                            {
                                const BatchPrinterXmlNode* font = fonts[fontId];
                                if (font->child("name")) style.font = font->child("name")->attr("val", style.font);
                                if (font->child("sz")) style.size = OfficeNumber(font->child("sz")->attr("val"), 11);
                                style.bold = WordEnabled(font->child("b")); style.italic = WordEnabled(font->child("i"));
                                style.underline = font->child("u") != nullptr;
                                if (font->child("color")) style.color = OfficeRgb(font->child("color")->attr("rgb"), 0);
                            }
                            const size_t fillId = static_cast<size_t>(OfficeNumber(xf->attr("fillId"), 0));
                            if (fillId < fills.size() && fills[fillId]->child("patternFill") != nullptr)
                            {
                                const BatchPrinterXmlNode* pattern = fills[fillId]->child("patternFill");
                                if (pattern->attr("patternType") == "solid" && pattern->child("fgColor") != nullptr)
                                {
                                    BatchPrinterOfficeMark fill;
                                    fill.kind = 1; fill.x = x; fill.y = y; fill.width = width; fill.height = height;
                                    fill.fill = OfficeRgb(pattern->child("fgColor")->attr("rgb"), 0xffffff);
                                    page.marks.push_back(fill);
                                }
                            }
                        }
                        bool borderVisible = grids;
                        if (xf != nullptr)
                        {
                            const size_t borderId = static_cast<size_t>(OfficeNumber(xf->attr("borderId"), 0));
                            if (borderId < borders.size())
                                for (size_t side = 0; side < borders[borderId]->children.size(); ++side)
                                    if (!borders[borderId]->children[side]->attr("style").empty()) borderVisible = true;
                        }
                        if (borderVisible)
                        {
                            BatchPrinterOfficeMark border;
                            border.kind = 2; border.x = x; border.y = y; border.width = width; border.height = height;
                            page.marks.push_back(border);
                        }
                        std::string text;
                        bool numeric = false;
                        if (cell != nullptr)
                        {
                            const BatchPrinterXmlNode* value = cell->child("v");
                            if (cell->child("f") != nullptr && value == nullptr)
                            { *detail = "Workbook formula has no saved calculated value"; return BatchPrinterRenderFailed; }
                            text = value == nullptr ? "" : value->content();
                            const std::string type = cell->attr("t");
                            if (type == "s")
                            {
                                const size_t stringId = static_cast<size_t>(OfficeNumber(text, -1));
                                if (stringId >= m_strings.size()) return BatchPrinterRenderFailed;
                                text = m_strings[stringId];
                            }
                            else if (type == "inlineStr")
                            {
                                const BatchPrinterXmlNode* inlineText = cell->child("is");
                                text = inlineText == nullptr ? "" : inlineText->content();
                            }
                            else if (type == "b") text = text == "0" ? "FALSE" : "TRUE";
                            else if (type.empty() || type == "n") numeric = !text.empty();
                        }
                        if (numeric && xf != nullptr)
                        {
                            const uint32_t formatId = static_cast<uint32_t>(OfficeNumber(xf->attr("numFmtId"), 0));
                            std::string numberFormat = BatchPrinterNumberFormat::builtin(formatId);
                            const auto formats = OfficeElements(m_styles ? m_styles->child("numFmts") : nullptr, "numFmt");
                            for (size_t formatIndex = 0; formatIndex < formats.size(); ++formatIndex)
                                if (static_cast<uint32_t>(OfficeNumber(formats[formatIndex]->attr("numFmtId"), 0)) == formatId)
                                    numberFormat = formats[formatIndex]->attr("formatCode");
                            std::string formatted;
                            const BatchPrinterResult formattedResult = BatchPrinterNumberFormat::apply(text, numberFormat, m_date1904, &formatted);
                            if (formattedResult != BatchPrinterSuccess)
                            {
                                *detail = "Unsupported or invalid workbook number format: " + numberFormat;
                                return formattedResult;
                            }
                            text.swap(formatted);
                        }
                        if (!text.empty())
                        {
                            style.size *= scale;
                            BatchPrinterOfficeMark mark;
                            mark.style = style; mark.text = text; mark.x = x + 2; mark.y = y;
                            mark.width = (std::max)(0.0, width - 4); mark.height = height;
                            const BatchPrinterXmlNode* align = xf == nullptr ? nullptr : xf->child("alignment");
                            const std::string horizontal = align == nullptr ? "" : align->attr("horizontal");
                            // Excel general/left text extends through adjacent empty cells on the same page.
                            // Keep numeric values and explicitly wrapped/merged cells within their own rectangle.
                            if (!numeric && (horizontal.empty() || horizontal == "left") && width == cellWidth &&
                                height == cellHeight && (align == nullptr || align->attr("wrapText") != "1"))
                            {
                                for (int next = col + 1; next < colEnds[colPage]; ++next)
                                {
                                    const auto neighbor = cells.find(std::make_pair(row, next));
                                    bool blocked = neighbor != cells.end() && !neighbor->second->content().empty();
                                    for (size_t merged = 0; merged < merges.size(); ++merged)
                                    {
                                        const std::vector<int>& bounds = merges[merged];
                                        if (row >= bounds[0] && row <= bounds[2] && next >= bounds[1] && next <= bounds[3])
                                        {
                                            blocked = true;
                                        }
                                    }
                                    if (blocked)
                                    {
                                        break;
                                    }
                                    width += widths[next] * scale;
                                }
                            }
                            std::vector<std::string> lines;
                            const BatchPrinterResult wrapped = OfficeCellLines(text, style,
                                (std::max)(0.0, width - 4), align != nullptr && align->attr("wrapText") == "1",
                                m_exit, &lines);
                            if (wrapped != BatchPrinterSuccess)
                            {
                                return wrapped;
                            }
                            const double lineHeight = style.size * 1.2;
                            const double textHeight = lineHeight * lines.size();
                            const std::string vertical = align == nullptr ? "bottom" : align->attr("vertical", "bottom");
                            double lineY = y;
                            if (vertical == "bottom")
                            {
                                lineY += (std::max)(0.0, height - textHeight);
                            }
                            else if (vertical == "center")
                            {
                                lineY += (std::max)(0.0, (height - textHeight) / 2);
                            }
                            for (size_t line = 0; line < lines.size() && lineY < y + height; ++line)
                            {
                                double textWidth = 0;
                                const BatchPrinterResult measured = BatchPrinterOfficeCanvas::measure(lines[line], style, &textWidth);
                                if (measured != BatchPrinterSuccess)
                                {
                                    return measured;
                                }
                                mark.text = lines[line];
                                mark.x = x + 2;
                                if ((numeric && horizontal.empty()) || horizontal == "right")
                                {
                                    mark.x = (std::max)(x + 2, x + width - 2 - textWidth);
                                }
                                else if (horizontal == "center")
                                {
                                    mark.x = (std::max)(x + 2, x + (width - textWidth) / 2);
                                }
                                mark.y = lineY;
                                mark.width = (std::max)(0.0, x + width - mark.x - 1);
                                mark.height = (std::max)(0.0, y + height - mark.y);
                                page.marks.push_back(mark);
                                lineY += lineHeight;
                            }
                        }
                    }
                    x += cellWidth;
                }
                y += heights[row] * scale;
            }
            pages->push_back(page);
        }
    }
    return BatchPrinterSuccess;
}


BatchPrinterResult BatchPrinterExcelLayout::runLegacy(const std::string& workbook,
    std::vector<BatchPrinterOfficePage>* pages, std::string* detail)
{
    std::vector<std::shared_ptr<BatchPrinterXmlNode> > sheets;
    BatchPrinterResult result = BatchPrinterBiff::read(workbook, m_exit, &sheets, &m_styles, &m_date1904, detail);
    if (result != BatchPrinterSuccess)
    {
        return result;
    }
    pages->clear();
    for (size_t index = 0; index < sheets.size(); ++index)
    {
        result = sheet(*sheets[index], "", pages, detail);
        if (result != BatchPrinterSuccess)
        {
            return result;
        }
    }
    if (pages->empty())
    {
        *detail = "Workbook has no printable worksheet content";
        return BatchPrinterRenderFailed;
    }
    return BatchPrinterSuccess;
}
