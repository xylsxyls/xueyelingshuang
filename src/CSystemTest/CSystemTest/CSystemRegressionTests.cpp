#include "CSystemTest.h"
#include <type_traits>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <fstream>
#include <iterator>
#ifdef _WIN32
#include <direct.h>
#else
#include <unistd.h>
#include <sys/stat.h>
#endif
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif
#include <iostream>
#include <memory>
#if CSYSTEM_HAS_NATIVE_API
#include <algorithm>
#include <atomic>
#include <thread>
#ifndef _WIN32
#include <sys/time.h>
#include <fcntl.h>
#if CSYSTEM_HAS_DESKTOP_API
#include <sys/file.h>
#endif
#endif
#endif

#if CSYSTEM_HAS_NATIVE_API
/** 在本进程的独占目录验证环境变更、仓库根路径和版本选择，退出时恢复原环境
@param [in] root 本轮已创建的临时目录
@return 可正确看到环境变更并找到预期版本时返回 true
*/
static bool CheckCommonProgram(const std::string& root)
{
    const char* key = "XUEYELINGSHUANG";
#ifdef _WIN32
    std::vector<wchar_t> original(32768);
    ::SetLastError(ERROR_SUCCESS);
    const DWORD count = ::GetEnvironmentVariableW(L"XUEYELINGSHUANG", original.data(), static_cast<DWORD>(original.size()));
    const DWORD readError = ::GetLastError();
    if (count >= original.size() || (count == 0 && readError != ERROR_SUCCESS && readError != ERROR_ENVVAR_NOT_FOUND))
    {
        return false;
    }
    const bool present = count != 0 || readError == ERROR_SUCCESS;
    const auto restore = [&](const char*) {
        ::SetEnvironmentVariableW(L"XUEYELINGSHUANG", present ? original.data() : nullptr);
    };
    const auto setRoot = [&](const std::string& value) { return ::SetEnvironmentVariableA(key, value.c_str()) != FALSE; };
    const char* suffix = ".exe";
#else
    const char* previous = std::getenv(key);
    const bool present = previous != nullptr;
    const std::string original = present ? previous : "";
    const auto restore = [&](const char*) {
        if (present)
        {
            ::setenv(key, original.c_str(), 1);
        }
        else
        {
            ::unsetenv(key);
        }
    };
    const auto setRoot = [&](const std::string& value) { return ::setenv(key, value.c_str(), 1) == 0; };
    const char* suffix = "";
#endif
    std::unique_ptr<const char, decltype(restore)> environment(key, restore);
    const std::string directory = root + "/common";
    if (!CSystem::CreateDir(directory))
    {
        return false;
    }
    const std::string older = directory + "/CSystemLookup1.0" + suffix;
#ifdef _WIN32
    const std::string newer = directory + "/CSystemLookup2.5.EXE";
#else
    const std::string newer = directory + "/CSystemLookup2.5";
    const std::string literal = directory + "/part\\CSystemLookup9.9";
    CSystem::saveFile("different basename", literal);
#endif
    const std::string numberOnly = directory + "/42.0" + suffix;
    CSystem::saveFile("no prefix", numberOnly);
    CSystem::saveFile("older", older);
    CSystem::saveFile("newer", newer);
    const bool filesReady = CSystem::readFile(older) == "older" && CSystem::readFile(newer) == "newer";
    const bool withoutSlash = setRoot(root) && CSystem::GetEnvironment(key) == root &&
        CSystem::readFile(CSystem::commonFile("CSystemLookup")) == "newer";
    const bool withSlash = setRoot(root + "/") && CSystem::GetEnvironment(key) == root + "/" &&
        CSystem::readFile(CSystem::commonFile("CSystemLookup")) == "newer";
    const bool rejectsEmpty = CSystem::commonFile("").empty();
    const bool removedOlder = CSystem::deleteFile(older.c_str());
    const bool removedNewer = CSystem::deleteFile(newer.c_str());
    const bool removedNumber = CSystem::deleteFile(numberOnly.c_str());
#ifndef _WIN32
    const bool removedLiteral = CSystem::deleteFile(literal.c_str());
    if (!removedLiteral)
    {
        return false;
    }
#endif
    const bool removedDirectory = CSystem::DestroyDir(directory);
    return filesReady && withoutSlash && withSlash && rejectsEmpty && removedOlder && removedNewer && removedNumber && removedDirectory;
}
#endif

/** 在独占目录创建并读回二进制文件，检查刷新和目标冲突。
@param [in] root 本轮独占的可写目录，Windows 使用系统窄字符编码
@return 文件内容、状态及清理均符合预期时返回 true
*/
static bool CheckDurableContents(const std::string& root)
{
    const std::string from = root + "/source";
    const std::string to = root + "/target";
    const std::string data("a\0b", 3);
    // 独立二进制流观察路径上的实际内容。
    const auto matches = [](const std::string& path, const std::string& expected) -> bool {
        std::ifstream input(path.c_str(), std::ios::binary);
        return input && std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()) == expected;
    };
    const intptr_t file = CSystem::createDurableFile(from);
    if (file == -1)
    {
        return false;
    }
#ifdef _WIN32
    DWORD count = 0;
    const bool written = ::WriteFile(reinterpret_cast<HANDLE>(file), data.data(), 3, &count, nullptr) && count == 3;
#else
    const bool written = ::write(static_cast<int>(file), data.data(), 3) == 3;
#endif
    bool valid = written && CSystem::syncDurableFile(file) && matches(from, data);
#ifdef __EMSCRIPTEN__
    // 只让本用例已打开的宿主描述符刷新失败，随后恢复并检查确实触达磁盘接口。
    EM_ASM({
        var fs = require('fs');
        var original = fs.fsyncSync;
        var fd = FS.getStream($0).nfd;
        var observed = false;
        fs.fsyncSync = function(current) {
            if (current === fd) {
                observed = true;
                throw new Error('CSystemTest fsync failure');
            }
            return original.call(fs, current);
        };
        Module.restoreDurableSync = function() {
            fs.fsyncSync = original;
            delete Module.restoreDurableSync;
            return observed;
        };
    }, static_cast<int>(file));
    const bool refused = !CSystem::syncDurableFile(file);
    const bool observed = EM_ASM_INT({ return Module.restoreDurableSync() ? 1 : 0; }) != 0;
    valid = refused && observed && CSystem::syncDurableFile(file) && valid;
#endif
#if !defined(_WIN32) && INTPTR_MAX > INT32_MAX
    valid = !CSystem::syncDurableFile(file + INT64_C(0x100000000)) && valid;
#endif
#ifdef _WIN32
    valid = (::CloseHandle(reinterpret_cast<HANDLE>(file)) != FALSE) && valid;
#else
    valid = (::close(static_cast<int>(file)) == 0) && valid;
#endif
    const std::string malformed = root + "/invalid" + std::string("\0suffix", 7);
    const intptr_t duplicate = CSystem::createDurableFile(from);
    if (duplicate != -1)
    {
#ifdef _WIN32
        ::CloseHandle(reinterpret_cast<HANDLE>(duplicate));
#else
        ::close(static_cast<int>(duplicate));
#endif
        valid = false;
    }
    const intptr_t invalidFile = CSystem::createDurableFile(malformed);
    if (invalidFile != -1)
    {
#ifdef _WIN32
        ::CloseHandle(reinterpret_cast<HANDLE>(invalidFile));
#else
        ::close(static_cast<int>(invalidFile));
#endif
        std::remove(malformed.c_str());
        valid = false;
    }
    {
        std::ofstream target(to.c_str(), std::ios::binary);
        target << "old";
        target.close();
        valid = target.good() && valid;
    }
    valid = !CSystem::movePathIfAbsent(from, to) && matches(from, data) && matches(to, "old") && valid;
    valid = std::remove(to.c_str()) == 0 && valid;
    valid = !CSystem::movePathIfAbsent(from + std::string("\0suffix", 7), to) && matches(from, data) && valid;
    valid = CSystem::movePathIfAbsent(from, to) && !std::ifstream(from.c_str()).is_open() && matches(to, data) && valid;
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
    valid = CSystem::syncParentDirectory(to) && !CSystem::syncParentDirectory(root + "/missing/file") && valid;
#endif
    std::remove(from.c_str());
    valid = std::remove(to.c_str()) == 0 && valid;
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
    const std::string linkPath = root + "/link";
    char linkText[16] = {};
    valid = ::symlink("missing", linkPath.c_str()) == 0 && CSystem::movePathIfAbsent(linkPath, to) &&
        ::readlink(to.c_str(), linkText, sizeof(linkText)) == 7 && std::memcmp(linkText, "missing", 7) == 0 && valid;
    ::unlink(linkPath.c_str());
    valid = (::unlink(to.c_str()) == 0) && valid;
#if CSYSTEM_HAS_DESKTOP_API
    const std::string fifo = root + "/fifo";
    valid = ::mkfifo(fifo.c_str(), 0600) == 0 && !CSystem::movePathIfAbsent(fifo, to) && valid;
    ::unlink(to.c_str());
    valid = (::unlink(fifo.c_str()) == 0) && valid;
#endif
#endif
    const std::string directory = root + "/directory";
#ifdef _WIN32
    const bool created = ::_mkdir(directory.c_str()) == 0;
#else
    const bool created = ::mkdir(directory.c_str(), 0700) == 0;
#endif
    valid = created && !CSystem::movePathIfAbsent(directory, to) && valid;
#ifdef _WIN32
    ::_rmdir(to.c_str());
    valid = (::_rmdir(directory.c_str()) == 0) && valid;
#else
    ::rmdir(to.c_str());
    valid = (::rmdir(directory.c_str()) == 0) && valid;
#endif
    return valid;
}

int RunDurableFileTests()
{
#ifdef _WIN32
    std::unique_ptr<char, decltype(&std::free)> cwd(::_getcwd(nullptr, 0), &std::free);
    const char separator = '\\';
#else
    std::unique_ptr<char, decltype(&std::free)> cwd(::getcwd(nullptr, 0), &std::free);
    const char separator = '/';
#endif
    if (!cwd || CSystem::absolutePath(".") != cwd.get())
    {
        return 1;
    }
    std::string absolute(cwd.get());
#ifdef _WIN32
    // 从本机字符边界检查工作目录末尾，避免把双字节字符的尾字节识别为反斜杠。
    const char* last = ::CharPrevA(absolute.c_str(), absolute.c_str() + absolute.size());
    const bool separated = *last == separator;
#else
    const bool separated = absolute.back() == separator;
#endif
    if (!separated)
    {
        absolute += separator;
    }
    const std::string invalid("bad\0name", 8);
    if (CSystem::absolutePath("./absent") != absolute + "absent" || !CSystem::absolutePath(invalid).empty() ||
        !CSystem::absolutePath("").empty() ||
        CSystem::createDurableFile("") != -1 || CSystem::syncDurableFile(-1))
    {
        return 1;
    }
#ifdef _WIN32
    const char* scratch = std::getenv("CSYSTEM_TEST_DIR");
    const std::string id = CSystem::uuid(0);
    const std::string root = std::string(scratch ? scratch : ".") + "/durable-" + id;
    if (id.empty() || ::_mkdir(root.c_str()) != 0)
    {
        return 1;
    }
    const bool valid = CheckDurableContents(root);
    return ::_rmdir(root.c_str()) == 0 && valid ? 0 : 1;
#else
#ifdef __EMSCRIPTEN__
    char mount[] = "/tmp/csystem-mount-XXXXXX";
    if (!::mkdtemp(mount))
    {
        return 1;
    }
    const std::string memoryFile = std::string(mount) + "/memory";
    bool valid = CSystem::createDurableFile(memoryFile) == -1 && ::access(memoryFile.c_str(), F_OK) != 0;
    if (!EM_ASM_INT({ return typeof process === 'object' && !!process.versions && !!process.versions.node; }))
    {
        return ::rmdir(mount) == 0 && valid ? 0 : 1;
    }
    const bool mounted = EM_ASM_INT({
        try {
            FS.mount(NODEFS, {root: require('os').tmpdir()}, UTF8ToString(Number($0)));
            return 1;
        } catch (e) { return 0; }
    }, mount) != 0;
    if (!mounted)
    {
        ::rmdir(mount);
        return 1;
    }
    const std::string parent(mount);
#else
    const char* scratch = std::getenv("CSYSTEM_TEST_DIR");
    if (!scratch)
    {
        scratch = std::getenv("TMPDIR");
    }
    const std::string parent(scratch ? scratch : ".");
    bool valid = true;
#endif
    std::string root = parent + "/durable-XXXXXX";
    if (::mkdtemp(&root[0]))
    {
        valid = CheckDurableContents(root) && valid;
        valid = (::rmdir(root.c_str()) == 0) && valid;
    }
    else
    {
        valid = false;
    }
#ifdef __EMSCRIPTEN__
    EM_ASM({ FS.unmount(UTF8ToString(Number($0))); }, mount);
    valid = (::rmdir(mount) == 0) && valid;
#endif
    return valid ? 0 : 1;
#endif
}

#ifdef _WIN32
/** 通过关联完成端口的普通文件句柄检查指定位置的读写、短读及 EOF
@param [in] root 本用例独占的目录，使用系统窄字符编码
@return 同步观察者读到预期数据，且异步句柄的本次调用未向宿主投递完成通知时为 true
*/
static bool CheckOverlappedFileAccess(const std::string& root)
{
    const std::string path = root + "/overlapped.bin";
    const DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    const HANDLE native = CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE, share, nullptr, CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (native == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    std::unique_ptr<void, decltype(&::CloseHandle)> file(native, &::CloseHandle);
    std::unique_ptr<void, decltype(&::CloseHandle)> port(CreateIoCompletionPort(native, nullptr, 73, 1), &::CloseHandle);
    if (!port)
    {
        return false;
    }
    const HANDLE reader = CreateFileA(path.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (reader == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    std::unique_ptr<void, decltype(&::CloseHandle)> observer(reader, &::CloseHandle);
    const intptr_t handle = reinterpret_cast<intptr_t>(native);
    const uint8_t body[] = {0x51, 0, 0x83};
    uint32_t error = 99, received = 99;
    if (!CSystem::writeFileHandle(handle, 2, body, sizeof(body), &error) || error ||
        !CSystem::writeFileHandle(handle, 10, nullptr, 0, &error) || error)
    {
        return false;
    }
    const uint8_t expected[] = {0, 0, 0x51, 0, 0x83};
    uint8_t bytes[8] = {};
    DWORD actual = 0;
    if (!ReadFile(reader, bytes, sizeof(bytes), &actual, nullptr) || actual != sizeof(expected) ||
        std::memcmp(bytes, expected, sizeof(expected)) != 0)
    {
        return false;
    }
    std::memset(bytes, 0xab, sizeof(bytes));
    if (!CSystem::readFileHandle(handle, 3, bytes, sizeof(bytes), &received, &error) || error || received != 2 ||
        bytes[0] != 0 || bytes[1] != 0x83 || bytes[2] != 0xab ||
        !CSystem::readFileHandle(handle, sizeof(expected), bytes + 2, 1, &received, &error) || error || received || bytes[2] != 0xab ||
        !CSystem::readFileHandle(handle, UINT64_C(0x100000003), bytes + 2, 1, &received, &error) || error || received || bytes[2] != 0xab ||
        !CSystem::readFileHandle(handle, 2, nullptr, 0, &received, &error) || error || received)
    {
        return false;
    }
    ULONG_PTR key = 0;
    OVERLAPPED* completion = nullptr;
    return !GetQueuedCompletionStatus(port.get(), &actual, &key, &completion, 0) &&
        GetLastError() == WAIT_TIMEOUT && completion == nullptr;
}

/** 以系统宽路径独立观察中文代码页中含 ASCII 尾字节的目录与文件。
@param [in] root 本轮独占的测试根目录，使用活动 ANSI 代码页
@return 实际文件内容、路径与筛选结果均正确时返回 true
*/
static bool CheckMultibytePaths(const std::string& root)
{
    const std::string letter("\x81\x41", 2);
    const std::string lower("\x81\x61", 2);
    const std::string slash("\x81\x5c", 2);
    const std::string directory = root + "\\" + letter + slash;
    const std::string nested = directory + "\\branch";
    const std::string source = nested + "\\note.X" + letter;
    const std::string target = root + "\\copy" + slash;
    const std::string moved = target + "\\branch\\note.X" + letter;
    const int size = ::MultiByteToWideChar(CP_ACP, 0, moved.c_str(), -1, nullptr, 0);
    std::vector<wchar_t> wide(size);
    if (!size || !::MultiByteToWideChar(CP_ACP, 0, moved.c_str(), -1, wide.data(), size) ||
        !CSystem::createDirectories(nested))
    {
        return false;
    }
    {
        std::ofstream file(source.c_str(), std::ios::binary);
        file << "ACP";
        file.close();
        if (!file)
        {
            return false;
        }
    }
    const std::string lexical = CSystem::canonicalPath(directory, false);
    const bool correctName = lexical.size() >= 4 && lexical.substr(lexical.size() - 4) == letter + slash &&
        CSystem::canonicalPath(directory) == lexical;
    const bool contained = CSystem::isPathWithin(source, directory) && !CSystem::isPathWithin(directory + "x", directory, false);
    const bool selected = CSystem::findFilePath(directory, 2, "x" + letter).size() == 1 &&
        CSystem::findFilePath(directory, 2, "x" + lower).empty();
    std::string error;
    const bool published = CSystem::migrateDirectory(directory, target, error);
    const bool observed = ::GetFileAttributesW(wide.data()) != INVALID_FILE_ATTRIBUTES && CSystem::readFile(moved) == "ACP";
    // 在本进程映射独占副本，只枚举名称，不解析导入或执行其中的代码。
    const std::string moduleName = "fixture-" + slash + ".dll";
    const std::string modulePath = root + "\\" + moduleName;
    std::vector<char> executable(32768);
    const DWORD length = ::GetModuleFileNameA(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    bool moduleFound = false;
    if (length > 0 && length < executable.size() && ::CopyFileA(executable.data(), modulePath.c_str(), TRUE))
    {
        {
            std::unique_ptr<std::remove_pointer<HMODULE>::type, decltype(&::FreeLibrary)> module(
                ::LoadLibraryExA(modulePath.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES), &::FreeLibrary);
            if (module)
            {
                const auto names = CSystem::processMountDll(::GetCurrentProcessId());
                moduleFound = std::find(names.begin(), names.end(), moduleName) != names.end();
            }
        }
        moduleFound = ::DeleteFileA(modulePath.c_str()) && moduleFound;
    }
    std::remove(source.c_str());
    std::remove(moved.c_str());
    ::RemoveDirectoryA(nested.c_str());
    ::RemoveDirectoryA(directory.c_str());
    ::RemoveDirectoryA((target + "\\branch").c_str());
    ::RemoveDirectoryA(target.c_str());
    return correctName && contained && selected && published && observed && moduleFound;
}
#endif

/** 验证本进程的系统接口，文件操作限制在本轮新建的独占目录
@return 所有已执行检查均通过时返回 0
*/
int RunSystemInterfaceTests()
{
    int32_t totalCount = 0;
    int32_t failCount = 0;
    // 累计每个断言并输出名称，允许后续清理继续执行。
    std::function<void(bool, const std::string&)> check = [&totalCount, &failCount](bool ok, const std::string& name) -> void
    {
        ++totalCount;
        std::cout << (ok ? "[PASS] " : "[FAIL] ") << name << std::endl;
        if (!ok)
        {
            ++failCount;
        }
    };

#if CSYSTEM_HAS_NATIVE_API
    check(CSystem::currentProcessPid() > 0, "CSystem currentProcessPid");
    check(CSystem::SystemThreadId() > 0, "CSystem SystemThreadId");
    check(!CSystem::GetCurrentExePath().empty(), "CSystem GetCurrentExePath");
    check(!CSystem::GetCurrentExeName().empty(), "CSystem GetCurrentExeName");
    const std::string executable = CSystem::GetCurrentExeFullName();
    // executable 已是操作系统文件名，POSIX 允许其中出现反斜杠。
    check(!executable.empty() && executable.substr(0, executable.rfind('.')) == CSystem::GetCurrentExeName() &&
        CSystem::DirOrFileExist(CSystem::joinPath(CSystem::GetCurrentExePath(), executable)), "executable directory and names");
    check(!CSystem::GetCurrentDllPath().empty() && CSystem::DirOrFileExist(CSystem::GetCurrentDllPath()),
        "module directory exists");
    check(CSystem::GetSystemBits() == 32 || CSystem::GetSystemBits() == 64, "CSystem GetSystemBits");
    check(!CSystem::uuid(1).empty() && !CSystem::uuid(0).empty(), "CSystem uuid");
#endif
    check(!CSystem::timetToStr(0).empty(), "CSystem timetToStr local");
    check(!CSystem::timetToStr(0, false).empty(), "CSystem timetToStr utc");
#if CSYSTEM_HAS_NATIVE_API
    std::string emptyEnvironmentName = "CSYSTEM_EMPTY_ENV_" + CSystem::uuid(0);
    check(CSystem::GetEnvironment(nullptr).empty(), "CSystem GetEnvironment null");
    check(CSystem::GetEnvironment(emptyEnvironmentName.c_str()).empty(), "CSystem GetEnvironment missing");
#endif
    int32_t** dyadicArray = CSystem::CreateDyadicArray<int32_t>(2, 3);
    check(dyadicArray != nullptr, "CSystem CreateDyadicArray normal");
    if (dyadicArray != nullptr)
    {
        dyadicArray[1][2] = 7;
        check(dyadicArray[1][2] == 7, "CSystem CreateDyadicArray write");
        CSystem::DestroyDyadicArray(dyadicArray, 2);
    }
    check(CSystem::CreateDyadicArray<int32_t>(0, 3) == nullptr, "CSystem CreateDyadicArray invalid");

#if CSYSTEM_HAS_NATIVE_API
    std::chrono::high_resolution_clock::time_point beginTime = CSystem::GetHighTickCount();
    const auto wallStart = std::chrono::steady_clock::now();
    const uint32_t tick = CSystem::GetTickCount();
#ifdef _WIN32
    LARGE_INTEGER frequency = {}, beforeSleep = {}, afterSleep = {};
    const bool measured = QueryPerformanceFrequency(&frequency) && QueryPerformanceCounter(&beforeSleep);
#endif
    CSystem::Sleep(40);
#ifdef _WIN32
    check(measured && QueryPerformanceCounter(&afterSleep) &&
        (afterSleep.QuadPart - beforeSleep.QuadPart) * 1000 >= 40 * frequency.QuadPart,
        "ordinary Sleep reaches 40 monotonic milliseconds");
#endif
    const uint32_t elapsedTicks = CSystem::GetTickCount() - tick;
    const auto wallMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - wallStart).count();
    check(wallMs >= 38 && CSystem::GetHighTickCountMilliRunTime(beginTime) >= 0, "ordinary Sleep waits for the requested interval");
    check(elapsedTicks >= 16 && elapsedTicks <= static_cast<uint64_t>(wallMs) + 32, "32-bit monotonic tick advances across sleep");

#ifdef _WIN32
    std::string separator = "\\";
#else
    std::string separator = "/";
#endif
    const char* scratch = std::getenv("CSYSTEM_TEST_DIR");
    if (scratch == nullptr)
    {
        scratch = std::getenv("TMPDIR");
    }
    const std::string parent = CSystem::absolutePath(scratch == nullptr ? "." : scratch);
    const std::string id = CSystem::uuid(0);
    if (parent.empty() || id.empty())
    {
        return 1;
    }
    const std::string root = parent + "/CSystemTest_" + id;
    std::string filePath = root + separator + "data.txt";
    std::string emptyFilePath = root + separator + "empty.txt";
    std::string renamePath = root + separator + "rename.txt";
    const bool created = CSystem::CreateDir(root);
    check(created, "CSystem CreateDir");
    if (!created)
    {
        return 1;
    }
    check(CSystem::DirOrFileExist(root), "CSystem DirOrFileExist dir");
#ifdef _WIN32
    check(CheckOverlappedFileAccess(root), "positioned read/write, EOF and private completion on an overlapped file");
    if (::GetACP() == 936)
    {
        check(CheckMultibytePaths(root), "ACP 936 multibyte path boundaries and migration");
    }
#endif
    const std::string utf8Parent = CSystem::joinPath(root, "nested-dirs");
    const std::string utf8Leaf = CSystem::joinPath(utf8Parent, "CaseLeaf");
    check(CSystem::createDirectoriesUtf8(TestPathUtf8(utf8Leaf)) && CSystem::DirOrFileExist(utf8Leaf) &&
        CSystem::createDirectoriesUtf8(TestPathUtf8(utf8Leaf)), "UTF-8 nested directories exist and can be requested twice");
    const std::string exactLeaf = CSystem::canonicalPathUtf8(TestPathUtf8(utf8Leaf), true, true);
    check(exactLeaf.size() >= 9 && exactLeaf.compare(exactLeaf.size() - 9, 9, "/CaseLeaf") == 0,
        "created directory and existing-path query preserve spelling");
    uint32_t pathError = 1;
    check(CSystem::resolveFilePathUtf8(TestPathUtf8(utf8Leaf) + "/NewName", false, &pathError) == exactLeaf + "/NewName" &&
        pathError == 0 && !CSystem::DirOrFileExist(utf8Leaf + "/NewName"), "resolve preserves a new leaf name without creating it");
    check(CSystem::DestroyDir(utf8Leaf) && CSystem::DestroyDir(utf8Parent), "remove UTF-8 directory fixture");
    check(CheckCommonProgram(root), "current environment and versioned program with both root spellings");
    const std::string invalidRoot = root + std::string("\0tail", 5);
    check(!CSystem::DirOrFileExist(invalidRoot) && !CSystem::DestroyDir(invalidRoot) &&
        CSystem::DirOrFileExist(root), "embedded NUL never observes or removes a different directory");
    const std::string absent = CSystem::joinPath(root, "unexpected");
    check(!CSystem::CreateDir(absent + std::string("\0tail", 5)) && !CSystem::DirOrFileExist(absent),
        "embedded NUL never creates a prefix directory");
#ifdef _WIN32
    const uint32_t invalidName = ERROR_INVALID_NAME;
    const uint32_t missingParent = ERROR_FILE_NOT_FOUND;
    const uint32_t fileParent = ERROR_DIRECTORY;
#else
    const uint32_t invalidName = EINVAL;
    const uint32_t missingParent = ENOENT;
    const uint32_t fileParent = ENOTDIR;
#endif
    check(CSystem::resolveFilePathUtf8(TestPathUtf8(absent) + "/item", false, &pathError).empty() &&
        pathError == missingParent && !CSystem::DirOrFileExist(absent), "resolve requires an existing parent without creating it");
    const std::string invalidTarget = TestPathUtf8(absent) + "/item" + separator;
    check(CSystem::resolveFilePathUtf8(invalidTarget, true, &pathError).empty() && pathError == invalidName &&
        CSystem::resolveFilePathUtf8(TestPathUtf8(absent) + "/.", true, &pathError).empty() && pathError == invalidName &&
        CSystem::resolveFilePathUtf8(TestPathUtf8(absent) + "/..", true, &pathError).empty() && pathError == invalidName &&
        !CSystem::DirOrFileExist(absent), "invalid file names preserve missing parent");
    const std::string sourceName = TestPathUtf8(filePath);
    CSystem::saveFile("preserved", filePath);
    check(CSystem::resolveFilePathUtf8(sourceName + "/item", false, &pathError).empty() &&
        pathError == fileParent && CSystem::readFile(filePath) == "preserved", "resolve rejects a regular file as parent");
#ifdef _WIN32
    // 使用现存文件所在的独占目录构造扩展拼写，预期值不经过待测解析接口。
    std::string extendedFile = sourceName;
    std::replace(extendedFile.begin(), extendedFile.end(), '/', '\\');
    if (extendedFile.compare(0, 4, "\\\\?\\") != 0)
    {
        extendedFile = extendedFile.compare(0, 2, "\\\\") == 0 ?
            "\\\\?\\UNC\\" + extendedFile.substr(2) : "\\\\?\\" + extendedFile;
    }
    const std::string dotted = extendedFile + ".";
    check(CSystem::resolveFilePathUtf8(dotted, false, &pathError) == dotted && pathError == 0 &&
        !CSystem::plainFileUtf8(dotted), "extended resolution preserves the trailing dot without creating the leaf");
    check(CSystem::resolveFilePathUtf8(extendedFile + ".missing\\Name.", false, &pathError).empty() &&
        (pathError == ERROR_FILE_NOT_FOUND || pathError == ERROR_PATH_NOT_FOUND) && !CSystem::DirOrFileExist(filePath + ".missing"),
        "extended resolution reports a missing parent without creating it");
    check(CSystem::resolveFilePathUtf8(extendedFile + "\\child", false, &pathError).empty() &&
        pathError == ERROR_DIRECTORY && CSystem::readFile(filePath) == "preserved", "extended resolution rejects a regular parent");
    // 本机 IPC$ 的普通 UNC 拼写仅作词法规范化。实际共享根的子项仅解析父目录。
    check(CSystem::canonicalPathUtf8("\\\\localhost\\IPC$\\Name", false, true) == "//localhost/IPC$/Name",
        "ordinary UNC normalization retains host, share and mixed-case leaf");
    std::string share = "\\\\?\\UNC\\localhost\\IPC$";
    if (extendedFile.compare(0, 8, "\\\\?\\UNC\\") == 0)
    {
        const size_t hostEnd = extendedFile.find('\\', 8);
        const size_t shareEnd = hostEnd == std::string::npos ? std::string::npos : extendedFile.find('\\', hostEnd + 1);
        check(shareEnd != std::string::npos, "UNC fixture contains a directory below its share");
        if (shareEnd != std::string::npos)
        {
            share = extendedFile.substr(0, shareEnd);
            const std::string child = share + "\\Name.";
            check(CSystem::resolveFilePathUtf8(child, false, &pathError) == child && pathError == 0,
                "extended UNC resolution preserves a direct share child with trailing dot");
        }
    }
    check(CSystem::resolveFilePathUtf8(share, false, &pathError).empty() && pathError == ERROR_INVALID_NAME,
        "an extended UNC share root is not a file name");
#endif
    check(!CSystem::publishFileUtf8(sourceName.c_str(), invalidTarget.c_str(), false, &pathError) && pathError == invalidName &&
        !CSystem::publishFileUtf8((sourceName + "/").c_str(), TestPathUtf8(absent).c_str(), false, &pathError) &&
        pathError == invalidName && CSystem::readFile(filePath) == "preserved" && !CSystem::DirOrFileExist(absent),
        "publish requires both original file names and preserves source bytes");
    check(CSystem::deleteFile(filePath.c_str(), &pathError) && pathError == 0 &&
        !CSystem::deleteFile(filePath.c_str(), &pathError) && pathError == ENOENT,
        "narrow deletion reports success and missing file through the same output");
    check(CSystem::canonicalPath("").empty(), "CSystem canonicalPath empty");
    check(CSystem::canonicalPath(std::string("a\0b", 3), false).empty(), "CSystem canonicalPath embedded null");
    check(!CSystem::canonicalPath(root).empty(), "CSystem canonicalPath existing");
#ifdef _WIN32
    const std::string held = root + "/metadata-only.bin";
    HANDLE writer = ::CreateFileA(held.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    check(writer != INVALID_HANDLE_VALUE, "create exclusive writer for path queries");
    if (writer != INVALID_HANDLE_VALUE)
    {
        std::unique_ptr<void, decltype(&::CloseHandle)> owner(writer, ::CloseHandle);
        HANDLE reader = ::CreateFileA(held.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        const bool blocked = reader == INVALID_HANDLE_VALUE && ::GetLastError() == ERROR_SHARING_VIOLATION;
        if (reader != INVALID_HANDLE_VALUE)
        {
            ::CloseHandle(reader);
        }
        const std::string utf8 = TestPathUtf8(held);
        const std::string lexical = CSystem::canonicalPath(held, false);
        const std::string lexicalUtf8 = CSystem::canonicalPathUtf8(utf8, false);
        check(blocked && !lexical.empty() && !lexicalUtf8.empty() &&
            CSystem::canonicalPath(held) == lexical && CSystem::canonicalPathUtf8(utf8) == lexicalUtf8,
            "canonical path resolves metadata while content access is denied");
        owner.reset();
        check(::DeleteFileA(held.c_str()) != FALSE, "remove exclusive metadata fixture");
    }
#endif
    check(CSystem::canonicalPath(root, false) == CSystem::canonicalPath(root), "CSystem canonicalPath lexical and existing");
    check(CSystem::canonicalPath(CSystem::joinPath(root, "missing")).empty(), "CSystem canonicalPath missing");
    check(CSystem::isPathWithin(CSystem::joinPath(root, "child"), root, false), "CSystem isPathWithin child");
    check(!CSystem::isPathWithin(root, root, false), "CSystem isPathWithin excludes root");
    check(!CSystem::isPathWithin(root + "_sibling", root, false), "CSystem isPathWithin excludes shared prefix");
    const std::string aliasSource = CSystem::joinPath(root, "alias-source");
    const std::string aliasTarget = CSystem::joinPath(root, "alias-target");
    check(CSystem::CreateDir(aliasSource), "create migration alias fixture");
    const std::string aliasFile = CSystem::joinPath(aliasSource, "file");
    const std::string movedFile = CSystem::joinPath(aliasTarget, "file");
    CSystem::saveFile("alias bytes", aliasFile);
    std::string pathAndMessage = aliasSource;
    check(CSystem::migrateDirectory(pathAndMessage, aliasTarget, pathAndMessage) && pathAndMessage.empty() &&
        CSystem::readFile(movedFile) == "alias bytes" && !CSystem::DirOrFileExist(aliasSource),
        "migration error output may share the source string");
    pathAndMessage = aliasSource;
    check(CSystem::migrateDirectory(aliasTarget, pathAndMessage, pathAndMessage) && pathAndMessage.empty() &&
        CSystem::readFile(aliasFile) == "alias bytes" && !CSystem::DirOrFileExist(aliasTarget),
        "migration error output may share the destination string");
    CSystem::deleteFile(aliasFile.c_str());
    CSystem::deleteFile(movedFile.c_str());
    CSystem::DestroyDir(aliasTarget);
    CSystem::DestroyDir(aliasSource);
    std::string migrationParent = CSystem::joinPath(root, "migration source");
    std::string migrationSource = CSystem::joinPath(migrationParent, "nested");
    std::string migrationTarget = CSystem::joinPath(root, "migration target");
    std::string migrationError;
    check(CSystem::createDirectories(migrationSource), "CSystem createDirectories recursive");
    check(CSystem::createDirectories(migrationSource), "CSystem createDirectories existing");
    check(CSystem::createDirectories(migrationTarget), "CSystem createDirectories target");
    CSystem::saveFile("migration content", CSystem::joinPath(migrationSource, "data.bin"));
    CSystem::saveFile("", CSystem::joinPath(migrationSource, "empty.bin"));
    CSystem::saveFile("migration content", CSystem::joinPath(migrationTarget, "data.bin"));
    const std::string sourceData = CSystem::joinPath(migrationSource, "data.bin");
    const std::string sourceEmpty = CSystem::joinPath(migrationSource, "empty.bin");
#ifndef _WIN32
    const struct timeval times[] = {{1500000000, 123456}, {1500000020, 765432}};
    check(::utimes(sourceData.c_str(), times) == 0 && ::utimes(sourceEmpty.c_str(), times) == 0,
        "set independent subsecond modification times");
#endif
    uint64_t length = 0, dataStamp = 0, emptyStamp = 0, observed = 0;
    check(CSystem::fileStampUtf8(TestPathUtf8(sourceData), &length, &dataStamp) && length == 17 &&
        CSystem::fileStampUtf8(TestPathUtf8(sourceEmpty), &length, &emptyStamp) && length == 0, "record source modification times");
    check(!CSystem::migrateDirectory(migrationSource, CSystem::joinPath(migrationSource, "child"), migrationError), "CSystem migrateDirectory rejects overlap");
    check(!CSystem::DirOrFileExist(CSystem::joinPath(migrationSource, "child")) && CSystem::readFile(CSystem::joinPath(migrationSource, "data.bin")) == "migration content", "CSystem migrateDirectory overlap has no side effect");
    check(CSystem::migrateDirectory(migrationSource, migrationTarget, migrationError), "CSystem migrateDirectory merges matching content");
    check(!CSystem::DirOrFileExist(migrationSource) && CSystem::readFile(CSystem::joinPath(migrationTarget, "data.bin")) == "migration content", "CSystem migrateDirectory verifies bytes before source removal");
    check(CSystem::DirOrFileExist(CSystem::joinPath(migrationTarget, "empty.bin")), "CSystem migrateDirectory preserves empty file");
    check(CSystem::fileStampUtf8(TestPathUtf8(CSystem::joinPath(migrationTarget, "data.bin")), &length, &observed) &&
        observed == dataStamp && CSystem::fileStampUtf8(TestPathUtf8(CSystem::joinPath(migrationTarget, "empty.bin")), &length, &observed) &&
        observed == emptyStamp, "migration preserves modification time on merge and copy");
    check(!CSystem::createDirectories(CSystem::joinPath(migrationTarget, "data.bin")), "CSystem createDirectories rejects file");
    check(CSystem::createDirectories(migrationSource), "CSystem migration conflict source");
    CSystem::saveFile("different content", CSystem::joinPath(migrationSource, "data.bin"));
    check(!CSystem::migrateDirectory(migrationSource, migrationTarget, migrationError) && !migrationError.empty(), "CSystem migrateDirectory rejects conflict");
    check(CSystem::readFile(CSystem::joinPath(migrationSource, "data.bin")) == "different content" && CSystem::readFile(CSystem::joinPath(migrationTarget, "data.bin")) == "migration content", "CSystem migrateDirectory conflict preserves both files");
    check(CSystem::deleteFile(CSystem::joinPath(migrationSource, "data.bin").c_str()) && CSystem::DestroyDir(migrationSource), "CSystem migration source cleanup");
    check(CSystem::migrateDirectory(migrationSource, migrationTarget, migrationError), "CSystem migrateDirectory missing source is complete");
    check(CSystem::deleteFile(CSystem::joinPath(migrationTarget, "data.bin").c_str()) && CSystem::deleteFile(CSystem::joinPath(migrationTarget, "empty.bin").c_str()), "CSystem migration target file cleanup");
    check(CSystem::DestroyDir(migrationTarget) && CSystem::DestroyDir(migrationParent), "CSystem migration directory cleanup");
#ifndef _WIN32
    const std::string real = root + "/original";
    const std::string alias = root + "/alias";
    check(CSystem::CreateDir(real) && ::symlink(real.c_str(), alias.c_str()) == 0, "create migration alias");
    const std::string linkedTarget = real + "/nested-parent";
    const std::string linked = root + "/linked-parent";
    check(CSystem::CreateDir(linkedTarget) && ::symlink(linkedTarget.c_str(), linked.c_str()) == 0, "create nested directory alias");
    const std::string expectedParent = CSystem::canonicalPath(real) + "/created";
    check(CSystem::resolveFilePathUtf8(linked + "/../created/file", true, &pathError) == expectedParent + "/file" &&
        pathError == 0 && CSystem::DirOrFileExist(real + "/created") && !CSystem::DirOrFileExist(root + "/created"),
        "missing parent is created where the kernel resolves the directory alias and dot-dot");
    check(CSystem::resolveFilePathUtf8(root + "/alias", false, &pathError) == CSystem::canonicalPath(root) + "/alias" &&
        pathError == 0, "resolving an existing leaf retains the symbolic link name");
    CSystem::DestroyDir(real + "/created");
    CSystem::DestroyDir(root + "/created");
    check(::unlink(linked.c_str()) == 0 && CSystem::DestroyDir(linkedTarget), "remove nested directory alias");
    check(!CSystem::migrateDirectory(real, alias + "/nested/target", migrationError) &&
        !CSystem::DirOrFileExist(real + "/nested"), "physical overlap rejected before creating children");
    check(CSystem::DestroyDir(real) && !CSystem::migrateDirectory(alias, real, migrationError) &&
        ::unlink(alias.c_str()) == 0, "dangling source is rejected");
    // POSIX 允许目录名以反斜杠结尾，以显式斜杠建立独立的预期子路径。
    const std::string slashSource = root + "/source\\";
    const std::string slashTarget = root + "/target\\";
    check(CSystem::createDirectories(slashSource), "create POSIX source ending in backslash");
    CSystem::saveFile("nested bytes", slashSource + "/item");
    check(CSystem::migrateDirectory(slashSource, slashTarget, migrationError) &&
        CSystem::readFile(slashTarget + "/item") == "nested bytes" && !CSystem::DirOrFileExist(slashSource),
        "migration preserves POSIX directory names ending in backslash");
    CSystem::deleteFile((slashSource + "/item").c_str());
    CSystem::deleteFile((slashTarget + "/item").c_str());
    CSystem::DestroyDir(slashSource);
    CSystem::DestroyDir(slashTarget);
#endif
#ifdef _WIN32
    check(!CSystem::ShellCopy("", filePath.c_str()) && !CSystem::ShellCopy(filePath.c_str(), ""),
        "ShellCopy rejects empty source and destination");
#endif
    CSystem::saveFile("hello system", filePath);
    check(CSystem::readFile(filePath) == "hello system", "CSystem saveFile readFile");
#ifdef _WIN32
    const std::string shellTarget = CSystem::joinPath(root, "shell-copy.txt");
    check(CSystem::ShellCopy(filePath.c_str(), shellTarget.c_str()) && CSystem::readFile(shellTarget) == "hello system",
        "ShellCopy copies the original bytes");
    check(CSystem::deleteFile(shellTarget.c_str()), "remove ShellCopy target");
#endif
    const std::string rejectedPath = emptyFilePath + std::string("\0suffix", 7);
    CSystem::CopyFileOver(rejectedPath, filePath, true);
    CSystem::OutputVector(std::vector<std::string>(1, "entry"), rejectedPath);
    CSystem::OutputMap(std::map<std::string, std::string>(), rejectedPath);
    check(!CSystem::DirOrFileExist(emptyFilePath), "invalid target must not create the prefix");
    CSystem::CopyFileOver(emptyFilePath, filePath + std::string("\0suffix", 7), true);
    check(!CSystem::DirOrFileExist(emptyFilePath), "invalid source must not copy the prefix");
    CSystem::CopyFileOver(filePath, filePath, true);
    check(CSystem::readFile(filePath) == "hello system", "copy onto the source preserves its contents");
    CSystem::saveFile("preserved", emptyFilePath);
    CSystem::CopyFileOver(emptyFilePath, filePath, false);
    check(CSystem::readFile(emptyFilePath) == "preserved", "copy without overwrite preserves existing bytes");
    CSystem::CopyFileOver(emptyFilePath, filePath, true);
    check(CSystem::readFile(emptyFilePath) == "hello system", "copy with overwrite replaces existing bytes");
    CSystem::saveFile("", emptyFilePath);
    check(CSystem::DirOrFileExist(emptyFilePath) && CSystem::readFile(emptyFilePath).empty(), "CSystem empty readFile");
    const std::string key("k\0K", 3), value("v\0V", 3);
    std::vector<std::string> lines(1, value);
    lines.push_back("");
    CSystem::OutputVector(lines, emptyFilePath);
    std::map<std::string, std::string> entries;
    entries[key] = value;
    CSystem::OutputMap(entries, emptyFilePath);
    {
        std::ifstream input(emptyFilePath.c_str(), std::ios::binary);
        const std::string expected = value + "\n\n[" + key + "] = " + value + "\n";
        check(input && std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()) == expected,
            "container output appends complete strings, delimiters and empty lines");
    }
    CSystem::saveFile("previous destination", renamePath);
#ifdef _WIN32
    check(!CSystem::rename(filePath, renamePath) && CSystem::readFile(filePath) == "hello system" &&
        CSystem::readFile(renamePath) == "previous destination", "Windows rename preserves both existing files");
    check(CSystem::deleteFile(renamePath.c_str()), "remove existing rename destination");
#else
    check(CSystem::rename(filePath, renamePath) && !CSystem::DirOrFileExist(filePath) &&
        CSystem::readFile(renamePath) == "hello system", "POSIX rename replaces the existing file");
    check(CSystem::rename(renamePath, filePath), "restore source before ordinary rename");
#endif
    check(CSystem::rename(filePath, renamePath), "CSystem rename file");
    check(CSystem::readFile(renamePath) == "hello system", "CSystem read renamed file");
    std::vector<std::string> findFiles = CSystem::findFilePath(root, 1, "rename.txt");
    check(findFiles.size() == 1 && CSystem::canonicalPath(findFiles.front()) == CSystem::canonicalPath(renamePath),
        "CSystem findFilePath exact result");
    // 从输出列表中借用两个输入，与调用前已知的实际文件比较。
    std::vector<std::string> retryPaths;
    retryPaths.push_back(root);
    retryPaths.push_back("rename.txt");
    const auto retried = CSystem::findFilePath(retryPaths[0], 1, retryPaths[1], nullptr, &retryPaths);
    check(retryPaths.empty() && retried.size() == 1 &&
        CSystem::canonicalPath(retried[0]) == CSystem::canonicalPath(renamePath),
        "reuse prior unvisited entries as root and exact filename");
    const std::string missingDirectory = CSystem::joinPath(root, "missing-retry");
    CSystem::findFilePath(missingDirectory, 3, "", nullptr, &retryPaths);
    const bool recorded = retryPaths.size() == 1;
    check(recorded, "record unavailable enumeration root");
    if (recorded)
    {
        check(CSystem::CreateDir(missingDirectory), "prepare previously unavailable directory");
        const std::string entry = CSystem::joinPath(missingDirectory, "retry.txt");
        CSystem::saveFile("retry", entry);
        const auto found = CSystem::findFilePath(retryPaths.front(), 2, "txt", nullptr, &retryPaths);
        check(retryPaths.empty() && found.size() == 1 &&
            CSystem::canonicalPath(found[0]) == CSystem::canonicalPath(entry),
            "retry a previously unavailable root and replace the diagnostics");
        CSystem::deleteFile(entry.c_str());
        CSystem::DestroyDir(missingDirectory);
    }
    const std::string nested = CSystem::joinPath(root, "nested");
    const std::string concurrentDir = CSystem::joinPath(root, "mkdir-race");
    const bool createdTogether = RunSystemWorkers(4, [&concurrentDir](size_t) -> bool {
        return CSystem::createDirectories(concurrentDir);
    });
    check(createdTogether && CSystem::DestroyDir(concurrentDir), "all concurrent directory creators succeed");
#ifndef _WIN32
#if CSYSTEM_HAS_DESKTOP_API
    const std::string linkedSource = root + "/copy-source-link";
    const std::string copy = root + "/linked-copy";
    if (::symlink(renamePath.c_str(), linkedSource.c_str()) == 0)
    {
        CSystem::CopyFileOver(copy, linkedSource, false);
        check(CSystem::readFile(copy) == "hello system", "copy follows a regular file symlink");
        check(::unlink(copy.c_str()) == 0 && ::unlink(linkedSource.c_str()) == 0, "remove copy and symbolic link");
    }
    else
    {
        check(false, "create symbolic link to the regular source");
    }
    if (::link(renamePath.c_str(), linkedSource.c_str()) == 0)
    {
        CSystem::CopyFileOver(linkedSource, renamePath, true);
        check(CSystem::readFile(renamePath) == "hello system" && CSystem::readFile(linkedSource) == "hello system",
            "copy across two names for the same inode preserves bytes");
        check(::unlink(linkedSource.c_str()) == 0, "remove hard link");
    }
    else
    {
        check(false, "create hard link to the regular source");
    }
    const std::string fifo = root + "/ordinary-file-check.fifo";
    check(::mkfifo(fifo.c_str(), 0600) == 0, "create private FIFO fixture");
    uint32_t openError = 0;
    intptr_t fifoHandle = CSystem::openFileHandle(fifo.c_str(), 1, &openError);
    const bool rejectedFifo = fifoHandle == -1 && openError != 0;
    CSystem::closeFileHandle(&fifoHandle);
    check(rejectedFifo, "regular-file API rejects a FIFO without a writer");
    CSystem::CopyFileOver(renamePath, fifo, true);
    check(CSystem::readFile(renamePath) == "hello system", "FIFO source leaves the regular destination intact");
    const int fifoReader = ::open(fifo.c_str(), O_RDONLY | O_NONBLOCK);
    check(fifoReader >= 0, "open independent FIFO reader");
    if (fifoReader >= 0)
    {
        CSystem::CopyFileOver(fifo, renamePath, true);
        char byte = 0;
        check(::read(fifoReader, &byte, 1) == 0, "copy to a FIFO writes no bytes");
        ::close(fifoReader);
    }
    check(::unlink(fifo.c_str()) == 0, "remove private FIFO");
#endif
    const std::string pending = root + "/draft";
    const std::string published = root + "/final\\name";
    CSystem::saveFile("published", pending);
    check(CSystem::publishFileUtf8(pending.c_str(), published.c_str()) && CSystem::readFile(published) == "published" &&
        !CSystem::DirOrFileExist(pending), "publish fsyncs the POSIX parent of a literal backslash");
    CSystem::deleteFile(pending.c_str());
    CSystem::deleteFile(published.c_str());
    const std::string literal = CSystem::joinPath(root, "part\\leaf");
    check(CSystem::createDirectories(literal) && CSystem::DestroyDir(literal),
        "POSIX directory component preserves literal backslash");
#endif
    const std::string firstChild = CSystem::joinPath(nested, "first");
    const std::string secondChild = CSystem::joinPath(nested, "second");
    const std::string child = CSystem::joinPath(firstChild, "first.TXT");
    const std::string sibling = CSystem::joinPath(secondChild, "second.txt");
    check(CSystem::createDirectories(firstChild) && CSystem::createDirectories(secondChild), "create enumeration children");
    CSystem::saveFile("child", child);
    CSystem::saveFile("sibling", sibling);
    size_t visits = 0;
    const auto selected = CSystem::findFilePath(nested, 2, "txt", [&visits](const std::string&) -> bool {
        ++visits;
        return true;
    });
    check(selected.size() == 1 && visits == 1, "callback stops entire search with children queued");
    check(CSystem::findFilePath(root, 2, "TxT").size() == 4 && CSystem::findFilePath(invalidRoot, 3).empty(),
        "extension filter is case insensitive and rejects invalid roots");
    const std::string noSuffix = CSystem::joinPath(firstChild, "README");
    CSystem::saveFile("plain", noSuffix);
    const auto plain = CSystem::findFilePath(nested, 2, "");
    const auto combined = CSystem::findFilePath(nested, 2, "txt.");
    check(plain.size() == 1 && CSystem::canonicalPath(plain.front()) == CSystem::canonicalPath(noSuffix) &&
        combined.size() == 3, "extension list preserves the empty field");
#ifndef _WIN32
    const std::string literalSuffix = firstChild + "/note.ab\\cd";
    CSystem::saveFile("literal", literalSuffix);
    const auto literalMatches = CSystem::findFilePath(nested, 2, "AB\\CD");
    check(literalMatches.size() == 1 && literalMatches.front() == literalSuffix &&
        CSystem::findFilePath(nested, 2, "").size() == 1, "POSIX backslash is part of the extension");
    check(CSystem::deleteFile(literalSuffix.c_str()), "remove literal-extension fixture");
#endif
    check(CSystem::deleteFile(noSuffix.c_str()), "remove extensionless fixture");
    bool propagated = false;
    try
    {
        CSystem::findFilePath(nested, 3, "", [](const std::string&) -> bool { throw 17; });
    }
    catch (int error) { propagated = error == 17; }
    check(propagated && CSystem::deleteFile(child.c_str()) && CSystem::deleteFile(sibling.c_str()) &&
        CSystem::DestroyDir(firstChild) && CSystem::DestroyDir(secondChild) && CSystem::DestroyDir(nested),
        "callback exception leaves no open search handle");
    check(CSystem::deleteFile(renamePath.c_str()), "CSystem deleteFile");
    check(CSystem::deleteFile(emptyFilePath.c_str()), "CSystem delete empty file");
    check(!CSystem::DirOrFileExist(renamePath), "CSystem deleted file missing");
    check(CSystem::DestroyDir(root), "CSystem DestroyDir");

#endif
    std::cout << "CSystem interface regressions " << (failCount == 0 ? "PASS" : "FAIL") << ", total=" << totalCount << ", failed=" << failCount << std::endl;
    return failCount == 0 ? 0 : 1;
}

#if CSYSTEM_HAS_NATIVE_API
bool RunSystemWorkers(size_t count, const std::function<bool(size_t)>& work)
{
    std::atomic<bool> start(false);
    std::atomic<bool> success(count != 0);
    std::vector<std::thread> threads;
    try
    {
        threads.reserve(count);
        for (size_t index = 0; index < count; ++index)
        {
            threads.emplace_back([&, index]() {
                while (!start.load())
                {
                    std::this_thread::yield();
                }
                try
                {
                    if (!work(index))
                    {
                        success.store(false);
                    }
                }
                catch (...)
                {
                    std::fprintf(stderr, "CSystemTest worker %u failed with an exception\n", static_cast<unsigned>(index));
                    success.store(false);
                }
            });
        }
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "CSystemTest could not start workers: %s\n", error.what());
        success.store(false);
    }
    start.store(true);
    for (auto& thread : threads)
    {
        thread.join();
    }
    return success.load();
}

/** 同时保留八个工作线程，验证线程号稳定且各不相同，并检查每次生成的 UUID
@return 线程号和全部 UUID 均满足预期时返回 0
*/
int RunSystemConcurrentTests()
{
    const size_t workerCount = 8;
    const size_t iterations = 2000;
    std::vector<uint32_t> ids(workerCount);
    std::vector<std::string> values(workerCount * iterations);
    std::atomic<size_t> finished(0);
    const bool acceptedFailure = RunSystemWorkers(2, [&finished](size_t index) -> bool {
        ++finished;
        return index != 0;
    });
    if (acceptedFailure || finished.load() != 2)
    {
        return 1;
    }
    const bool stable = RunSystemWorkers(workerCount, [&](size_t index) -> bool {
        ids[index] = CSystem::SystemThreadId();
        for (size_t i = 0; i < iterations; ++i)
        {
            if (CSystem::SystemThreadId() != ids[index])
            {
                return false;
            }
            values[index * iterations + i] = CSystem::uuid(0);
        }
        return true;
    });
    std::sort(ids.begin(), ids.end());
    std::sort(values.begin(), values.end());
    return stable && ids.front() != 0 && std::adjacent_find(ids.begin(), ids.end()) == ids.end() &&
        !values.front().empty() && std::adjacent_find(values.begin(), values.end()) == values.end() ? 0 : 1;
}

/** 核对随机源、回调返回值和调用者缓冲两端的保护字节
@return 每个边界断言通过时返回 0
*/
int RunSystemEntropyTests()
{
    uint32_t assertions = 0;
#define ENTROPY_CHECK(condition) { ++assertions; if (!(condition)) { std::printf("FAIL line %u: %s\n", static_cast<uint32_t>(__LINE__), #condition); return 1; } }
    ENTROPY_CHECK(CSystem::secureRandomBytes(nullptr, 0));
    ENTROPY_CHECK(!CSystem::secureRandomBytes(nullptr, 1));
    ENTROPY_CHECK(CSystem::secureRandomBytesCallback(nullptr, nullptr, 0) == 0);
    ENTROPY_CHECK(CSystem::secureRandomBytesCallback(nullptr, nullptr, 1) == -1);
    uint8_t bytes[8194];
    std::memset(bytes, 0xa5, sizeof(bytes));
    ENTROPY_CHECK(!CSystem::secureRandomBytes(bytes + 1, 8193));
    for (size_t index = 0; index < sizeof(bytes); ++index)
    {
        ENTROPY_CHECK(bytes[index] == 0xa5);
    }
    const uint32_t sizes[] = {0, 1, 32, 256, 8192};
    for (size_t index = 0; index < sizeof(sizes) / sizeof(sizes[0]); ++index)
    {
        std::memset(bytes, 0xa5, sizeof(bytes));
        ENTROPY_CHECK(CSystem::secureRandomBytes(bytes + 1, sizes[index]));
        ENTROPY_CHECK(bytes[0] == 0xa5 && bytes[sizes[index] + 1] == 0xa5);
    }
    uint8_t other[8192];
    ENTROPY_CHECK(CSystem::secureRandomBytesCallback(nullptr, other, 32) == 0);
    ENTROPY_CHECK(CSystem::secureRandomBytes(other, sizeof(other)));
    ENTROPY_CHECK(std::memcmp(other, bytes + 1, sizeof(other)) != 0);
    std::printf("CSystem entropy PASS %u assertions\n", assertions);
    return 0;
#undef ENTROPY_CHECK
}
#endif

#if CSYSTEM_HAS_DESKTOP_API
#if defined(_WIN32) && defined(_DEBUG) && !defined(SYSTEM_LEASE_NO_HEAP)
#include <crtdbg.h>
// 串行租约故障用例中，距首次拒绝还余多少次普通堆分配。
static uint32_t s_leaseRemaining = 0;
// 当前故障位置拒绝的分配次数。
static uint32_t s_leaseRejected = 0;
/** 从指定普通堆分配位置开始持续拒绝，其他参数沿用CRT原型
@param [in] operation CRT 分配操作
@param [in] data 释放或调整的内存地址，此钩子不解引用
@param [in] bytes 请求的字节数
@param [in] block CRT 内存块类型
@param [in] request CRT 分配编号
@param [in] file 调试信息中的源文件名，可为空
@param [in] line 调试信息中的源行号
@return 是否允许
*/
static int __cdecl LeaseMemoryHook(int operation, void* data, size_t bytes, int block, long request,
    const unsigned char* file, int line)
{
    if ((operation == _HOOK_ALLOC || operation == _HOOK_REALLOC) && block == _NORMAL_BLOCK)
    {
        if (s_leaseRemaining == 0)
        {
            ++s_leaseRejected;
            return 0;
        }
        --s_leaseRemaining;
    }
    return 1;
}

/** 逐个拒绝结果构造时的普通堆分配，并检查每次调用前后的快照句柄数
@param [in] query 已预热的同步查询，返回结果在调用期间销毁
@param [in] positions 从首次普通分配起覆盖的位置数
@return 观察到 bad_alloc 的位置数，句柄泄漏或异常类型不符时返回 -1
*/
static int32_t CheckSnapshotAllocations(const std::function<void()>& query, uint32_t positions)
{
    int32_t failures = 0;
    query();
    for (uint32_t position = 0; position < positions; ++position)
    {
        DWORD before = 0, after = 0;
        if (!::GetProcessHandleCount(::GetCurrentProcess(), &before))
        {
            return -1;
        }
        s_leaseRemaining = position;
        s_leaseRejected = 0;
        const _CRT_ALLOC_HOOK previous = _CrtSetAllocHook(LeaseMemoryHook);
        bool rejected = false;
        bool unexpected = false;
        try
        {
            query();
        }
        catch (const std::bad_alloc&)
        {
            rejected = true;
        }
        catch (...)
        {
            unexpected = true;
        }
        _CrtSetAllocHook(previous);
        if (unexpected || rejected != (s_leaseRejected != 0) ||
            !::GetProcessHandleCount(::GetCurrentProcess(), &after) || before != after)
        {
            std::fprintf(stderr, "snapshot allocation %u: rejected=%u, handles %lu -> %lu\n",
                position, s_leaseRejected, before, after);
            return -1;
        }
        if (rejected)
        {
            ++failures;
        }
    }
    return failures;
}
#endif

// 单线程用例。每次等待先观察真实旧主的停止请求，再按计划释放它并推进模拟时间。
static uint32_t s_leaseTimeMs = 0;
static uint32_t s_leaseClaimDelayMs = 0;
static std::function<void(uint32_t)> s_leaseSleep;

/** 读取一次测试时钟。有调度延迟时，在本次采样后推进时间，模拟从醒来到取得系统锁期间被挂起。
@return 此次采样得到的单调毫秒数
*/
static uint32_t ReadLeaseTestClock()
{
    const uint32_t sampled = s_leaseTimeMs;
    s_leaseTimeMs += s_leaseClaimDelayMs;
    s_leaseClaimDelayMs = 0;
    return sampled;
}

void CSystemLeaseDeadlineTest::Sleep(uint32_t milliseconds)
{
    s_leaseSleep(milliseconds);
}

#ifdef _WIN32
double CSystemLeaseDeadlineTest::windowsWaitElapsed(const LARGE_INTEGER&, const LARGE_INTEGER&)
{
    return ReadLeaseTestClock();
}
#else
std::chrono::steady_clock::time_point CSystemLeaseDeadlineTest::now()
{
    return std::chrono::steady_clock::time_point(std::chrono::milliseconds(ReadLeaseTestClock()));
}
#endif

#define CSystem CSystemLeaseDeadlineTest
#define ProcessLeaseClock CSystemLeaseDeadlineTest
#include "CSystemLeaseTestSource.inl"
#undef ProcessLeaseClock
#undef CSystem

bool CSystemLeaseDeadlineTest::run(const std::string& role)
{
    const auto check = [&](uint32_t timeout, uint32_t releaseOnWait, uint32_t oversleep, uint32_t claimDelay,
        const std::vector<uint32_t>& expectedWaits, int32_t expectedResult) -> bool
    {
        std::vector<uint64_t> owner, replacement;
        if (CSystem::acquireProcessLease(role, false, 0, owner) != 1)
        {
            return false;
        }
        bool notified = true;
        std::vector<uint32_t> waits;
        s_leaseTimeMs = 0;
        s_leaseClaimDelayMs = 0;
        s_leaseSleep = [&](uint32_t milliseconds)
        {
            waits.push_back(milliseconds);
            notified = notified && !owner.empty() && CSystem::processLeaseStopState(owner) == 1;
            s_leaseTimeMs += milliseconds + oversleep;
            if (waits.size() == releaseOnWait)
            {
                CSystem::releaseProcessLease(owner);
                s_leaseClaimDelayMs = claimDelay;
            }
        };
        const int32_t result = acquireNamedProcessLease(role, role, true, timeout, replacement);
        s_leaseSleep = nullptr;
        const bool acquired = result == 1 && replacement.size() == 3 &&
            CSystem::processLeaseStopState(replacement) == 0;
        const bool passed = notified && owner.empty() && result == expectedResult && waits == expectedWaits &&
            (expectedResult == 1 ? acquired : replacement.empty());
        CSystem::releaseProcessLease(replacement);
        CSystem::releaseProcessLease(owner);
        if (!passed)
        {
            std::fprintf(stderr, "lease deadline timeout=%u elapsed=%u waits=%u result=%d expected=%d\n",
                timeout, s_leaseTimeMs, static_cast<unsigned>(waits.size()), result, expectedResult);
        }
        return passed;
    };
    // 20 ms 可取得 21 ms 的租约，20+5 恰好到期，20+6 的实际唤醒超过 25 ms。
    const bool early = check(21, 1, 0, 0, {20}, 1);
    const bool exact = check(25, 2, 0, 0, {20, 5}, -1);
    const bool late = check(25, 1, 6, 0, {20}, -1);
    const bool shortWait = check(1, 1, 0, 0, {1}, -1);
    const bool delayedClaim = check(25, 1, 0, 5, {20}, -1);
    // 截止时争得的系统锁已归还；空闲租约的首次尝试即使零等待也能成功。
    std::vector<uint64_t> immediate;
    const bool available = acquireNamedProcessLease(role, role, true, 0, immediate) == 1 &&
        immediate.size() == 3 && CSystem::processLeaseStopState(immediate) == 0;
    CSystem::releaseProcessLease(immediate);
#ifndef _WIN32
    const bool ownerRemoved = CSystem::deleteFile(("/tmp/xyls." + role + ".lease").c_str());
    const bool readyRemoved = CSystem::deleteFile(("/tmp/xyls." + role + ".ready." +
        std::to_string(CSystem::currentProcessPid())).c_str());
    if (!ownerRemoved || !readyRemoved)
    {
        return false;
    }
#endif
    return early && exact && late && shortWait && delayedClaim && available;
}

/** 使用测试专属名称验证租约取得失败回滚、就绪及释放，不操作正式网关租约
@return 所有检查通过为true
*/
bool SystemLeaseAudit()
{
    uint32_t checks = 0;
    uint32_t failures = 0;
    uint32_t successes = 0;
#define LEASE_CHECK(value) { ++checks; if (!(value)) { std::printf("System lease line=%d FAIL\n", __LINE__); return false; } }
#if defined(_WIN32) && defined(_DEBUG) && !defined(SYSTEM_LEASE_NO_HEAP)
    // CRT首次处理分配异常会建立自身常驻资源；先单独触发，不把它计为租约泄漏。
    std::string warm;
    const _CRT_ALLOC_HOOK previous = _CrtSetAllocHook(LeaseMemoryHook);
    try { warm.resize(4096); } catch (...) {}
    _CrtSetAllocHook(previous);
    const DWORD self = ::GetCurrentProcessId();
    const std::string name = CSystem::processName(self);
    const std::wstring wideName = CSystem::processNameW(self);
    LEASE_CHECK(!name.empty() && !wideName.empty());
    LEASE_CHECK(!CSystem::processMountDll(self).empty());
    LEASE_CHECK(CheckSnapshotAllocations([&]() { CSystem::processMountDll(self); }, 6) == 6);
    LEASE_CHECK(CheckSnapshotAllocations([&]() { CSystem::processPid(name); }, 6) > 0);
    LEASE_CHECK(CheckSnapshotAllocations([&]() { CSystem::processPid(wideName); }, 6) > 0);
    LEASE_CHECK(CheckSnapshotAllocations([&]() { CSystem::processFirstPid(name); }, 2) >= 0);
    LEASE_CHECK(CheckSnapshotAllocations([&]() { CSystem::processFirstPid(wideName); }, 2) >= 0);
    LEASE_CHECK(CheckSnapshotAllocations([&]() { CSystem::processName(self); }, 2) >= 0);
    LEASE_CHECK(CheckSnapshotAllocations([&]() { CSystem::processNameW(self); }, 2) >= 0);
#endif
#ifdef _WIN32
    // 本进程的编号已独占命名空间，快照前避免初始化 RPC 的 UUID 后台工作。
    const std::string prefix = "CSystemTestLease." + std::to_string(CSystem::currentProcessPid());
#else
    const std::string prefix = "CSystemTestLease." + CSystem::uuid(0);
    const std::string role = prefix + ".fifo";
    const uint32_t pid = CSystem::currentProcessPid();
    const std::string marker = "/tmp/xyls." + role + ".ready." + std::to_string(pid);
    LEASE_CHECK(::mkfifo(marker.c_str(), 0600) == 0);
    const bool ready = CSystem::isProcessLeaseReady(role, pid);
    const bool removed = ::unlink(marker.c_str()) == 0;
    LEASE_CHECK(!ready && removed);
#endif
    LEASE_CHECK(CSystemLeaseDeadlineTest::run(prefix + ".deadline"));
    for (uint32_t position = 0; position < 32; ++position)
    {
        const std::string name = prefix + "." + std::to_string(position);
#if defined(_WIN32) && defined(_DEBUG) && !defined(SYSTEM_LEASE_NO_HEAP)
        _CrtMemState before = {};
        _CrtMemCheckpoint(&before);
        DWORD handlesBefore = 0;
        LEASE_CHECK(GetProcessHandleCount(GetCurrentProcess(), &handlesBefore) != FALSE);
#endif
        bool escaped = false;
        bool valid = true;
        {
            std::vector<uint64_t> state;
            int32_t acquired = -99;
#if defined(_WIN32) && defined(_DEBUG) && !defined(SYSTEM_LEASE_NO_HEAP)
            s_leaseRemaining = position;
            s_leaseRejected = 0;
            const _CRT_ALLOC_HOOK old = _CrtSetAllocHook(LeaseMemoryHook);
#endif
            try
            {
                acquired = CSystem::acquireProcessLease(name, false, 0, state);
            }
            catch (...)
            {
                escaped = true;
            }
#if defined(_WIN32) && defined(_DEBUG) && !defined(SYSTEM_LEASE_NO_HEAP)
            _CrtSetAllocHook(old);
#endif
            if (acquired == 1)
            {
                ++successes;
                valid = state.size() == 3 && !CSystem::processLeaseStopRequested(state) &&
                    CSystem::setProcessLeaseReady(state, true) && CSystem::isProcessLeaseReady(name, CSystem::currentProcessPid());
                // 重复使用同一个输出容器是非法输入，必须保留已取得租约，不改变ready。
                valid = valid && CSystem::acquireProcessLease(name, false, 0, state) == -1 &&
                    state.size() == 3 && CSystem::isProcessLeaseReady(name, CSystem::currentProcessPid());
                valid = valid && CSystem::setProcessLeaseReady(state, false) &&
                    !CSystem::isProcessLeaseReady(name, CSystem::currentProcessPid()) &&
                    CSystem::setProcessLeaseReady(state, true);
            }
            else
            {
                ++failures;
                valid = acquired == -1 && state.empty() && !CSystem::isProcessLeaseReady(name, CSystem::currentProcessPid());
            }
#if defined(_WIN32) && defined(_DEBUG) && !defined(SYSTEM_LEASE_NO_HEAP)
            s_leaseRemaining = 0;
            s_leaseRejected = 0;
            const _CRT_ALLOC_HOOK cleanupHook = _CrtSetAllocHook(LeaseMemoryHook);
#endif
            CSystem::releaseProcessLease(state);
            CSystem::releaseProcessLease(state);
#if defined(_WIN32) && defined(_DEBUG) && !defined(SYSTEM_LEASE_NO_HEAP)
            _CrtSetAllocHook(cleanupHook);
            valid = valid && s_leaseRejected == 0;
#endif
            valid = valid && state.empty() && !CSystem::isProcessLeaseReady(name, CSystem::currentProcessPid());
            valid = valid && CSystem::acquireProcessLease(name, false, 0, state) == 1;
            CSystem::releaseProcessLease(state);
        }
#if defined(_WIN32) && defined(_DEBUG) && !defined(SYSTEM_LEASE_NO_HEAP)
        DWORD handlesAfter = 0;
        LEASE_CHECK(GetProcessHandleCount(GetCurrentProcess(), &handlesAfter) != FALSE);
        if (handlesBefore != handlesAfter)
        {
            std::fprintf(stderr, "lease position=%u process handles before=%lu after=%lu\n", position, handlesBefore, handlesAfter);
        }
        LEASE_CHECK(handlesBefore == handlesAfter);
        _CrtMemState after = {};
        _CrtMemCheckpoint(&after);
        LEASE_CHECK(before.lCounts[_NORMAL_BLOCK] == after.lCounts[_NORMAL_BLOCK] && before.lSizes[_NORMAL_BLOCK] == after.lSizes[_NORMAL_BLOCK]);
#endif
#ifndef _WIN32
        // POSIX 保持锁文件 inode 稳定；测试名独占且句柄已释放，此时清理这两个已知路径。
        valid = CSystem::deleteFile(("/tmp/xyls." + name + ".lease").c_str()) && valid;
        valid = CSystem::deleteFile(("/tmp/xyls." + name + ".ready." + std::to_string(CSystem::currentProcessPid())).c_str()) && valid;
#endif
        LEASE_CHECK(!escaped && valid);
    }
#if defined(_WIN32) && defined(_DEBUG) && !defined(SYSTEM_LEASE_NO_HEAP)
    LEASE_CHECK(failures != 0 && successes != 0);
#else
    LEASE_CHECK(failures == 0 && successes == 32);
#endif
    // 独立验证竞争，线程启动和 CRT 线程状态的延迟清理不进入故障注入的资源差值。
    const std::string contest = prefix + ".contest";
    std::vector<uint64_t> owner;
    LEASE_CHECK(CSystem::acquireProcessLease(contest, false, 0, owner) == 1);
    const uint32_t ownerPid = CSystem::currentProcessPid();
    std::vector<uint64_t> duplicate;
    const bool announced = CSystem::setProcessLeaseReady(owner, true);
    const int32_t otherSlot = CSystem::acquireProcessLease(contest, false, 0, duplicate, "other");
    const bool oneReadyOwner = otherSlot == -1 && duplicate.empty() && CSystem::isProcessLeaseReady(contest, ownerPid);
    CSystem::releaseProcessLease(duplicate);
    const int32_t repeated = CSystem::acquireProcessLease(contest, false, 0, duplicate);
    const bool kept = announced && repeated == 0 && duplicate.empty() &&
        CSystem::isProcessLeaseReady(contest, ownerPid) && CSystem::processLeaseStopState(owner) == 0 &&
        !CSystem::processLeaseStopRequested(owner) && CSystem::processLeaseStopState(duplicate) == -1 &&
        CSystem::processLeaseStopRequested(duplicate);
    CSystem::releaseProcessLease(duplicate);
    const int32_t replaced = CSystem::acquireProcessLease(contest, true, 0, duplicate);
    const bool stopped = replaced == -1 && duplicate.empty() &&
        CSystem::isProcessLeaseReady(contest, ownerPid) && CSystem::processLeaseStopState(owner) == 1 &&
        CSystem::processLeaseStopRequested(owner);
    CSystem::releaseProcessLease(duplicate);
#ifdef _WIN32
    // 原持有者仍保有本轮隔离租约。正的超时至少跨过一个 20 毫秒检查周期，再检查较短的余量。
    LARGE_INTEGER frequency = {}, begin = {}, end = {};
    const bool measured = QueryPerformanceFrequency(&frequency) && QueryPerformanceCounter(&begin);
    const int32_t timedOut = CSystem::acquireProcessLease(contest, true, 45, duplicate);
    const bool waited = measured && QueryPerformanceCounter(&end) &&
        (end.QuadPart - begin.QuadPart) * 1000 >= 45 * frequency.QuadPart;
    const bool keptOwner = timedOut == -1 && duplicate.empty() && CSystem::processLeaseStopState(owner) == 1;
    CSystem::releaseProcessLease(duplicate);
#endif
    if (!kept || !stopped)
    {
        std::fprintf(stderr, "lease reentry: acquire=%d replace=%d kept=%d stop=%d\n", repeated, replaced, kept, stopped);
    }
    const bool competing = RunSystemWorkers(1, [&](size_t) -> bool {
        std::vector<uint64_t> another;
        const int32_t result = CSystem::acquireProcessLease(contest, false, 0, another);
        CSystem::releaseProcessLease(another);
        return result == 0;
    });
    CSystem::releaseProcessLease(owner);
    const bool renewed = CSystem::acquireProcessLease(contest, false, 0, owner) == 1 &&
        !CSystem::isProcessLeaseReady(contest, ownerPid) && !CSystem::processLeaseStopRequested(owner);
    CSystem::releaseProcessLease(owner);
    // 原线程和替换线程各自释放自己取得的租约。先确认原租约就绪，再测试真实的停止与交接。
    std::atomic<bool> prepared(false);
    const bool transferred = RunSystemWorkers(2, [&](size_t index) -> bool {
        std::vector<uint64_t> state;
        const auto release = [](std::vector<uint64_t>* owned) { CSystem::releaseProcessLease(*owned); };
        std::unique_ptr<std::vector<uint64_t>, decltype(release)> guard(&state, release);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        if (index == 0)
        {
            if (CSystem::acquireProcessLease(contest, false, 0, state) != 1 || !CSystem::setProcessLeaseReady(state, true))
            {
                return false;
            }
            prepared.store(true);
            while (!CSystem::processLeaseStopRequested(state) && std::chrono::steady_clock::now() < deadline)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return CSystem::processLeaseStopRequested(state);
        }
        while (!prepared.load() && std::chrono::steady_clock::now() < deadline)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return prepared.load() && CSystem::isProcessLeaseReady(contest, ownerPid) &&
            CSystem::acquireProcessLease(contest, true, 5000, state) == 1 && !CSystem::processLeaseStopRequested(state) &&
            !CSystem::isProcessLeaseReady(contest, ownerPid) && CSystem::setProcessLeaseReady(state, true) &&
            CSystem::isProcessLeaseReady(contest, ownerPid);
    });
#ifndef _WIN32
    LEASE_CHECK(CSystem::deleteFile(("/tmp/xyls." + contest + ".lease").c_str()));
    LEASE_CHECK(CSystem::deleteFile(("/tmp/xyls." + contest + ".ready." + std::to_string(CSystem::currentProcessPid())).c_str()));
#endif
#ifdef _WIN32
    // 仅观察到同名内核对象，不表示已有租约。模拟另一调用者尚持有句柄的交接窗口。
    const std::string objectName = "Global\\xyls." + contest + ".owner";
    std::unique_ptr<void, decltype(&::CloseHandle)> reference(::CreateMutexA(nullptr, FALSE, objectName.c_str()), &::CloseHandle);
    const bool available = reference && CSystem::acquireProcessLease(contest, false, 0, owner) == 1;
    CSystem::releaseProcessLease(owner);
    LEASE_CHECK(available);
#else
    LEASE_CHECK(CSystem::deleteFile(("/tmp/xyls." + contest + ".test.other.lease").c_str()));
#endif
    LEASE_CHECK(oneReadyOwner && kept && stopped && competing && renewed && transferred && owner.empty());
#ifdef _WIN32
    LEASE_CHECK(waited && keptOwner);
#endif
    std::printf("System lease positions=32 failed=%u acquired=%u checks=%u PASS\n", failures, successes, checks);
    return true;
#undef LEASE_CHECK

}

#endif