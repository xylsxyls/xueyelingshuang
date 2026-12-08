#include "BatchPrinterNumberFormat.h"
#include <stdint.h>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <locale>
#include <map>
#include <stdlib.h>
#include <vector>

std::string BatchPrinterNumberFormat::builtin(uint32_t id)
{
    switch (id)
    {
    case 0: return "General";
    case 1: return "0";
    case 2: return "0.00";
    case 3: return "#,##0";
    case 4: return "#,##0.00";
    case 9: return "0%";
    case 10: return "0.00%";
    case 11: return "0.00E+00";
    case 14: return "yyyy/m/d";
    case 15: return "d-mmm-yy";
    case 16: return "d-mmm";
    case 17: return "mmm-yy";
    case 18: return "h:mm AM/PM";
    case 19: return "h:mm:ss AM/PM";
    case 20: return "h:mm";
    case 21: return "h:mm:ss";
    case 22: return "yyyy/m/d h:mm";
    case 37: return "#,##0;(#,##0)";
    case 38: return "#,##0;[Red](#,##0)";
    case 39: return "#,##0.00;(#,##0.00)";
    case 40: return "#,##0.00;[Red](#,##0.00)";
    case 45: return "mm:ss";
    case 46: return "[h]:mm:ss";
    case 47: return "mm:ss.0";
    case 49: return "@";
    default: return "";
    }
}

/** 写入带最小位数的整数
@param [in] value 整数
@param [in] digits 最小宽度
@return 以零填充的文本
*/
static std::string NumberDigits(int64_t value, int digits)
{
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setfill('0') << std::setw(digits) << value;
    return stream.str();
}

/** 取得格式串中一个完整 UTF-8 字符的字节数
@param [in] text UTF-8 格式串
@param [in] index 待读取字符的字节偏移
@return 字符字节数，偏移越界或编码无效时返回零
*/
static size_t NumberCharacterSize(const std::string& text, size_t index)
{
    if (index >= text.size())
    {
        return 0;
    }
    const unsigned char first = static_cast<unsigned char>(text[index]);
    const size_t size = first < 0x80 ? 1 : (first >= 0xc2 && first <= 0xdf ? 2 :
        (first >= 0xe0 && first <= 0xef ? 3 : (first >= 0xf0 && first <= 0xf4 ? 4 : 0)));
    if (size == 0 || size > text.size() - index)
    {
        return 0;
    }
    for (size_t offset = 1; offset < size; ++offset)
    {
        if ((static_cast<unsigned char>(text[index + offset]) & 0xc0) != 0x80)
        {
            return 0;
        }
    }
    if (size >= 3)
    {
        const unsigned char second = static_cast<unsigned char>(text[index + 1]);
        if ((first == 0xe0 && second < 0xa0) || (first == 0xed && second >= 0xa0) ||
            (first == 0xf0 && second < 0x90) || (first == 0xf4 && second >= 0x90))
        {
            return 0;
        }
    }
    return size;
}

BatchPrinterResult BatchPrinterNumberFormat::apply(const std::string& value, const std::string& format,
    bool date1904, std::string* output)
{
    if (output == nullptr || format.empty()) return BatchPrinterUnsupportedFormat;
    if (format.size() > 4096)
    {
        return BatchPrinterLimitExceeded;
    }
    char* end = nullptr;
    const double number = strtod(value.c_str(), &end);
    if (end == value.c_str() || *end != '\0' || !(number > -1e300 && number < 1e300)) return BatchPrinterRenderFailed;
    if (format == "General" || format == "@") { *output = value; return BatchPrinterSuccess; }
    std::vector<std::string> sections(1);
    bool quoted = false;
    for (size_t index = 0; index < format.size(); ++index)
    {
        const char ch = format[index];
        if (!quoted && (ch == '\\' || ch == '_' || ch == '*'))
        {
            const size_t size = NumberCharacterSize(format, index + 1);
            if (size == 0)
            {
                return BatchPrinterUnsupportedFormat;
            }
            sections.back().append(format, index, size + 1);
            index += size;
            continue;
        }
        if (ch == '"') quoted = !quoted;
        if (!quoted && ch == ';') sections.push_back("");
        else sections.back().push_back(ch);
    }
    if (quoted || sections.size() > 4)
    {
        return BatchPrinterUnsupportedFormat;
    }
    std::string selected = sections[number < 0 && sections.size() > 1 ? 1 : (number == 0 && sections.size() > 2 ? 2 : 0)];
    std::string pattern, prefix, suffix;
    std::map<size_t, std::string> literals;
    bool hasDigits = false;
    quoted = false;
    for (size_t index = 0; index < selected.size(); ++index)
    {
        char ch = selected[index];
        if (ch == '"') { quoted = !quoted; continue; }
        if (!quoted && ch == '\\')
        {
            const size_t size = NumberCharacterSize(selected, index + 1);
            if (size == 0)
            {
                return BatchPrinterUnsupportedFormat;
            }
            const std::string literal = selected.substr(index + 1, size);
            (hasDigits ? suffix : prefix) += literal;
            literals[pattern.size()] += literal;
            index += size;
            continue;
        }
        if (quoted)
        {
            (hasDigits ? suffix : prefix).push_back(ch);
            literals[pattern.size()].push_back(ch);
            continue;
        }
        if (ch == '_' || ch == '*')
        {
            const size_t size = NumberCharacterSize(selected, index + 1);
            if (size == 0)
            {
                return BatchPrinterUnsupportedFormat;
            }
            index += size;
            continue;
        }
        if (ch == '[')
        {
            const size_t close = selected.find(']', index + 1);
            if (close == std::string::npos) return BatchPrinterUnsupportedFormat;
            const std::string tag = selected.substr(index + 1, close - index - 1);
            if (tag == "h" || tag == "m" || tag == "s") pattern += "[" + tag + "]";
            else if (!tag.empty() && (tag[0] == '<' || tag[0] == '>' || tag[0] == '=')) return BatchPrinterUnsupportedFormat;
            else if (!tag.empty() && tag[0] == '$')
            {
                const size_t dash = tag.find('-');
                const std::string currency = tag.substr(1, dash == std::string::npos ? std::string::npos : dash - 1);
                prefix += currency;
                literals[pattern.size()] += currency;
            }
            index = close;
            continue;
        }
        if (ch == '0' || ch == '#' || ch == '?') hasDigits = true;
        if (ch >= 'A' && ch <= 'Z' && ch != 'E') ch = static_cast<char>(ch - 'A' + 'a');
        pattern.push_back(ch);
    }
    const bool date = pattern.find_first_of("ymdhs") != std::string::npos;
    if (date)
    {
        if (number < 0 || number > 2958465) return BatchPrinterRenderFailed;
        int64_t serial = static_cast<int64_t>(floor(number));
        const bool leapBug = !date1904 && serial == 60;
        int64_t days = serial - (date1904 ? -1462 : 0) - 25569;
        if (!date1904 && serial < 60) ++days;
        const int64_t z = days + 719468;
        const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
        const uint32_t doe = static_cast<uint32_t>(z - era * 146097);
        const uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
        int year = static_cast<int>(yoe + era * 400);
        const uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
        const uint32_t mp = (5 * doy + 2) / 153;
        int day = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
        int month = static_cast<int>(mp) + (mp < 10 ? 3 : -9);
        year += month <= 2;
        if (leapBug) { year = 1900; month = 2; day = 29; }
        int seconds = static_cast<int>(floor((number - floor(number)) * 86400 + 0.00001));
        const int hour = seconds / 3600;
        const int minute = seconds / 60 % 60;
        seconds %= 60;
        const bool ampm = pattern.find("am/pm") != std::string::npos;
        const char* months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        std::string text;
        char previousDateToken = '\0';
        for (size_t index = 0; index < pattern.size();)
        {
            const auto literal = literals.find(index);
            if (literal != literals.end())
            {
                text += literal->second;
            }
            if (pattern.compare(index, 5, "am/pm") == 0) { text += hour < 12 ? "AM" : "PM"; index += 5; continue; }
            if (pattern[index] == '[')
            {
                const size_t close = pattern.find(']', index);
                const char unit = pattern[index + 1];
                text += NumberDigits(static_cast<int64_t>(floor(number * (unit == 'h' ? 24 : (unit == 'm' ? 1440 : 86400)))), 1);
                previousDateToken = unit;
                index = close + 1;
                continue;
            }
            const char ch = pattern[index];
            size_t length = 1;
            while (index + length < pattern.size() && pattern[index + length] == ch &&
                literals.find(index + length) == literals.end())
            {
                ++length;
            }
            if (ch == 'y') text += NumberDigits(length <= 2 ? year % 100 : year, length <= 2 ? 2 : 4);
            else if (ch == 'd')
            {
                if (length > 2) return BatchPrinterUnsupportedFormat;
                text += NumberDigits(day, static_cast<int>(length));
            }
            else if (ch == 'h')
            {
                text += NumberDigits(ampm ? (hour % 12 == 0 ? 12 : hour % 12) : hour, static_cast<int>(length));
            }
            else if (ch == 's')
            {
                text += NumberDigits(seconds, static_cast<int>(length));
            }
            else if (ch == 'm')
            {
                const size_t nextToken = pattern.find_first_of("ymdhs", index + length);
                const bool minutes = length <= 2 && (previousDateToken == 'h' ||
                    (nextToken != std::string::npos && pattern[nextToken] == 's'));
                if (minutes) text += NumberDigits(minute, static_cast<int>(length));
                else if (length == 3) text += months[month - 1];
                else if (length > 3) return BatchPrinterUnsupportedFormat;
                else text += NumberDigits(month, static_cast<int>(length));
            }
            else text.append(length, ch);
            if (ch == 'y' || ch == 'm' || ch == 'd' || ch == 'h' || ch == 's')
            {
                previousDateToken = ch;
            }
            index += length;
        }
        const auto literal = literals.find(pattern.size());
        if (literal != literals.end())
        {
            text += literal->second;
        }
        *output = text;
        return BatchPrinterSuccess;
    }
    if (pattern.find('?') != std::string::npos || pattern.find('/') != std::string::npos) return BatchPrinterUnsupportedFormat;
    const size_t start = pattern.find_first_of("0#");
    const size_t last = pattern.find_last_of("0#");
    if (start == std::string::npos) { *output = prefix + pattern + suffix; return BatchPrinterSuccess; }
    const size_t point = pattern.find('.', start);
    const size_t exponent = pattern.find('E', start);
    const size_t numericEnd = exponent == std::string::npos ? last + 1 : exponent;
    int precision = 0;
    int minimumPrecision = 0;
    if (point != std::string::npos && point < numericEnd)
    {
        for (size_t index = point + 1; index < numericEnd; ++index)
        {
            if (pattern[index] == '0' || pattern[index] == '#')
            {
                ++precision;
            }
            if (pattern[index] == '0')
            {
                minimumPrecision = precision;
            }
        }
    }
    if (precision > 30) return BatchPrinterLimitExceeded;
    double display = number;
    if (number < 0 && sections.size() > 1) display = -display;
    if (pattern.find('%') != std::string::npos) display *= 100;
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    if (exponent != std::string::npos) stream << std::uppercase << std::scientific;
    else stream << std::fixed;
    stream << std::setprecision(precision) << display;
    std::string text = stream.str();
    const size_t decimal = text.find('.');
    size_t fractionalEnd = text.find('E');
    if (fractionalEnd == std::string::npos)
    {
        fractionalEnd = text.size();
    }
    if (decimal != std::string::npos && decimal < fractionalEnd)
    {
        while (fractionalEnd > decimal + 1 + minimumPrecision && text[fractionalEnd - 1] == '0')
        {
            text.erase(--fractionalEnd, 1);
        }
        if (fractionalEnd == decimal + 1)
        {
            text.erase(decimal, 1);
        }
    }
    if (exponent == std::string::npos)
    {
        const size_t integerEnd = point != std::string::npos && point < numericEnd ? point : numericEnd;
        size_t minimumDigits = 0;
        for (size_t index = start; index < integerEnd; ++index)
        {
            if (pattern[index] == '0')
            {
                ++minimumDigits;
            }
        }
        size_t integerSize = text.find('.');
        if (integerSize == std::string::npos)
        {
            integerSize = text.size();
        }
        const size_t sign = !text.empty() && text[0] == '-' ? 1 : 0;
        integerSize -= sign;
        if (integerSize < minimumDigits)
        {
            text.insert(sign, minimumDigits - integerSize, '0');
        }
        else if (minimumDigits == 0 && integerSize == 1 && text[sign] == '0')
        {
            text.erase(sign, 1);
            if (text == "-")
            {
                text.clear();
            }
        }
    }
    else
    {
        // MSVC 2013 的流默认使用三位指数；按文件保存的格式统一指数宽度。
        const size_t marker = text.find('E');
        if (marker == std::string::npos || marker + 2 >= text.size())
        {
            return BatchPrinterRenderFailed;
        }
        size_t minimumDigits = 0;
        for (size_t index = exponent + 1; index <= last; ++index)
        {
            if (pattern[index] == '0')
            {
                ++minimumDigits;
            }
        }
        if (minimumDigits == 0)
        {
            minimumDigits = 1;
        }
        const size_t digits = marker + 2;
        while (text.size() - digits > minimumDigits && text[digits] == '0')
        {
            text.erase(digits, 1);
        }
        if (text.size() - digits < minimumDigits)
        {
            text.insert(digits, minimumDigits - (text.size() - digits), '0');
        }
        if (text[marker + 1] == '+' && exponent + 1 < pattern.size() && pattern[exponent + 1] == '-')
        {
            text.erase(marker + 1, 1);
        }
    }
    if (exponent == std::string::npos && pattern.substr(start, point == std::string::npos ? last - start + 1 : point - start).find(',') != std::string::npos)
    {
        size_t separator = text.find('.');
        if (separator == std::string::npos) separator = text.size();
        const size_t first = !text.empty() && text[0] == '-' ? 1 : 0;
        while (separator > first + 3) { separator -= 3; text.insert(separator, ","); }
    }
    *output = prefix + pattern.substr(0, start) + text + pattern.substr(last + 1) + suffix;
    return BatchPrinterSuccess;
}