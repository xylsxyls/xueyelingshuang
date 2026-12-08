#include "BatchPrinterFileSystem.h"
#include "CStringManager/CStringManagerAPI.h"
#include <algorithm>
#include <memory>
#if defined(_WIN32)
#include <windows.h>
#elif defined(__linux__) || defined(__APPLE__) || defined(__ANDROID__)
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#else
#error BatchPrinterFileSystem requires a supported platform adapter
#endif

BatchPrinterScanResult::BatchPrinterScanResult() :
m_examinedEntries(0),
m_result(BatchPrinterSuccess)
{

}

BatchPrinterScanDirectory::BatchPrinterScanDirectory(const std::string& path, uint32_t depth) :
m_path(path),
m_depth(depth)
{

}

BatchPrinterFileType BatchPrinterFileSystem::classify(const std::string& name, std::string* extension)
{
    if (extension == nullptr)
    {
        return BatchPrinterFileUnknown;
    }
    extension->clear();
    const size_t dot = name.find_last_of('.');
    if (dot == std::string::npos || dot + 1 == name.size())
    {
        return BatchPrinterFileUnknown;
    }
    *extension = name.substr(dot + 1);
    for (size_t index = 0; index < extension->size(); ++index)
    {
        char& value = (*extension)[index];
        if (value >= 'A' && value <= 'Z')
        {
            value = static_cast<char>(value - 'A' + 'a');
        }
    }
    if (*extension == "pdf")
    {
        return BatchPrinterFilePdf;
    }
    if (*extension == "doc" || *extension == "docx" || *extension == "docm" ||
        *extension == "dot" || *extension == "dotx" || *extension == "dotm" ||
        *extension == "wps" || *extension == "wpt" || *extension == "txt" ||
        *extension == "rtf" || *extension == "html" || *extension == "htm" ||
        *extension == "mht" || *extension == "mhtml" || *extension == "xml")
    {
        return BatchPrinterFileWord;
    }
    if (*extension == "xls" || *extension == "xlsx" || *extension == "xlsm" ||
        *extension == "xlt" || *extension == "xltx" || *extension == "xltm" ||
        *extension == "et" || *extension == "ett" || *extension == "csv" ||
        *extension == "xla" || *extension == "xlam" || *extension == "dbf" ||
        *extension == "prn" || *extension == "dif")
    {
        return BatchPrinterFileExcel;
    }
    if (*extension == "jpg" || *extension == "jpeg" || *extension == "png" ||
        *extension == "bmp" || *extension == "gif" || *extension == "tif" || *extension == "tiff")
    {
        return BatchPrinterFileImage;
    }
    return BatchPrinterFileUnknown;
}

#if !defined(_WIN32)
/** 规范化POSIX分隔符与单点段，保留双点以免跨符号链接改变目标
@param [in] path 已确认以斜杠开头的路径
@return 规范化绝对路径
*/
static std::string NormalizePosixPath(const std::string& path)
{
    std::vector<std::string> segments;
    size_t start = 1;
    while (start < path.size())
    {
        const size_t separator = path.find('/', start);
        const size_t end = separator == std::string::npos ? path.size() : separator;
        const std::string segment = path.substr(start, end - start);
        if (!segment.empty() && segment != ".")
        {
            segments.push_back(segment);
        }
        start = end + 1;
    }
    std::string normalized;
    for (size_t index = 0; index < segments.size(); ++index)
    {
        normalized += "/" + segments[index];
    }
    return normalized.empty() ? "/" : normalized;
}
#endif

BatchPrinterResult BatchPrinterFileSystem::readInfo(const std::string& path,
    BatchPrinterFileInfo* info, bool* directory, bool* link)
{
    if (info == nullptr || directory == nullptr || link == nullptr || path.empty() ||
        path.size() > 131072 || path.find('\0') != std::string::npos)
    {
        return BatchPrinterInvalidArgument;
    }
    BatchPrinterFileInfo copy;
    *directory = false;
    *link = false;
#if defined(_WIN32)
    std::wstring wide = CStringManager::Utf8ToUnicode(path);
    if (wide.empty() || CStringManager::UnicodeToUtf8(wide) != path || wide.size() >= 32767)
    {
        return BatchPrinterInvalidArgument;
    }
    std::replace(wide.begin(), wide.end(), L'/', L'\\');
    // 只接受绝对文件路径；设备命名空间不作为普通打印输入
    if (wide.compare(0, 4, L"\\\\.\\") == 0 || wide.compare(0, 4, L"\\\\?\\") == 0 ||
        !((wide.size() >= 3 && wide[1] == L':' && wide[2] == L'\\') ||
            (wide.size() >= 3 && wide[0] == L'\\' && wide[1] == L'\\')))
    {
        return BatchPrinterInvalidArgument;
    }
    const DWORD needed = GetFullPathNameW(wide.c_str(), 0, nullptr, nullptr);
    if (needed == 0 || needed > 32767)
    {
        return BatchPrinterInvalidArgument;
    }
    std::vector<wchar_t> buffer(needed);
    const DWORD written = GetFullPathNameW(wide.c_str(), needed, buffer.data(), nullptr);
    if (written == 0 || written >= needed)
    {
        return BatchPrinterInvalidArgument;
    }
    wide.assign(buffer.data(), written);
    WIN32_FILE_ATTRIBUTE_DATA attributes;
    if (!GetFileAttributesExW(wide.c_str(), GetFileExInfoStandard, &attributes))
    {
        const DWORD error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ?
            BatchPrinterNotFound : BatchPrinterAccessDenied;
    }
    *directory = (attributes.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    *link = (attributes.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
    copy.m_path = CStringManager::UnicodeToUtf8(wide);
    const int keySize = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE,
        wide.c_str(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr, 0);
    if (keySize <= 0)
    {
        return BatchPrinterInternalError;
    }
    std::wstring key(static_cast<size_t>(keySize), L'\0');
    if (LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, wide.c_str(),
        static_cast<int>(wide.size()), &key[0], keySize, nullptr, nullptr, 0) != keySize)
    {
        return BatchPrinterInternalError;
    }
    copy.m_pathKey = CStringManager::UnicodeToUtf8(key);
    copy.m_sizeBytes = (static_cast<uint64_t>(attributes.nFileSizeHigh) << 32) | attributes.nFileSizeLow;
    const uint64_t fileTime = (static_cast<uint64_t>(attributes.ftLastWriteTime.dwHighDateTime) << 32) |
        attributes.ftLastWriteTime.dwLowDateTime;
    // FILETIME为1601起的100ns，转换为Unix epoch毫秒
    copy.m_modifiedTimeMs = static_cast<int64_t>(fileTime / 10000) - 11644473600000LL;
#elif defined(__linux__) || defined(__APPLE__) || defined(__ANDROID__)
    if (path[0] != '/')
    {
        return BatchPrinterInvalidArgument;
    }
    copy.m_path = NormalizePosixPath(path);
    copy.m_pathKey = copy.m_path;
    struct stat attributes;
    if (lstat(copy.m_path.c_str(), &attributes) != 0)
    {
        return errno == ENOENT || errno == ENOTDIR ? BatchPrinterNotFound : BatchPrinterAccessDenied;
    }
    *link = S_ISLNK(attributes.st_mode) != 0;
    if (*link && stat(copy.m_path.c_str(), &attributes) != 0)
    {
        return errno == ENOENT || errno == ENOTDIR ? BatchPrinterNotFound : BatchPrinterAccessDenied;
    }
    *directory = S_ISDIR(attributes.st_mode) != 0;
    if (!*directory && !S_ISREG(attributes.st_mode))
    {
        return BatchPrinterUnsupportedFormat;
    }
    copy.m_sizeBytes = attributes.st_size < 0 ? 0 : static_cast<uint64_t>(attributes.st_size);
    copy.m_modifiedTimeMs = static_cast<int64_t>(attributes.st_mtime) * 1000;
#endif
#if defined(_WIN32)
    const size_t separator = copy.m_path.find_last_of("/\\");
#else
    const size_t separator = copy.m_path.find_last_of('/');
#endif
    copy.m_name = copy.m_path.substr(separator == std::string::npos ? 0 : separator + 1);
    copy.m_type = classify(copy.m_name, &copy.m_extension);
    *info = copy;
    return *directory || copy.m_type != BatchPrinterFileUnknown ?
        BatchPrinterSuccess : BatchPrinterUnsupportedFormat;
}

BatchPrinterResult BatchPrinterFileSystem::inspectFile(const std::string& path, BatchPrinterFileInfo* info)
{
    bool directory = false;
    bool link = false;
    const BatchPrinterResult result = readInfo(path, info, &directory, &link);
    if (result != BatchPrinterSuccess)
    {
        return result;
    }
    return directory ? BatchPrinterDirectoryNotAllowed : BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterFileSystem::collectFiles(const std::vector<std::string>& paths,
    const BatchPrinterCoreConfig& config, const std::atomic<bool>& exitFlag, BatchPrinterScanResult* result)
{
    if (result == nullptr || !config.isValid())
    {
        return BatchPrinterInvalidArgument;
    }
    BatchPrinterScanResult copy;
    if (paths.size() > config.m_maxFiles)
    {
        copy.m_result = BatchPrinterLimitExceeded;
    }
    else
    {
        for (size_t index = 0; index < paths.size(); ++index)
        {
            if (exitFlag.load())
            {
                copy.m_result = BatchPrinterCanceled;
                break;
            }
            ++copy.m_examinedEntries;
            BatchPrinterFileInfo info;
            const BatchPrinterResult inspected = inspectFile(paths[index], &info);
            if (inspected == BatchPrinterSuccess)
            {
                copy.m_files.push_back(info);
            }
            else
            {
                BatchPrinterImportItem rejected;
                rejected.m_path = paths[index];
                rejected.m_result = inspected;
                copy.m_rejected.push_back(rejected);
            }
        }
    }
    if (exitFlag.load())
    {
        copy.m_result = BatchPrinterCanceled;
    }
    *result = copy;
    return copy.m_result;
}

#if defined(_WIN32)
/** 释放Windows目录枚举句柄，供局部唯一所有者使用
@param [in] handle 有效枚举句柄
@return 无
*/
static void CloseDirectorySearch(void* handle)
{
    FindClose(handle);
}
#endif

BatchPrinterResult BatchPrinterFileSystem::listNames(const std::string& path, uint32_t limit,
    const std::atomic<bool>& exitFlag, std::vector<std::string>* names)
{
    names->clear();
    if (exitFlag.load())
    {
        return BatchPrinterCanceled;
    }
#if defined(_WIN32)
    std::wstring pattern = CStringManager::Utf8ToUnicode(path);
    if (pattern.empty())
    {
        return BatchPrinterInvalidArgument;
    }
    if (pattern[pattern.size() - 1] != L'\\')
    {
        pattern += L'\\';
    }
    pattern += L'*';
    WIN32_FIND_DATAW data;
    HANDLE raw = FindFirstFileW(pattern.c_str(), &data);
    if (raw == INVALID_HANDLE_VALUE)
    {
        return GetLastError() == ERROR_FILE_NOT_FOUND ? BatchPrinterSuccess : BatchPrinterAccessDenied;
    }
    std::unique_ptr<void, void(*)(void*)> search(raw, &CloseDirectorySearch);
    do
    {
        if (exitFlag.load())
        {
            return BatchPrinterCanceled;
        }
        const std::wstring name(data.cFileName);
        if (name == L"." || name == L"..")
        {
            continue;
        }
        if (names->size() >= limit)
        {
            return BatchPrinterLimitExceeded;
        }
        const std::string utf8 = CStringManager::UnicodeToUtf8(name);
        if (utf8.empty())
        {
            return BatchPrinterInvalidArgument;
        }
        names->push_back(utf8);
    } while (FindNextFileW(search.get(), &data));
    if (GetLastError() != ERROR_NO_MORE_FILES)
    {
        return BatchPrinterAccessDenied;
    }
#elif defined(__linux__) || defined(__APPLE__) || defined(__ANDROID__)
    std::unique_ptr<DIR, int(*)(DIR*)> directory(opendir(path.c_str()), &closedir);
    if (!directory)
    {
        return BatchPrinterAccessDenied;
    }
    while (true)
    {
        if (exitFlag.load())
        {
            return BatchPrinterCanceled;
        }
        errno = 0;
        const struct dirent* entry = readdir(directory.get());
        if (entry == nullptr)
        {
            return errno == 0 ? BatchPrinterSuccess : BatchPrinterAccessDenied;
        }
        const std::string name(entry->d_name);
        if (name == "." || name == "..")
        {
            continue;
        }
        if (names->size() >= limit)
        {
            return BatchPrinterLimitExceeded;
        }
        names->push_back(name);
    }
#endif
    return BatchPrinterSuccess;
}

BatchPrinterResult BatchPrinterFileSystem::scanDirectory(const std::string& directory, bool recursive,
    const BatchPrinterCoreConfig& config, const std::atomic<bool>& exitFlag, BatchPrinterScanResult* result)
{
    if (result == nullptr || !config.isValid())
    {
        return BatchPrinterInvalidArgument;
    }
    BatchPrinterScanResult copy;
    if (exitFlag.load())
    {
        copy.m_result = BatchPrinterCanceled;
        *result = copy;
        return copy.m_result;
    }
    BatchPrinterFileInfo root;
    bool isDirectory = false;
    bool isLink = false;
    copy.m_result = readInfo(directory, &root, &isDirectory, &isLink);
    if (copy.m_result != BatchPrinterSuccess || !isDirectory)
    {
        if (copy.m_result == BatchPrinterSuccess)
        {
            copy.m_result = BatchPrinterInvalidArgument;
        }
        *result = copy;
        return copy.m_result;
    }
    std::vector<BatchPrinterScanDirectory> pending;
    pending.push_back(BatchPrinterScanDirectory(root.m_path, 0));
    while (!pending.empty() && copy.m_result == BatchPrinterSuccess)
    {
        if (exitFlag.load())
        {
            copy.m_result = BatchPrinterCanceled;
            break;
        }
        const BatchPrinterScanDirectory current = pending.back();
        pending.pop_back();
        std::vector<std::string> names;
        const BatchPrinterResult listed = listNames(current.m_path,
            config.m_maxScanEntries - copy.m_examinedEntries, exitFlag, &names);
        if (listed == BatchPrinterCanceled)
        {
            copy.m_result = listed;
            break;
        }
        if (listed != BatchPrinterSuccess)
        {
            BatchPrinterImportItem rejected;
            rejected.m_path = current.m_path;
            rejected.m_result = listed;
            copy.m_rejected.push_back(rejected);
            if (listed == BatchPrinterLimitExceeded || current.m_depth == 0)
            {
                copy.m_result = listed;
            }
        }
        std::sort(names.begin(), names.end());
        for (size_t index = 0; index < names.size(); ++index)
        {
            if (exitFlag.load())
            {
                copy.m_result = BatchPrinterCanceled;
                break;
            }
            ++copy.m_examinedEntries;
            const std::string path = current.m_path + "/" + names[index];
            BatchPrinterFileInfo info;
            const BatchPrinterResult inspected = readInfo(path, &info, &isDirectory, &isLink);
            BatchPrinterResult rejection = inspected;
            if (inspected == BatchPrinterSuccess && isDirectory)
            {
                if (!recursive || isLink)
                {
                    continue;
                }
                if (current.m_depth >= config.m_maxDirectoryDepth)
                {
                    rejection = BatchPrinterLimitExceeded;
                }
                else
                {
                    pending.push_back(BatchPrinterScanDirectory(info.m_path, current.m_depth + 1));
                    continue;
                }
            }
            else if (inspected == BatchPrinterSuccess)
            {
                if (copy.m_files.size() >= config.m_maxFiles)
                {
                    copy.m_result = BatchPrinterLimitExceeded;
                    break;
                }
                copy.m_files.push_back(info);
                continue;
            }
            BatchPrinterImportItem rejected;
            rejected.m_path = path;
            rejected.m_result = rejection;
            copy.m_rejected.push_back(rejected);
        }
    }
    if (exitFlag.load())
    {
        copy.m_result = BatchPrinterCanceled;
    }
    *result = copy;
    return copy.m_result;
}