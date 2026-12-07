#include "NetSenderGatewaySnapshot.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <algorithm>
#include <cstring>
#include <memory>
#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <fcntl.h>
#endif

NetSenderGatewaySnapshot::NetSenderGatewaySnapshot() : m_firstPublish(true)
{

}

NetSenderGatewaySnapshot::~NetSenderGatewaySnapshot()
{
    close();
}

bool NetSenderGatewaySnapshot::open(const std::string& directory, bool create)
try
{
    if (!m_state.empty() || directory.empty() || directory.find('\0') != std::string::npos)
    {
        return false;
    }
    const std::string absolute = CSystem::canonicalPathUtf8(directory, false, true);
    if (absolute.empty())
    {
        return false;
    }
    m_firstPublish = true;
    m_directory = absolute;
    if (!CSystem::openSharedAtomicFile(CSystem::joinPath(m_directory, "coordinator.bin"), 2, m_state, create))
    {
        m_directory.clear();
        return false;
    }
    return true;
}
catch (...)
{
    close();
    return false;
}

bool NetSenderGatewaySnapshot::close()
{
    const bool result = CSystem::closeSharedAtomicFile(m_state);
    if (m_state.empty())
    {
        m_directory.clear();
    }
    return result;
}

std::string NetSenderGatewaySnapshot::path(uint64_t token) const
{
    return CSystem::joinPath(m_directory, "snapshot-" + std::to_string(token) + ".bin");
}

void NetSenderGatewaySnapshot::reclaim(uint64_t committed) const
try
{
    // 只认本层规范十进制文件名。更小的代次已不可能再通过head CAS。
    const auto retire = [&](const std::string& name) {
        if (name.size() < 14 || name.size() > 33 || name.compare(0, 9, "snapshot-") != 0 ||
            name[9] < '1' || name[9] > '9' || name.compare(name.size() - 4, 4, ".bin") != 0) { return; }
        uint64_t token = 0;
        if (CStringManager::parseUnsigned64(name.substr(9, name.size() - 13), token) && token < committed)
        {
            CSystem::deleteFile(CStringManager::Utf8ToUnicode(path(token)));
        }
    };
#ifdef _WIN32
    std::wstring pattern = CStringManager::Utf8ToUnicode(CSystem::joinPath(m_directory, "snapshot-*.bin"));
    std::replace(pattern.begin(), pattern.end(), L'/', L'\\');
    if (pattern.compare(0, 4, L"\\\\?\\") != 0)
    {
        pattern = pattern.compare(0, 2, L"\\\\") == 0 ? L"\\\\?\\UNC\\" + pattern.substr(2) : L"\\\\?\\" + pattern;
    }
    WIN32_FIND_DATAW entry = {};
    HANDLE search = FindFirstFileW(pattern.c_str(), &entry);
    if (search == INVALID_HANDLE_VALUE) { return; }
    const std::unique_ptr<void, decltype(&FindClose)> owner(search, &FindClose);
    do
    {
        if ((entry.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == 0)
        {
            retire(CStringManager::UnicodeToUtf8(entry.cFileName));
        }
    } while (FindNextFileW(search, &entry));
#else
    std::unique_ptr<DIR, int(*)(DIR*)> directory(opendir(m_directory.c_str()), closedir);
    if (!directory) { return; }
    while (dirent* entry = readdir(directory.get()))
    {
        if (entry->d_type == DT_REG) { retire(entry->d_name); }
        else if (entry->d_type == DT_UNKNOWN)
        {
            struct stat info = {};
            if (fstatat(dirfd(directory.get()), entry->d_name, &info, AT_SYMLINK_NOFOLLOW) == 0 && S_ISREG(info.st_mode))
            {
                retire(entry->d_name);
            }
        }
    }
#endif
}
catch (...)
{
    // 回收属于已提交状态的维护，资源不足不能把业务提交报告为失败。
}

void NetSenderGatewaySnapshot::writeNumber(uint8_t* bytes, uint64_t value)
{
    for (uint32_t index = 0; index < 8; ++index)
    {
        bytes[index] = static_cast<uint8_t>(value >> ((7 - index) * 8));
    }
}

uint64_t NetSenderGatewaySnapshot::readNumber(const uint8_t* bytes)
{
    uint64_t value = 0;
    for (uint32_t index = 0; index < 8; ++index)
    {
        value = (value << 8) | bytes[index];
    }
    return value;
}

bool NetSenderGatewaySnapshot::readFile(uint64_t token, std::vector<uint8_t>& bytes) const
{
    intptr_t file = CSystem::openSnapshotReadHandle(path(token).c_str());
    if (file == -1)
    {
        return false;
    }
    /** 所有早退只关闭本次实际打开的句柄
    @param [in] unused 非空作用域占位，不解引用
    */
    const auto closeFile = [&file](void* unused) {
        (void)unused;
        CSystem::closeFileHandle(&file);
    };
    const std::unique_ptr<void, decltype(closeFile)> owner(&file, closeFile);
    uint64_t size = 0;
    uint8_t header[24] = {};
    uint32_t received = 0;
    if (!CSystem::fileHandleSize(file, &size) || size < sizeof(header) ||
        !CSystem::readFileHandle(file, 0, header, sizeof(header), &received) || received != sizeof(header) ||
        std::memcmp(header, "NGS1\0\0\0\0", 8) != 0 || readNumber(header + 8) != token)
    {
        return false;
    }
    const uint64_t length = readNumber(header + 16);
    if (length > UINT32_MAX || length != size - sizeof(header))
    {
        return false;
    }
    std::vector<uint8_t> result(static_cast<size_t>(length));
    for (uint64_t offset = 0; offset < length;)
    {
        const uint32_t count = static_cast<uint32_t>((std::min)(length - offset, UINT64_C(16777216)));
        if (!CSystem::readFileHandle(file, sizeof(header) + offset, result.data() + static_cast<size_t>(offset),
            count, &received) || received != count)
        {
            return false;
        }
        offset += count;
    }
    if (!CSystem::closeFileHandle(&file))
    {
        return false;
    }
    bytes.swap(result);
    return true;
}

bool NetSenderGatewaySnapshot::head(uint64_t& head) const
{
    return CSystem::readSharedAtomicFile(m_state, 1, head);
}

bool NetSenderGatewaySnapshot::read(uint64_t& head, std::vector<uint8_t>& bytes) const
{
    for (;;)
    {
        const int32_t result = readOnce(head, bytes);
        if (result != 0)
        {
            return result == 1;
        }
        CSystem::Sleep(1);
    }
}

int32_t NetSenderGatewaySnapshot::readOnce(uint64_t& head, std::vector<uint8_t>& bytes) const
try
{
    uint64_t current = 0;
    if (!CSystem::readSharedAtomicFile(m_state, 1, current))
    {
        return -1;
    }
    std::vector<uint8_t> result;
    const bool complete = current == 0 || readFile(current, result);
    uint64_t latest = 0;
    if (!CSystem::readSharedAtomicFile(m_state, 1, latest))
    {
        return -1;
    }
    if (latest != current)
    {
        return 0;
    }
    if (!complete)
    {
        return -1;
    }
    head = current;
    bytes.swap(result);
    return 1;
}
catch (...)
{
    return -1;
}

int32_t NetSenderGatewaySnapshot::allocate(uint64_t& token)
{
    uint64_t allocated = 0;
    if (!CSystem::readSharedAtomicFile(m_state, 0, allocated) || allocated == UINT64_MAX)
    {
        return -1;
    }
    const uint64_t next = allocated + 1;
    const int32_t result = CSystem::compareExchangeSharedAtomicFile(m_state, 0, allocated, next);
    if (result == 1)
    {
        token = next;
    }
    return result;
}

int32_t NetSenderGatewaySnapshot::publish(uint64_t expectedHead, const std::vector<uint8_t>& bytes,
    uint64_t& publishedHead)
try
{
    if (bytes.size() > UINT32_MAX)
    {
        return -1;
    }
    uint64_t current = 0;
    if (!CSystem::readSharedAtomicFile(m_state, 1, current))
    {
        return -1;
    }
    if (current != expectedHead)
    {
        return 0;
    }
    uint64_t token = 0;
    // 必须先取expectedHead再分配本次新token；CAS冲突的候选永远不复用。
    const int32_t allocated = allocate(token);
    if (allocated != 1)
    {
        return allocated;
    }
    if (token <= expectedHead)
    {
        return -1;
    }
    const std::string candidate = path(token);
    uint32_t error = 0;
    intptr_t file = CSystem::openFileHandle(candidate.c_str(), 2, &error);
    if (file == -1)
    {
#ifdef _WIN32
        // 重启可能还原已分配序号，排他创建遇到遗留候选时重新分配，避免覆盖其正文。
        if (error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS) { return 0; }
#endif
        return -1;
    }
    bool committed = false;
    /** 未发布候选只由其创建者清理，已发布文件不能在异常路径被删除
    @param [in] unused 非空作用域占位，不解引用
    */
    const auto cleanup = [&file, &candidate, &committed](void* unused) {
        (void)unused;
        CSystem::closeFileHandle(&file);
        if (!committed)
        {
            try
            {
                CSystem::deleteFile(CStringManager::Utf8ToUnicode(candidate));
            }
            catch (...)
            {
                // 文件系统清理失败时可能残留草稿，不允许异常越过作用域析构。
            }
        }
    };
    const std::unique_ptr<void, decltype(cleanup)> owner(&file, cleanup);
    uint8_t header[24] = {'N', 'G', 'S', '1', 0, 0, 0, 0};
    writeNumber(header + 8, token);
    writeNumber(header + 16, bytes.size());
    if (!CSystem::writeFileHandle(file, 0, header, sizeof(header)))
    {
        return -1;
    }
    for (uint64_t offset = 0; offset < bytes.size();)
    {
        const uint32_t count = static_cast<uint32_t>((std::min)(static_cast<uint64_t>(bytes.size()) - offset,
            UINT64_C(16777216)));
        if (!CSystem::writeFileHandle(file, sizeof(header) + offset, bytes.data() + static_cast<size_t>(offset), count))
        {
            return -1;
        }
        offset += count;
    }
#ifdef _WIN32
    // head 可能随系统回写，必须在 CAS 前保证新正文已交给持久存储。
    if (!CSystem::flushFileHandle(file)) { return -1; }
#endif
    if (!CSystem::closeFileHandle(&file))
    {
        return -1;
    }
    uint64_t compare = expectedHead;
    const int32_t result = CSystem::compareExchangeSharedAtomicFile(m_state, 1, compare, token);
    if (result != 1)
    {
        return result;
    }
    committed = true;
    publishedHead = token;
#ifdef _WIN32
    // CAS 已对读者生效。若 head 尚未成功刷盘，保留旧正文，后续成功提交再回收。
    if (!CSystem::flushSharedAtomicFile(m_state))
    {
        m_firstPublish = true;
        return 1;
    }
#endif
    if (m_firstPublish || (expectedHead >> 8) != (token >> 8))
    {
        m_firstPublish = false;
        if (token > 1) { reclaim(token); }
    }
    // 快照读者允许删除旧目录项；最后一个打开的读句柄关闭时系统回收文件。
    if (expectedHead != 0)
    {
        try
        {
            CSystem::deleteFile(CStringManager::Utf8ToUnicode(path(expectedHead)));
        }
        catch (...)
        {
            // 已提交；文件系统错误不能导致重复提交同一业务动作。
        }
    }
    return 1;
}
catch (...)
{
    return -1;
}