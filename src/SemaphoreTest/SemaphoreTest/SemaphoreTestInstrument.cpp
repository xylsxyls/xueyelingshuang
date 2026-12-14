#include "SemaphoreTestInstrument.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <stdexcept>
#include <vector>
#include <utility>
#ifdef _WIN32
#include <Windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#endif

int32_t SemaphoreTestInstrument::run(const std::string& sourceDirectory, const std::string& outputDirectory)
{
    if (!distinctDirectories(sourceDirectory, outputDirectory))
    {
        std::fprintf(stderr, "Instrumentation needs distinct existing source and output directories\n");
        return 1;
    }
    const char* files[] = {"Semaphore.cpp", "SemaphoreWake.cpp", "SemaphoreEventPool.cpp", "SemaphoreCount.cpp",
        "SemaphoreRetry.cpp", "SemaphoreProcessMemory.cpp"};
    const size_t fileCount = sizeof(files) / sizeof(files[0]);
    std::string generated[fileCount];
    for (size_t i = 0; i < fileCount; ++i)
    {
        std::string source;
        if (!read(sourceDirectory + "/" + files[i], source) || !instrument(files[i], source, generated[i], true))
        {
            std::fprintf(stderr, "Cannot instrument %s\n", files[i]);
            return 1;
        }
        generated[i].insert(0, "#include \"SemaphoreTestHooks.h\"\n");
    }
    // 所有输入先验证；构建目标每次执行本工具，失败不会继续编译上次副本
    for (size_t i = 0; i < fileCount; ++i)
    {
        if (!write(outputDirectory + "/" + files[i], generated[i]))
        {
            std::fprintf(stderr, "Cannot write instrumented %s\n", files[i]);
            return 1;
        }
    }
    std::printf("Generated %u instrumented sources from current production files\n", static_cast<unsigned>(fileCount));
    return 0;
}

int32_t SemaphoreTestInstrument::check(const std::string& sourceDirectory)
{
    if (distinctDirectories(sourceDirectory, sourceDirectory + "/."))
    {
        std::fprintf(stderr, "Directory alias accepted for instrumentation output\n");
        return 1;
    }
    size_t count = 0;
    const SemaphoreTestInjection* entries = rules(count);
    std::map<std::string, std::string> originals;
    for (size_t i = 0; i < count; ++i)
    {
        // 每个源文件只读一次，并整体验证一次全部正常规则。各负例始终使用原始快照。
        const std::string file = entries[i].file;
        std::string result;
        if (originals.find(file) == originals.end())
        {
            std::string& original = originals[file];
            if (!read(sourceDirectory + "/" + file, original) || !instrument(entries[i].file, original, result, true))
            {
                return 1;
            }
        }
        const std::string& source = originals.at(file);
        const size_t position = source.find(entries[i].context);
        std::string missing = source;
        missing.replace(position, std::strlen(entries[i].context), "changed production context\n");
        if (instrument(entries[i].file, missing, result, false) ||
            instrument(entries[i].file, source + entries[i].context, result, false))
        {
            std::fprintf(stderr, "Stale or ambiguous rule was accepted: %u\n", static_cast<unsigned>(i));
            return 1;
        }
    }
    std::printf("Checked %u rules: normal, missing and duplicate contexts\n", static_cast<unsigned>(count));
    return 0;
}

bool SemaphoreTestInstrument::read(const std::string& path, std::string& text)
{
    std::ifstream input(path.c_str(), std::ios::binary);
    if (!input)
    {
        return false;
    }
    std::string bytes;
    char buffer[4096];
    while (input.read(buffer, sizeof(buffer)) || input.gcount() != 0)
    {
        bytes.append(buffer, static_cast<size_t>(input.gcount()));
    }
    if (!input.eof() || input.bad())
    {
        return false;
    }
    if (bytes.compare(0, 3, "\xEF\xBB\xBF") == 0)
    {
        bytes.erase(0, 3);
    }
    std::string normalized;
    normalized.reserve(bytes.size());
    for (size_t i = 0; i < bytes.size(); ++i)
    {
        if (bytes[i] != '\r' || i + 1 == bytes.size() || bytes[i + 1] != '\n')
        {
            normalized += bytes[i];
        }
    }
    text.swap(normalized);
    return true;
}

bool SemaphoreTestInstrument::write(const std::string& path, const std::string& text)
{
    // 同一目录内独占创建再替换，旧输出即使是生产源文件的链接也不能被原地截断。
#ifdef _WIN32
    const DWORD attrs = ::GetFileAttributesA(path.c_str());
    const bool regular = attrs != INVALID_FILE_ATTRIBUTES && !(attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
    const unsigned long pid = ::GetCurrentProcessId();
#else
    struct stat entry = {};
    const bool regular = ::lstat(path.c_str(), &entry) == 0 && S_ISREG(entry.st_mode);
    const unsigned long pid = static_cast<unsigned long>(::getpid());
#endif
    std::string previous;
    if (regular && read(path, previous) && previous == text)
    {
        return true;
    }
    std::string bytes("\xEF\xBB\xBF");
    for (size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] == '\n')
        {
            bytes += '\r';
        }
        bytes += text[i];
    }
    const std::string temporary = path + ".new." + std::to_string(pid);
#ifdef _WIN32
    HANDLE file = ::CreateFileA(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    DWORD written = 0;
    const bool complete = bytes.size() <= MAXDWORD &&
        ::WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) && written == bytes.size();
    if (::CloseHandle(file) && complete && ::MoveFileExA(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING))
    {
        return true;
    }
    ::DeleteFileA(temporary.c_str());
#else
    const int fd = ::open(temporary.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600);
    if (fd < 0)
    {
        return false;
    }
    size_t written = 0;
    while (written < bytes.size())
    {
        const ssize_t count = ::write(fd, bytes.data() + written, bytes.size() - written);
        if (count > 0)
        {
            written += static_cast<size_t>(count);
        }
        else if (count == 0 || errno != EINTR)
        {
            break;
        }
    }
    if (::close(fd) == 0 && written == bytes.size() && ::rename(temporary.c_str(), path.c_str()) == 0)
    {
        return true;
    }
    ::unlink(temporary.c_str());
#endif
    return false;
}

bool SemaphoreTestInstrument::instrument(const char* file, const std::string& source, std::string& result, bool report)
{
    size_t count = 0;
    const SemaphoreTestInjection* entries = rules(count);
    std::vector<std::pair<size_t, const char*>> positions;
    for (size_t i = 0; i < count; ++i)
    {
        if (std::strcmp(file, entries[i].file) != 0)
        {
            continue;
        }
        const size_t position = source.find(entries[i].context);
        if (entries[i].context[0] == 0 || entries[i].offset > std::strlen(entries[i].context) ||
            position == std::string::npos || source.find(entries[i].context, position + 1) != std::string::npos)
        {
            if (report)
            {
                std::fprintf(stderr, "Missing or ambiguous instrumentation context: %s rule %u\n",
                    file, static_cast<unsigned>(i));
            }
            return false;
        }
        positions.push_back(std::make_pair(position + entries[i].offset, entries[i].text));
    }
    if (positions.empty())
    {
        return false;
    }
    /** 按字节位置倒序插入，保证其他规则仍指向原始生产源码中的同一位置
    @param [in] left 左侧注入点
    @param [in] right 右侧注入点
    @return 左侧应先插入
    */
    std::sort(positions.begin(), positions.end(), [](const std::pair<size_t, const char*>& left,
        const std::pair<size_t, const char*>& right)
    {
        return left.first > right.first;
    });
    std::string generated = source;
    for (size_t i = 0; i < positions.size(); ++i)
    {
        if (i != 0 && positions[i].first == positions[i - 1].first)
        {
            return false;
        }
        generated.insert(positions[i].first, positions[i].second);
    }
    result.swap(generated);
    return true;
}

bool SemaphoreTestInstrument::distinctDirectories(const std::string& source, const std::string& output)
{
    // 路径不同也可能指向同一目录，例如绑定挂载、符号链接或 Windows 目录联接。
#ifdef _WIN32
    const std::string* paths[] = {&source, &output};
    BY_HANDLE_FILE_INFORMATION info[2] = {};
    for (size_t i = 0; i < 2; ++i)
    {
        HANDLE directory = ::CreateFileA(paths[i]->c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (directory == INVALID_HANDLE_VALUE)
        {
            return false;
        }
        const bool obtained = ::GetFileInformationByHandle(directory, &info[i]) != FALSE;
        if (!::CloseHandle(directory) || !obtained || (info[i].dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
        {
            return false;
        }
    }
    return info[0].dwVolumeSerialNumber != info[1].dwVolumeSerialNumber ||
        info[0].nFileIndexHigh != info[1].nFileIndexHigh || info[0].nFileIndexLow != info[1].nFileIndexLow;
#else
    struct stat input = {}, destination = {};
    return ::stat(source.c_str(), &input) == 0 && S_ISDIR(input.st_mode) &&
        ::stat(output.c_str(), &destination) == 0 && S_ISDIR(destination.st_mode) &&
        (input.st_dev != destination.st_dev || input.st_ino != destination.st_ino);
#endif
}

/** 测试专用源码生成工具；失败正常返回，不允许构建继续使用过期副本
@param [in] argc 参数数量
@param [in] argv 生产目录及临时目录，或--check加生产目录
@return 0成功，非0为错误
*/
int32_t main(int32_t argc, char** argv)
{
    try
    {
        if (argc == 3 && std::strcmp(argv[1], "--check") == 0)
        {
            return SemaphoreTestInstrument::check(argv[2]);
        }
        if (argc == 3)
        {
            return SemaphoreTestInstrument::run(argv[1], argv[2]);
        }
        std::fprintf(stderr, "Usage: SemaphoreTestInstrument <source-dir> <output-dir> | --check <source-dir>\n");
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "Instrumentation failed: %s\n", error.what());
    }
    catch (...)
    {
        std::fprintf(stderr, "Instrumentation failed with an unknown exception\n");
    }
    return 1;
}