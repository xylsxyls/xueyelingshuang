#include "BatchPrinterCompoundFile.h"
#include "CStringManager/CStringManagerAPI.h"
#include <stdio.h>
#include <memory>
#include <string.h>
#include <algorithm>

static uint16_t CfbU16(const unsigned char* value)
{
    return static_cast<uint16_t>(value[0] | (static_cast<uint16_t>(value[1]) << 8));
}

static uint32_t CfbU32(const unsigned char* value)
{
    return static_cast<uint32_t>(CfbU16(value)) | (static_cast<uint32_t>(CfbU16(value + 2)) << 16);
}

static uint64_t CfbU64(const unsigned char* value)
{
    return static_cast<uint64_t>(CfbU32(value)) | (static_cast<uint64_t>(CfbU32(value + 4)) << 32);
}

static bool CfbValidSector(uint32_t sector, size_t bytes, uint32_t sectorSize)
{
    return sector < 0xfffffffa && static_cast<uint64_t>(sector + 1) * sectorSize + sectorSize <= bytes;
}

BatchPrinterResult BatchPrinterCompoundFile::open(const std::string& path, uint32_t maxBytes,
    const std::atomic<bool>& exitFlag, std::string* detail)
{
    if (detail == nullptr || path.empty() || maxBytes < 512) return BatchPrinterInvalidArgument;
    m_bytes.clear(); m_fat.clear(); m_miniFat.clear(); m_miniStream.clear(); m_streams.clear();
#if defined(_WIN32)
    FILE* raw = _wfopen(CStringManager::Utf8ToUnicode(path).c_str(), L"rb");
#else
    FILE* raw = fopen(path.c_str(), "rb");
#endif
    if (raw == nullptr) return BatchPrinterAccessDenied;
    std::unique_ptr<FILE, int(*)(FILE*)> file(raw, &fclose);
    if (fseek(raw, 0, SEEK_END) != 0) return BatchPrinterAccessDenied;
    const long length = ftell(raw);
    if (length < 512 || static_cast<uint64_t>(length) > maxBytes || fseek(raw, 0, SEEK_SET) != 0) return BatchPrinterRenderFailed;
    if (exitFlag.load()) return BatchPrinterCanceled;
    m_bytes.resize(static_cast<size_t>(length));
    if (fread(m_bytes.data(), 1, m_bytes.size(), raw) != m_bytes.size()) return BatchPrinterAccessDenied;
    if (memcmp(m_bytes.data(), "\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1", 8) != 0) return BatchPrinterUnsupportedFormat;
    const uint16_t major = CfbU16(m_bytes.data() + 26);
    const uint16_t sectorShift = CfbU16(m_bytes.data() + 30);
    const uint16_t miniShift = CfbU16(m_bytes.data() + 32);
    if ((major != 3 && major != 4) || (sectorShift != 9 && sectorShift != 12) || miniShift != 6 ||
        CfbU16(m_bytes.data() + 28) != 0xfffe || CfbU32(m_bytes.data() + 40) != 0 ||
        CfbU32(m_bytes.data() + 44) > 1024 || CfbU32(m_bytes.data() + 64) > 1024 || CfbU32(m_bytes.data() + 72) > 109)
        return BatchPrinterUnsupportedFormat;
    m_sectorSize = 1u << sectorShift;
    m_miniSectorSize = 1u << miniShift;
    const uint32_t sectorCount = static_cast<uint32_t>((m_bytes.size() - 512) / m_sectorSize);
    if (sectorCount == 0 || sectorCount > 0x100000) { *detail = "CFB invalid sector count"; return BatchPrinterLimitExceeded; }
    std::vector<uint32_t> fatSectors;
    for (uint32_t index = 0; index < 109; ++index)
    {
        const uint32_t value = CfbU32(m_bytes.data() + 76 + index * 4);
        if (value < 0xfffffffa) fatSectors.push_back(value);
    }
    uint32_t difatSector = CfbU32(m_bytes.data() + 68);
    for (uint32_t index = 0; index < CfbU32(m_bytes.data() + 72); ++index)
    {
        if (!CfbValidSector(difatSector, m_bytes.size(), m_sectorSize)) { *detail = "CFB DIFAT sector is outside file"; return BatchPrinterRenderFailed; }
        const unsigned char* sector = m_bytes.data() + (static_cast<size_t>(difatSector) + 1) * m_sectorSize;
        const uint32_t entries = m_sectorSize / 4 - 1;
        for (uint32_t entry = 0; entry < entries; ++entry)
        {
            const uint32_t value = CfbU32(sector + entry * 4);
            if (value < 0xfffffffa) fatSectors.push_back(value);
        }
        difatSector = CfbU32(sector + entries * 4);
    }
    if (fatSectors.empty() || fatSectors.size() > 1024) { *detail = "CFB FAT list is empty"; return BatchPrinterRenderFailed; }
    for (size_t sectorIndex = 0; sectorIndex < fatSectors.size(); ++sectorIndex)
    {
        if (exitFlag.load()) return BatchPrinterCanceled;
        if (!CfbValidSector(fatSectors[sectorIndex], m_bytes.size(), m_sectorSize)) { *detail = "CFB FAT sector is outside file"; return BatchPrinterRenderFailed; }
        const unsigned char* sector = m_bytes.data() + (static_cast<size_t>(fatSectors[sectorIndex]) + 1) * m_sectorSize;
        for (uint32_t index = 0; index < m_sectorSize / 4; ++index) m_fat.push_back(CfbU32(sector + index * 4));
    }
    if (m_fat.size() < sectorCount) { *detail = "CFB FAT does not cover file"; return BatchPrinterRenderFailed; }
    const uint32_t directorySector = CfbU32(m_bytes.data() + 48);
    std::string directory;
    BatchPrinterResult result = readNormal(directorySector, static_cast<uint64_t>(sectorCount) * m_sectorSize, &directory);
    if (result != BatchPrinterSuccess) { *detail = "CFB directory chain is invalid"; return result; }
    if (directory.size() < 128 || directory.size() % 128 != 0) { *detail = "CFB directory size is invalid"; return BatchPrinterRenderFailed; }
    const uint32_t miniCutoff = CfbU32(m_bytes.data() + 56);
    const uint32_t miniCount = CfbU32(m_bytes.data() + 64);
    const uint32_t rootStart = CfbU32(reinterpret_cast<const unsigned char*>(directory.data()) + 116);
    const uint64_t rootSize = CfbU64(reinterpret_cast<const unsigned char*>(directory.data()) + 120);
    if (rootSize > maxBytes) { *detail = "CFB mini stream exceeds limit"; return BatchPrinterLimitExceeded; }
    std::string rootBuffer;
    result = rootSize == 0 ? BatchPrinterSuccess : readNormal(rootStart, rootSize, &rootBuffer);
    if (result != BatchPrinterSuccess && rootSize != 0) { *detail = "CFB mini stream chain is invalid"; return result; }
    m_miniStream.assign(rootBuffer.begin(), rootBuffer.end());
    const uint32_t miniFatStart = CfbU32(m_bytes.data() + 60);
    std::string miniFatBytes;
    if (miniCount != 0)
    {
        result = readNormal(miniFatStart, static_cast<uint64_t>(miniCount) * m_sectorSize, &miniFatBytes);
        if (result != BatchPrinterSuccess) { *detail = "CFB MiniFAT chain is invalid"; return result; }
        for (size_t index = 0; index + 4 <= miniFatBytes.size(); index += 4) m_miniFat.push_back(CfbU32(reinterpret_cast<const unsigned char*>(miniFatBytes.data()) + index));
    }
    for (size_t index = 0; index < directory.size() / 128; ++index)
    {
        const unsigned char* entry = reinterpret_cast<const unsigned char*>(directory.data()) + index * 128;
        const uint16_t nameBytes = CfbU16(entry + 64);
        const uint8_t type = entry[66];
        if (type != 2 || nameBytes < 2 || nameBytes > 64 || (nameBytes & 1) != 0) continue;
        std::string name;
        for (uint16_t position = 0; position + 1 < nameBytes; position += 2)
        {
            const uint16_t value = CfbU16(entry + position);
            if (value == 0) break;
            if (value > 0x7f) { name.clear(); break; }
            name.push_back(static_cast<char>(value));
        }
        if (name.empty()) continue;
        Stream stream;
        stream.start = CfbU32(entry + 116);
        stream.size = CfbU64(entry + 120);
        stream.mini = stream.size < miniCutoff;
        m_streams[name] = stream;
    }
    if (!m_streams.empty()) return BatchPrinterSuccess;
    *detail = "CFB directory contains no readable streams";
    return BatchPrinterRenderFailed;
}

BatchPrinterResult BatchPrinterCompoundFile::readNormal(uint32_t start, uint64_t size, std::string* data) const
{
    if (data == nullptr || size > m_bytes.size() || size > 0x40000000) return BatchPrinterLimitExceeded;
    data->assign(static_cast<size_t>(size), '\0');
    uint32_t sector = start;
    size_t copied = 0;
    std::vector<uint32_t> seen;
    while (copied < size)
    {
        if (!CfbValidSector(sector, m_bytes.size(), m_sectorSize) || sector >= m_fat.size() ||
            std::find(seen.begin(), seen.end(), sector) != seen.end()) return BatchPrinterRenderFailed;
        seen.push_back(sector);
        const size_t count = (std::min)(static_cast<size_t>(m_sectorSize), static_cast<size_t>(size - copied));
        memcpy(&(*data)[copied], m_bytes.data() + (static_cast<size_t>(sector) + 1) * m_sectorSize, count);
        copied += count;
        if (copied < size)
        {
            if (m_fat[sector] >= 0xfffffffc)
            {
                data->resize(copied);
                return BatchPrinterSuccess;
            }
            sector = m_fat[sector];
        }
    }
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterCompoundFile::readMini(uint32_t start, uint64_t size, std::string* data) const
{
    if (data == nullptr || size > m_miniStream.size() || size > 0x40000000) return BatchPrinterLimitExceeded;
    data->assign(static_cast<size_t>(size), '\0');
    uint32_t sector = start;
    size_t copied = 0;
    std::vector<uint32_t> seen;
    while (copied < size)
    {
        if (sector >= m_miniFat.size() || static_cast<uint64_t>(sector + 1) * m_miniSectorSize > m_miniStream.size() ||
            std::find(seen.begin(), seen.end(), sector) != seen.end()) return BatchPrinterRenderFailed;
        seen.push_back(sector);
        const size_t count = (std::min)(static_cast<size_t>(m_miniSectorSize), static_cast<size_t>(size - copied));
        memcpy(&(*data)[copied], m_miniStream.data() + static_cast<size_t>(sector) * m_miniSectorSize, count);
        copied += count;
        if (copied < size) sector = m_miniFat[sector];
    }
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterCompoundFile::read(const std::string& name, const std::atomic<bool>& exitFlag, std::string* data) const
{
    if (data == nullptr) return BatchPrinterInvalidArgument;
    if (exitFlag.load()) return BatchPrinterCanceled;
    const auto found = m_streams.find(name);
    if (found == m_streams.end()) return BatchPrinterNotFound;
    return found->second.mini ? readMini(found->second.start, found->second.size, data) : readNormal(found->second.start, found->second.size, data);
}

bool BatchPrinterCompoundFile::contains(const std::string& name) const
{
    return m_streams.find(name) != m_streams.end();
}
