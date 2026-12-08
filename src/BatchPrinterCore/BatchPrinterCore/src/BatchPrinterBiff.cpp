#include "BatchPrinterBiff.h"
#include <sstream>
#include <iomanip>
#include <locale>
#include <cstring>
#include <cmath>

/** 读取已经检查边界的小端16位字段 */
static uint16_t Biff16(const unsigned char* data)
{
    return static_cast<uint16_t>(data[0] | (static_cast<uint16_t>(data[1]) << 8));
}

/** 读取已经检查边界的小端32位字段 */
static uint32_t Biff32(const unsigned char* data)
{
    return Biff16(data) | (static_cast<uint32_t>(Biff16(data + 2)) << 16);
}

/** 有效Unicode码点转UTF-8，调用方处理代理对 */
static void BiffUtf8(uint32_t code, std::string* text)
{
    if (code < 0x80)
    {
        text->push_back(static_cast<char>(code));
    }
    else if (code < 0x800)
    {
        text->push_back(static_cast<char>(0xc0 | (code >> 6)));
        text->push_back(static_cast<char>(0x80 | (code & 63)));
    }
    else if (code < 0x10000)
    {
        text->push_back(static_cast<char>(0xe0 | (code >> 12)));
        text->push_back(static_cast<char>(0x80 | ((code >> 6) & 63)));
        text->push_back(static_cast<char>(0x80 | (code & 63)));
    }
    else
    {
        text->push_back(static_cast<char>(0xf0 | (code >> 18)));
        text->push_back(static_cast<char>(0x80 | ((code >> 12) & 63)));
        text->push_back(static_cast<char>(0x80 | ((code >> 6) & 63)));
        text->push_back(static_cast<char>(0x80 | (code & 63)));
    }
}

BatchPrinterBiffRecord::BatchPrinterBiffRecord() :
type(0),
offset(0),
length(0)
{

}

BatchPrinterBiffString::BatchPrinterBiffString(const std::vector<std::string>& parts, size_t offset) :
m_parts(parts),
m_part(0),
m_offset(offset)
{

}

bool BatchPrinterBiffString::number(size_t bytes, uint32_t* value)
{
    if (value == nullptr || bytes > 4)
    {
        return false;
    }
    *value = 0;
    for (size_t index = 0; index < bytes; ++index)
    {
        while (m_part < m_parts.size() && m_offset == m_parts[m_part].size())
        {
            ++m_part;
            m_offset = 0;
        }
        if (m_part >= m_parts.size() || m_offset > m_parts[m_part].size())
        {
            return false;
        }
        *value |= static_cast<uint32_t>(static_cast<unsigned char>(m_parts[m_part][m_offset++])) << (index * 8);
    }
    return true;
}

bool BatchPrinterBiffString::skip(size_t bytes)
{
    while (bytes > 0)
    {
        if (m_part >= m_parts.size() || m_offset > m_parts[m_part].size())
        {
            return false;
        }
        const size_t left = m_parts[m_part].size() - m_offset;
        const size_t count = bytes < left ? bytes : left;
        m_offset += count;
        bytes -= count;
        if (bytes > 0)
        {
            ++m_part;
            m_offset = 0;
        }
    }
    return true;
}

bool BatchPrinterBiffString::text(std::string* value, bool shortCount)
{
    uint32_t count = 0, flags = 0, runs = 0, extra = 0;
    value->clear();
    if (!number(shortCount ? 1 : 2, &count) || !number(1, &flags) || (flags & ~13u) != 0 ||
        ((flags & 8) != 0 && !number(2, &runs)) || ((flags & 4) != 0 && !number(4, &extra)))
    {
        return false;
    }
    bool wide = (flags & 1) != 0;
    uint32_t high = 0;
    for (uint32_t index = 0; index < count; ++index)
    {
        if (m_part >= m_parts.size())
        {
            return false;
        }
        if (m_offset == m_parts[m_part].size())
        {
            ++m_part;
            m_offset = 0;
            if (!number(1, &flags) || flags > 1)
            {
                return false;
            }
            wide = flags != 0;
        }
        if (m_part >= m_parts.size() || m_offset > m_parts[m_part].size() ||
            m_parts[m_part].size() - m_offset < (wide ? 2u : 1u))
        {
            return false;
        }
        uint32_t code = 0;
        if (!number(wide ? 2 : 1, &code))
        {
            return false;
        }
        if (high != 0)
        {
            if (code < 0xdc00 || code > 0xdfff)
            {
                return false;
            }
            BiffUtf8(0x10000 + ((high - 0xd800) << 10) + code - 0xdc00, value);
            high = 0;
        }
        else if (code >= 0xd800 && code <= 0xdbff)
        {
            high = code;
        }
        else if (code >= 0xdc00 && code <= 0xdfff)
        {
            return false;
        }
        else
        {
            BiffUtf8(code, value);
        }
    }
    return high == 0 && skip(static_cast<size_t>(runs) * 4) && skip(extra);
}

/** 无区域设置的数字表示，用于共用工作表模型 */
static std::string BiffNumber(double value)
{
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(15) << value;
    return stream.str();
}

/** 添加模型子节点并返回共享所有权 */
static std::shared_ptr<BatchPrinterXmlNode> BiffNode(BatchPrinterXmlNode* parent, const std::string& name)
{
    std::shared_ptr<BatchPrinterXmlNode> node(new BatchPrinterXmlNode());
    node->name = name;
    if (parent != nullptr)
    {
        parent->children.push_back(node);
    }
    return node;
}

/** 由行列索引构造A1引用 */
static std::string BiffReference(uint32_t row, uint32_t col)
{
    std::string name;
    for (++col; col != 0; col = (col - 1) / 26)
    {
        name.insert(name.begin(), static_cast<char>('A' + (col - 1) % 26));
    }
    return name + BiffNumber(row + 1);
}

/** 读取一个记录及所有直接续段 */
static std::vector<std::string> BiffParts(const std::string& bytes,
    const std::vector<BatchPrinterBiffRecord>& records, size_t index)
{
    std::vector<std::string> parts;
    do
    {
        parts.push_back(bytes.substr(records[index].offset + 4, records[index].length));
        ++index;
    } while (index < records.size() && records[index].type == 0x003c);
    return parts;
}

/** 解码RK整数/浮点值，包含除100标志 */
static double BiffRk(uint32_t raw)
{
    double value = 0;
    if ((raw & 2) != 0)
    {
        value = (raw & 0x80000000) != 0 ? static_cast<double>(raw >> 2) - 1073741824.0 : raw >> 2;
    }
    else
    {
        const uint64_t bits = static_cast<uint64_t>(raw & 0xfffffffcu) << 32;
        memcpy(&value, &bits, sizeof(value));
    }
    return (raw & 1) != 0 ? value / 100 : value;
}

/** Excel保存的错误值不作为布尔值或二进制文字输出 */
static std::string BiffError(unsigned char code)
{
    switch (code)
    {
    case 0: return "#NULL!";
    case 7: return "#DIV/0!";
    case 15: return "#VALUE!";
    case 23: return "#REF!";
    case 29: return "#NAME?";
    case 36: return "#NUM!";
    case 42: return "#N/A";
    default: return "#ERROR!";
    }
}

BatchPrinterResult BatchPrinterBiff::read(const std::string& bytes, const std::atomic<bool>& exitFlag,
    std::vector<std::shared_ptr<BatchPrinterXmlNode> >* sheets,
    std::shared_ptr<BatchPrinterXmlNode>* styles, bool* date1904, std::string* detail)
{
    if (sheets == nullptr || styles == nullptr || date1904 == nullptr || detail == nullptr)
    {
        return BatchPrinterInvalidArgument;
    }
    *detail = "Invalid or truncated Excel BIFF record";
    sheets->clear();
    *date1904 = false;
    std::vector<BatchPrinterBiffRecord> records;
    std::map<size_t, size_t> recordAt;
    const unsigned char* raw = reinterpret_cast<const unsigned char*>(bytes.data());
    size_t depth = 0, globalsEnd = 0;
    for (size_t position = 0; position < bytes.size();)
    {
        if (exitFlag.load())
        {
            return BatchPrinterCanceled;
        }
        // Compound streams may end with zero padding after their final EOF.
        if (depth == 0 && bytes.find_first_not_of('\0', position) == std::string::npos)
        {
            break;
        }
        if (bytes.size() - position < 4)
        {
            return BatchPrinterRenderFailed;
        }
        BatchPrinterBiffRecord record;
        record.type = Biff16(raw + position);
        record.length = Biff16(raw + position + 2);
        record.offset = position;
        if (record.length > bytes.size() - position - 4)
        {
            return BatchPrinterRenderFailed;
        }
        if (record.type == 0x0809)
        {
            if (record.length < 4 || Biff16(raw + position + 4) != 0x0600)
            {
                *detail = "Only Excel 97-2003 BIFF8 is currently supported";
                return BatchPrinterUnsupportedFormat;
            }
            ++depth;
        }
        else if (record.type == 0x000a)
        {
            if (depth == 0)
            {
                return BatchPrinterRenderFailed;
            }
            if (--depth == 0 && globalsEnd == 0)
            {
                globalsEnd = records.size();
            }
        }
        recordAt[position] = records.size();
        records.push_back(record);
        position += 4 + record.length;
        if (records.size() > 2000000)
        {
            *detail = "Excel record count exceeds 2000000";
            return BatchPrinterLimitExceeded;
        }
    }
    if (depth != 0 || records.empty() || records[0].type != 0x0809 || globalsEnd == 0 || Biff16(raw + 6) != 5)
    {
        return BatchPrinterRenderFailed;
    }
    *styles = BiffNode(nullptr, "styleSheet");
    const auto fonts = BiffNode(styles->get(), "fonts");
    const auto xfs = BiffNode(styles->get(), "cellXfs");
    const auto formats = BiffNode(styles->get(), "numFmts");
    std::vector<std::string> strings;
    std::vector<size_t> starts;
    for (size_t index = 1; index < globalsEnd; ++index)
    {
        if (exitFlag.load())
        {
            return BatchPrinterCanceled;
        }
        const BatchPrinterBiffRecord& record = records[index];
        const unsigned char* data = raw + record.offset + 4;
        const size_t length = record.length;
        if (record.type == 0x002f)
        {
            *detail = "This workbook is encrypted; save an unencrypted copy before previewing";
            return BatchPrinterUnsupportedFormat;
        }
        if (record.type == 0x0085)
        {
            if (length < 8)
            {
                return BatchPrinterRenderFailed;
            }
            if (data[4] == 0 && data[5] == 0)
            {
                const auto found = recordAt.find(Biff32(data));
                if (found == recordAt.end() || found->second <= globalsEnd)
                {
                    return BatchPrinterRenderFailed;
                }
                starts.push_back(found->second);
            }
            else if (data[4] == 0 && data[5] == 2)
            {
                *detail = "Excel chart sheets require chart rendering";
                return BatchPrinterUnsupportedFormat;
            }
        }
        else if (record.type == 0x0022 && length >= 2)
        {
            *date1904 = Biff16(data) != 0;
        }
        else if (record.type == 0x00fc)
        {
            if (length < 8 || !strings.empty())
            {
                return BatchPrinterRenderFailed;
            }
            const uint32_t count = Biff32(data + 4);
            if (count > 200000 || count > Biff32(data))
            {
                *detail = "Excel unique string count is invalid or exceeds 200000";
                return count > 200000 ? BatchPrinterLimitExceeded : BatchPrinterRenderFailed;
            }
            const auto parts = BiffParts(bytes, records, index);
            BatchPrinterBiffString cursor(parts, 8);
            for (uint32_t entry = 0; entry < count; ++entry)
            {
                if (exitFlag.load())
                {
                    return BatchPrinterCanceled;
                }
                std::string value;
                if (!cursor.text(&value))
                {
                    *detail = "Invalid Excel shared string or CONTINUE boundary";
                    return BatchPrinterRenderFailed;
                }
                strings.push_back(value);
            }
        }
        else if (record.type == 0x0031 && length >= 16)
        {
            // BIFF font index 4 is reserved and has no FONT record.
            if (fonts->children.size() == 4)
            {
                BiffNode(fonts.get(), "font");
            }
            const auto parts = BiffParts(bytes, records, index);
            BatchPrinterBiffString cursor(parts, 14);
            std::string name;
            if (!cursor.text(&name, true))
            {
                return BatchPrinterRenderFailed;
            }
            const auto font = BiffNode(fonts.get(), "font");
            BiffNode(font.get(), "name")->attributes["val"] = name;
            BiffNode(font.get(), "sz")->attributes["val"] = BiffNumber(Biff16(data) / 20.0);
            if (Biff16(data + 6) >= 700)
            {
                BiffNode(font.get(), "b");
            }
            if ((Biff16(data + 2) & 2) != 0)
            {
                BiffNode(font.get(), "i");
            }
            if (data[10] != 0)
            {
                BiffNode(font.get(), "u");
            }
        }
        else if (record.type == 0x041e && length >= 5)
        {
            const auto parts = BiffParts(bytes, records, index);
            BatchPrinterBiffString cursor(parts, 2);
            std::string code;
            if (!cursor.text(&code))
            {
                return BatchPrinterRenderFailed;
            }
            const auto format = BiffNode(formats.get(), "numFmt");
            format->attributes["numFmtId"] = BiffNumber(Biff16(data));
            format->attributes["formatCode"] = code;
        }
        else if (record.type == 0x00e0 && length >= 20)
        {
            const auto xf = BiffNode(xfs.get(), "xf");
            xf->attributes["fontId"] = BiffNumber(Biff16(data));
            xf->attributes["numFmtId"] = BiffNumber(Biff16(data + 2));
            const auto alignment = BiffNode(xf.get(), "alignment");
            const unsigned char horizontal = data[6] & 7;
            alignment->attributes["wrapText"] = (data[6] & 8) != 0 ? "1" : "0";
            alignment->attributes["horizontal"] = horizontal == 1 ? "left" : (horizontal == 2 ? "center" : (horizontal == 3 ? "right" : ""));
            alignment->attributes["vertical"] = ((data[6] >> 4) & 7) == 0 ? "top" : (((data[6] >> 4) & 7) == 1 ? "center" : "bottom");
        }
    }
    size_t cellCount = 0;
    for (size_t sheetIndex = 0; sheetIndex < starts.size(); ++sheetIndex)
    {
        size_t index = starts[sheetIndex];
        const BatchPrinterBiffRecord& begin = records[index];
        if (begin.type != 0x0809 || begin.length < 4 || Biff16(raw + begin.offset + 6) != 0x0010)
        {
            return BatchPrinterRenderFailed;
        }
        const auto sheet = BiffNode(nullptr, "worksheet");
        const auto sheetData = BiffNode(sheet.get(), "sheetData");
        const auto cols = BiffNode(sheet.get(), "cols");
        const auto merges = BiffNode(sheet.get(), "mergeCells");
        const auto margins = BiffNode(sheet.get(), "pageMargins");
        std::map<uint32_t, std::shared_ptr<BatchPrinterXmlNode> > rows;
        std::shared_ptr<BatchPrinterXmlNode> pendingString;
        depth = 1;
        for (++index; index < records.size() && depth != 0; ++index)
        {
            if (exitFlag.load())
            {
                return BatchPrinterCanceled;
            }
            const BatchPrinterBiffRecord& record = records[index];
            const unsigned char* data = raw + record.offset + 4;
            const size_t length = record.length;
            if (record.type == 0x0809)
            {
                ++depth;
                continue;
            }
            if (record.type == 0x000a)
            {
                --depth;
                continue;
            }
            if (depth != 1)
            {
                continue;
            }
            // BIFF drawing objects are part of the printed sheet.  Silently
            // dropping charts, pictures or controls would make preview and
            // printing disagree with the document's actual content.
            if ((record.type == 0x00ec || record.type == 0x005d ||
                 record.type == 0x007f) && length != 0)
            {
                *detail = "Workbook contains a chart, picture or drawing that cannot be rendered";
                return BatchPrinterUnsupportedFormat;
            }
            const auto rowNode = [&](uint32_t row) -> std::shared_ptr<BatchPrinterXmlNode>
            {
                if (rows.find(row) == rows.end())
                {
                    rows[row] = BiffNode(sheetData.get(), "row");
                    rows[row]->attributes["r"] = BiffNumber(row + 1);
                }
                return rows[row];
            };
            const auto cellNode = [&](uint32_t row, uint32_t col, uint32_t xf) -> std::shared_ptr<BatchPrinterXmlNode>
            {
                const auto cell = BiffNode(rowNode(row).get(), "c");
                cell->attributes["r"] = BiffReference(row, col);
                cell->attributes["s"] = BiffNumber(xf);
                ++cellCount;
                return cell;
            };
            if (record.type == 0x0208 && length >= 16)
            {
                const auto row = rowNode(Biff16(data));
                row->attributes["ht"] = BiffNumber((Biff16(data + 6) & 0x7fff) / 20.0);
                row->attributes["hidden"] = (Biff16(data + 12) & 0x20) != 0 ? "1" : "0";
            }
            else if (record.type == 0x007d && length >= 12)
            {
                const auto col = BiffNode(cols.get(), "col");
                col->attributes["min"] = BiffNumber(Biff16(data) + 1);
                col->attributes["max"] = BiffNumber(Biff16(data + 2) + 1);
                col->attributes["width"] = BiffNumber(Biff16(data + 4) / 256.0);
                col->attributes["hidden"] = (Biff16(data + 8) & 1) != 0 ? "1" : "0";
            }
            else if (record.type == 0x00e5 && length >= 2)
            {
                const size_t count = Biff16(data);
                if (length != 2 + count * 8)
                {
                    return BatchPrinterRenderFailed;
                }
                for (size_t merge = 0; merge < count; ++merge)
                {
                    const unsigned char* range = data + 2 + merge * 8;
                    BiffNode(merges.get(), "mergeCell")->attributes["ref"] =
                        BiffReference(Biff16(range), Biff16(range + 4)) + ":" + BiffReference(Biff16(range + 2), Biff16(range + 6));
                }
            }
            else if (record.type >= 0x0026 && record.type <= 0x0029 && length == 8)
            {
                double value = 0;
                memcpy(&value, data, 8);
                const char* names[] = { "left", "right", "top", "bottom" };
                margins->attributes[names[record.type - 0x0026]] = BiffNumber(value);
            }
            else if (record.type == 0x00a1 && length >= 12)
            {
                const auto setup = BiffNode(sheet.get(), "pageSetup");
                const uint16_t flags = Biff16(data + 10);
                if ((flags & 4) == 0)
                {
                    setup->attributes["paperSize"] = BiffNumber(Biff16(data));
                    setup->attributes["scale"] = BiffNumber(Biff16(data + 2));
                    setup->attributes["orientation"] = (flags & 2) != 0 ? "portrait" : "landscape";
                }
            }
            else if (record.type == 0x0207)
            {
                if (!pendingString)
                {
                    return BatchPrinterRenderFailed;
                }
                const auto parts = BiffParts(bytes, records, index);
                BatchPrinterBiffString cursor(parts, 0);
                if (!cursor.text(&pendingString->text))
                {
                    return BatchPrinterRenderFailed;
                }
                pendingString.reset();
            }
            else if (record.type == 0x00bd)
            {
                if (length < 12 || (length - 6) % 6 != 0 ||
                    Biff16(data + 2) + (length - 6) / 6 - 1 != Biff16(data + length - 2) || Biff16(data + length - 2) > 255)
                {
                    return BatchPrinterRenderFailed;
                }
                for (size_t entry = 0; entry < (length - 6) / 6; ++entry)
                {
                    const auto cell = cellNode(Biff16(data), Biff16(data + 2) + static_cast<uint32_t>(entry), Biff16(data + 4 + entry * 6));
                    BiffNode(cell.get(), "v")->text = BiffNumber(BiffRk(Biff32(data + 6 + entry * 6)));
                }
            }
            else if (record.type == 0x00fd || record.type == 0x0204 || record.type == 0x0203 ||
                record.type == 0x027e || record.type == 0x0006 || record.type == 0x0205)
            {
                const size_t required = record.type == 0x0205 ? 8 : (record.type == 0x0204 ? 9 :
                    (record.type == 0x0203 || record.type == 0x0006 ? 14 : 10));
                if (length < required || Biff16(data + 2) > 255 || pendingString)
                {
                    return BatchPrinterRenderFailed;
                }
                const auto cell = cellNode(Biff16(data), Biff16(data + 2), Biff16(data + 4));
                const auto value = BiffNode(cell.get(), "v");
                if (record.type == 0x00fd)
                {
                    const uint32_t id = Biff32(data + 6);
                    if (id >= strings.size())
                    {
                        *detail = "Excel cell references an invalid shared string index";
                        return BatchPrinterRenderFailed;
                    }
                    cell->attributes["t"] = "str";
                    value->text = strings[id];
                }
                else if (record.type == 0x0204)
                {
                    const auto parts = BiffParts(bytes, records, index);
                    BatchPrinterBiffString cursor(parts, 6);
                    cell->attributes["t"] = "str";
                    if (!cursor.text(&value->text))
                    {
                        return BatchPrinterRenderFailed;
                    }
                }
                else if (record.type == 0x027e)
                {
                    value->text = BiffNumber(BiffRk(Biff32(data + 6)));
                }
                else if (record.type == 0x0205)
                {
                    cell->attributes["t"] = data[7] == 0 ? "b" : "e";
                    value->text = data[7] == 0 ? (data[6] == 0 ? "0" : "1") : BiffError(data[6]);
                }
                else if (record.type == 0x0006 && Biff16(data + 12) == 0xffff)
                {
                    cell->attributes["t"] = "str";
                    if (data[6] == 0)
                    {
                        pendingString = value;
                    }
                    else if (data[6] == 1)
                    {
                        value->text = data[8] == 0 ? "FALSE" : "TRUE";
                    }
                    else if (data[6] == 2)
                    {
                        value->text = BiffError(data[8]);
                    }
                    else if (data[6] != 3)
                    {
                        return BatchPrinterRenderFailed;
                    }
                }
                else
                {
                    double number = 0;
                    memcpy(&number, data + 6, 8);
                    value->text = BiffNumber(number);
                }
            }
            if (cellCount > 200000)
            {
                *detail = "Excel cell count exceeds 200000";
                return BatchPrinterLimitExceeded;
            }
        }
        if (depth != 0 || pendingString)
        {
            return BatchPrinterRenderFailed;
        }
        sheets->push_back(sheet);
    }
    detail->clear();
    return sheets->empty() ? BatchPrinterNotFound : BatchPrinterSuccess;
}
