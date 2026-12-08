#include <algorithm>
#include "BatchPrinterPackage.h"
#if defined(_WIN32)
#include "zlib/zlib.h"
#if defined(_DEBUG)
#pragma comment(lib, "zlibstaticd.lib")
#else
#pragma comment(lib, "zlibstatic.lib")
#endif
#else
#include <zlib.h>
#endif
#include "CStringManager/CStringManagerAPI.h"
#include <stdio.h>
#include <memory>
#include <string.h>

/** 从已验证边界的数据读取小端16位数
@param [in] value 至少2字节
@return 数值
*/
static uint16_t PackageU16(const unsigned char* value)
{
    return static_cast<uint16_t>(value[0] | (static_cast<uint16_t>(value[1]) << 8));
}

/** 从已验证边界的数据读取小端32位数
@param [in] value 至少4字节
@return 数值
*/
static uint32_t PackageU32(const unsigned char* value)
{
    return PackageU16(value) | (static_cast<uint32_t>(PackageU16(value + 2)) << 16);
}

/** 核对候选结束记录指向的中央目录结构，排除备注中的同名字节
@param [in] bytes 完整 ZIP 数据
@param [in] end 已确认至少有 22 字节的普通结束记录偏移
@param [in] exitFlag 协作取消标记
@return 条目数量、记录边界和目录总长度一致时返回 true
*/
static bool PackageDirectoryMatches(const std::vector<unsigned char>& bytes, size_t end,
    const std::atomic<bool>& exitFlag)
{
    const unsigned char* directory = bytes.data() + end;
    const uint32_t count = PackageU16(directory + 10);
    const uint32_t directoryBytes = PackageU32(directory + 12);
    const uint32_t directoryOffset = PackageU32(directory + 16);
    if (static_cast<uint64_t>(directoryOffset) + directoryBytes != end)
    {
        return false;
    }
    size_t position = directoryOffset;
    for (uint32_t index = 0; index < count; ++index)
    {
        if (exitFlag.load() || position > end || end - position < 46)
        {
            return false;
        }
        const unsigned char* entry = bytes.data() + position;
        if (PackageU32(entry) != 0x02014b50)
        {
            return false;
        }
        const uint16_t nameBytes = PackageU16(entry + 28);
        const size_t recordBytes = 46u + nameBytes + PackageU16(entry + 30) + PackageU16(entry + 32);
        if (nameBytes == 0 || recordBytes > end - position)
        {
            return false;
        }
        position += recordBytes;
    }
    return position == end;
}

BatchPrinterResult BatchPrinterPackage::open(const std::string& path, uint32_t limit,
    const std::atomic<bool>& exitFlag, std::string* detail)
{
    if (detail == nullptr || path.empty() || limit < 22) return BatchPrinterInvalidArgument;
    m_bytes.clear();
    m_entries.clear();
#if defined(_WIN32)
    FILE* raw = _wfopen(CStringManager::Utf8ToUnicode(path).c_str(), L"rb");
#else
    FILE* raw = fopen(path.c_str(), "rb");
#endif
    if (raw == nullptr) return BatchPrinterAccessDenied;
    std::unique_ptr<FILE, int(*)(FILE*)> file(raw, &fclose);
    if (fseek(raw, 0, SEEK_END) != 0) return BatchPrinterAccessDenied;
    const long length = ftell(raw);
    if (length < 22)
    {
        *detail = "Office package is not a complete ZIP archive; it may be damaged or have a mismatched extension";
        return BatchPrinterRenderFailed;
    }
    if (static_cast<unsigned long>(length) > limit) return BatchPrinterLimitExceeded;
    if (fseek(raw, 0, SEEK_SET) != 0) return BatchPrinterAccessDenied;
    m_bytes.resize(static_cast<size_t>(length));
    for (size_t offset = 0; offset < m_bytes.size();)
    {
        if (exitFlag.load()) return BatchPrinterCanceled;
        const size_t count = m_bytes.size() - offset < 65536 ? m_bytes.size() - offset : 65536;
        if (fread(m_bytes.data() + offset, 1, count, raw) != count) return BatchPrinterAccessDenied;
        offset += count;
    }
    if (m_bytes.size() < 4 ||
        !(PackageU32(m_bytes.data()) == 0x04034b50 || PackageU32(m_bytes.data()) == 0x06054b50 ||
            PackageU32(m_bytes.data()) == 0x08074b50))
    {
        *detail = "Office package content is not a valid ZIP archive; it may be a legacy document or have a mismatched extension";
        return BatchPrinterUnsupportedFormat;
    }
    const size_t first = m_bytes.size() > 65557 ? m_bytes.size() - 65557 : 0;
    size_t end = m_bytes.size() - 22;
    size_t unsupportedEnd = m_bytes.size();
    for (;; --end)
    {
        if (exitFlag.load())
        {
            return BatchPrinterCanceled;
        }
        if (PackageU32(m_bytes.data() + end) == 0x06054b50 &&
            end + 22 + PackageU16(m_bytes.data() + end + 20) == m_bytes.size())
        {
            const unsigned char* candidate = m_bytes.data() + end;
            if (PackageU16(candidate + 4) != 0 || PackageU16(candidate + 6) != 0 ||
                PackageU16(candidate + 8) != PackageU16(candidate + 10) ||
                PackageU16(candidate + 10) > 20000 || PackageU32(candidate + 12) == 0xffffffffu ||
                PackageU32(candidate + 16) == 0xffffffffu)
            {
                if (unsupportedEnd == m_bytes.size())
                {
                    unsupportedEnd = end;
                }
            }
            else if (PackageDirectoryMatches(m_bytes, end, exitFlag))
            {
                break;
            }
        }
        if (end == first)
        {
            if (unsupportedEnd != m_bytes.size())
            {
                // 没有有效普通目录时，保留原来的 ZIP64、多卷或数量限制错误。
                end = unsupportedEnd;
                break;
            }
            *detail = "Invalid ZIP central directory";
            return exitFlag.load() ? BatchPrinterCanceled : BatchPrinterRenderFailed;
        }
    }
    const uint16_t commentBytes = PackageU16(m_bytes.data() + end + 20);
    if (end + 22u + commentBytes > m_bytes.size())
    {
        *detail = "Invalid ZIP end record";
        return BatchPrinterRenderFailed;
    }
    const unsigned char* directory = m_bytes.data() + end;
    if (PackageU16(directory + 4) != 0 || PackageU16(directory + 6) != 0 ||
        PackageU16(directory + 8) != PackageU16(directory + 10)) return BatchPrinterUnsupportedFormat;
    const uint32_t count = PackageU16(directory + 10);
    const uint32_t directoryBytes = PackageU32(directory + 12);
    const uint32_t directoryOffset = PackageU32(directory + 16);
    if (count == 65535 || directoryOffset == 0xffffffffu || directoryBytes == 0xffffffffu)
    {
        *detail = "ZIP64 Office packages are not supported";
        return BatchPrinterUnsupportedFormat;
    }
    if (count > 20000)
    {
        *detail = "Office package entry count exceeds 20000";
        return BatchPrinterLimitExceeded;
    }
    if (static_cast<uint64_t>(directoryOffset) + directoryBytes != end)
    {
        *detail = "Office ZIP directory offset or length is invalid";
        return BatchPrinterRenderFailed;
    }
    size_t position = directoryOffset;
    uint64_t totalBytes = 0;
    for (uint32_t index = 0; index < count; ++index)
    {
        if (exitFlag.load()) return BatchPrinterCanceled;
        if (position > end || end - position < 46) return BatchPrinterRenderFailed;
        const unsigned char* entry = m_bytes.data() + position;
        if (PackageU32(entry) != 0x02014b50) return BatchPrinterRenderFailed;
        const uint16_t flags = PackageU16(entry + 8);
        const uint16_t nameBytes = PackageU16(entry + 28);
        const size_t recordBytes = 46u + nameBytes + PackageU16(entry + 30) + PackageU16(entry + 32);
        if (recordBytes > end - position || nameBytes == 0) return BatchPrinterRenderFailed;
        if ((flags & 0x2041) != 0 || PackageU16(entry + 34) != 0) return BatchPrinterUnsupportedFormat;
        BatchPrinterPackageEntry record;
        record.method = PackageU16(entry + 10);
        record.crc = PackageU32(entry + 16);
        record.compressedBytes = PackageU32(entry + 20);
        record.bytes = PackageU32(entry + 24);
        record.offset = PackageU32(entry + 42);
        totalBytes += record.bytes;
        if (record.bytes > limit || totalBytes > static_cast<uint64_t>(limit) * 4)
        {
            *detail = "Office expanded package exceeds the configured byte limit";
            return BatchPrinterLimitExceeded;
        }
        if (record.offset >= directoryOffset || record.compressedBytes > directoryOffset - record.offset)
        {
            *detail = "Office ZIP entry points outside its data area";
            return BatchPrinterRenderFailed;
        }
        if (record.method != 0 && record.method != 8) return BatchPrinterUnsupportedFormat;
        const std::string name(reinterpret_cast<const char*>(entry + 46), nameBytes);
        if (name.find('\0') != std::string::npos || name[0] == '/' || name.find('\\') != std::string::npos ||
            name == ".." || name.find("../") != std::string::npos || name.find("/./") != std::string::npos ||
            !m_entries.insert(std::make_pair(name, record)).second) return BatchPrinterRenderFailed;
        position += recordBytes;
    }
    if (position != end) return BatchPrinterRenderFailed;
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterPackage::read(const std::string& name,
    const std::atomic<bool>& exitFlag, std::string* data) const
{
    if (data == nullptr) return BatchPrinterInvalidArgument;
    if (exitFlag.load()) return BatchPrinterCanceled;
    const auto found = m_entries.find(name);
    if (found == m_entries.end()) return BatchPrinterNotFound;
    const BatchPrinterPackageEntry& entry = found->second;
    if (entry.offset > m_bytes.size() || m_bytes.size() - entry.offset < 30) return BatchPrinterRenderFailed;
    const unsigned char* local = m_bytes.data() + entry.offset;
    const uint16_t nameBytes = PackageU16(local + 26);
    const uint64_t start = static_cast<uint64_t>(entry.offset) + 30 + nameBytes + PackageU16(local + 28);
    if (PackageU32(local) != 0x04034b50 || PackageU16(local + 8) != entry.method ||
        start > m_bytes.size() || entry.compressedBytes > m_bytes.size() - start ||
        nameBytes != name.size() || memcmp(local + 30, name.data(), nameBytes) != 0) return BatchPrinterRenderFailed;
    std::string copy(entry.bytes == 0 ? 1 : entry.bytes, '\0');
    if (entry.method == 8)
    {
        z_stream stream = {};
        stream.next_in = const_cast<Bytef*>(local + (start - entry.offset));
        stream.avail_in = entry.compressedBytes;
        if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) return BatchPrinterRenderFailed;
        unsigned char overflow = 0;
        uLong checksum = crc32(0, Z_NULL, 0);
        int status = Z_OK;
        while (status == Z_OK && !exitFlag.load())
        {
            const size_t offset = stream.total_out;
            const uInt remaining = static_cast<uInt>(entry.bytes - offset);
            stream.next_out = remaining ? reinterpret_cast<Bytef*>(&copy[offset]) : &overflow;
            stream.avail_out = remaining ? (std::min)(remaining, 65536u) : 1;
            status = inflate(&stream, Z_NO_FLUSH);
            if (stream.total_out > entry.bytes) { status = Z_DATA_ERROR; break; }
            if (stream.total_out > offset)
                checksum = crc32(checksum, reinterpret_cast<const Bytef*>(&copy[offset]),
                    static_cast<uInt>(stream.total_out - offset));
        }
        const bool valid = status == Z_STREAM_END && stream.total_out == entry.bytes &&
            stream.avail_in == 0 && checksum == entry.crc;
        inflateEnd(&stream);
        if (exitFlag.load()) return BatchPrinterCanceled;
        if (!valid) return BatchPrinterRenderFailed;
    }
    else
    {
        if (entry.bytes != entry.compressedBytes) return BatchPrinterRenderFailed;
        uint32_t crc = 0xffffffff;
        for (uint32_t index = 0; index < entry.bytes; ++index)
        {
            if ((index & 65535) == 0 && exitFlag.load()) return BatchPrinterCanceled;
            const unsigned char value = m_bytes[static_cast<size_t>(start) + index];
            copy[index] = static_cast<char>(value);
            crc ^= value;
            for (uint32_t bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320 : 0);
        }
        if ((crc ^ 0xffffffff) != entry.crc) return BatchPrinterRenderFailed;
    }
    copy.resize(entry.bytes);
    data->swap(copy);
    return BatchPrinterSuccess;
}

bool BatchPrinterPackage::contains(const std::string& name) const
{
    return m_entries.find(name) != m_entries.end();
}