#include "LockFreeQueueTestTool.h"
#include "LockFreeQueueTestEnvironment.h"
#include "LockFreeQueueTestWhitebox.h"
#include "LockFreeQueueTestRunner.h"
#include "LockFreeQueueTestResults.h"
#include "../../CSystem/CSystem/src/CSystem.h"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <functional>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#ifdef _WIN32
#include "LockFreeQueueTestClock.h"
#include <bcrypt.h>
#include <cwchar>
#pragma comment(lib, "bcrypt.lib")
#elif defined(__APPLE__)
#include <CommonCrypto/CommonDigest.h>
#else
#include <openssl/sha.h>
#endif

LockFreeQueueTestTool::LockFreeQueueTestTool(int32_t argc, char** argv) :
m_command(argc > 1 ? argv[1] : "help")
{
    const std::set<std::string> flags = {"matrix", "consumers", "projects", "resume",
        "build-only", "prepare-only", "measure-only", "plan"};
    const std::set<std::string> values = {"root", "source", "output", "batch", "cases", "arch",
        "configuration", "repeat", "stress-seconds", "peer-snapshot-dir", "vcvars",
        "calls", "rounds",
        "allocation-rounds", "affinity", "items", "producers", "modes", "duration-ms", "masks",
        "capacities", "suite", "profiles"};
    for (int32_t i = 2; i < argc; ++i)
    {
        std::string key(argv[i]);
        if (key.compare(0, 2, "--") != 0)
        {
            throw std::runtime_error("Expected --option, got " + key);
        }
        key = key.substr(2);
        if (m_options.count(key))
        {
            throw std::runtime_error("Duplicate option: " + key);
        }
        if (flags.count(key))
        {
            m_options[key] = "true";
        }
        else if (values.count(key) && i + 1 < argc && argv[i + 1][0] != 0 &&
            std::string(argv[i + 1]).compare(0, 2, "--") != 0)
        {
            m_options[key] = argv[++i];
        }
        else
        {
            throw std::runtime_error("Unknown option or missing value: " + key);
        }
    }
    std::set<std::string> permitted = {"root"};
    if (m_command == "whitebox")
    {
        permitted.insert("source");
        permitted.insert("output");
    }
    else if (m_command == "self-test" || m_command == "summarize")
    {
        permitted.insert("batch");
    }
    else if (m_command != "help" && m_command != "--help")
    {
        permitted.insert({"source", "batch", "arch", "vcvars", "affinity", "resume", "plan", "build-only", "prepare-only", "measure-only"});
        if (m_command == "tests")
        {
            if (flag("matrix") && (m_options.count("arch") || m_options.count("configuration")))
            {
                throw std::runtime_error("--matrix cannot be combined with --arch or --configuration");
            }
            permitted.insert({"cases", "configuration", "matrix", "consumers", "projects", "repeat", "stress-seconds", "peer-snapshot-dir"});
        }
        else
        {
            permitted.insert("rounds");
            if (m_command == "performance")
            {
                permitted.insert({"calls", "allocation-rounds", "suite", "profiles"});
            }
            else if (m_command == "scheduling")
            {
                permitted.insert({"duration-ms", "masks", "modes", "capacities", "producers"});
            }
            else if (m_command == "shared-ptr")
            {
                permitted.insert({"items", "producers", "modes"});
            }
        }
    }
    for (std::map<std::string, std::string>::const_iterator it = m_options.begin(); it != m_options.end(); ++it)
    {
        if (!permitted.count(it->first))
        {
            throw std::runtime_error("Option does not apply to " + m_command + ": " + it->first);
        }
    }
    m_root = path(option("root", parent(parent(parent(parent(__FILE__))))));
    if (!exists(join(m_root, "src/LockFreeQueueTest/LockFreeQueueTest/whitebox-patches.json")))
    {
        throw std::runtime_error("Cannot locate checkout; pass --root");
    }
}

std::string LockFreeQueueTestTool::option(const std::string& key, const std::string& fallback) const
{
    std::map<std::string, std::string>::const_iterator found = m_options.find(key);
    return found == m_options.end() ? fallback : found->second;
}

std::vector<std::string> LockFreeQueueTestTool::list(const std::string& key, const std::string& fallback) const
{
    std::vector<std::string> result = split(option(key, fallback), ',');
    // Windows 文件名默认不区分大小写。调度掩码按数值判重，原始拼写保留给计划及续跑核对。
    std::set<std::string> unique;
    for (size_t i = 0; i < result.size(); ++i)
    {
        const std::string normalized = key == "masks" ?
            std::to_string(LockFreeQueueTestRunner::cpuMask(result[i])) : result[i];
        if (normalized.empty() || !unique.insert(normalized).second)
        {
            throw std::runtime_error("Empty or duplicate selection: " + key);
        }
    }
    return result;
}

int32_t LockFreeQueueTestTool::number(const std::string& key, int32_t fallback, int32_t low, int32_t high) const
{
    std::string text = option(key, integer(fallback));
    if (text.empty() || text.find_first_not_of("0123456789") != std::string::npos)
    {
        throw std::runtime_error("Expected decimal integer: " + key);
    }
    double value = std::strtod(text.c_str(), nullptr);
    if (value < low || value > high)
    {
        throw std::runtime_error("Integer out of range: " + key);
    }
    return static_cast<int32_t>(value);
}

bool LockFreeQueueTestTool::flag(const std::string& key) const
{
    return option(key) == "true";
}

std::string LockFreeQueueTestTool::root() const
{
    return m_root;
}

std::string LockFreeQueueTestTool::tests() const
{
    return join(m_root, "src/LockFreeQueueTest/LockFreeQueueTest");
}

std::string LockFreeQueueTestTool::source() const
{
    const std::string local = join(m_root, "src/LockFreeQueue/LockFreeQueue/src");
    if (option("source").empty())
    {
        return local;
    }
    // 只验证当前版本。SDK 缺头或与工作区实现不一致时禁止混用。
    const std::string selected = path(option("source"));
    const std::vector<std::string> files = sources(local);
    for (size_t i = 0; i < files.size(); ++i)
    {
        const std::string file = name(files[i]);
        if (file == "LockFreeQueue.cpp" || file == "LockFreeQueueMacroDll.h" || file == "LockFreeQueueMacroLib.h")
        {
            continue;
        }
        const std::string header = join(selected, file);
        const std::string actual = exists(header) ? plain(read(header)) : std::string();
        // 发布脚本将本次所选的导入或静态宏重命名为 Macro.h。
        const bool selectedMacro = file == "LockFreeQueueMacro.h" &&
            (actual == plain(read(join(local, "LockFreeQueueMacroLib.h"))) ||
            actual == plain(read(join(local, "LockFreeQueueMacroDll.h"))));
        if (actual.empty() || (!selectedMacro && plain(read(files[i])) != actual))
        {
            throw std::runtime_error("Current SDK header missing or mismatched: " + file);
        }
    }
    return selected;
}

std::string LockFreeQueueTestTool::batch() const
{
    std::string temporary = join(m_root, "src/temp/LockFreeQueueTest");
    std::string value = option("batch");
    if (value.empty())
    {
        throw std::runtime_error("Supply a unique --batch below src/temp/LockFreeQueueTest");
    }
    std::string output = path(join(temporary, value), false);
    inside(output, temporary);
    return output;
}

std::string LockFreeQueueTestTool::join(const std::string& base, const std::string& file)
{
    return CSystem::joinPath(base, file);
}

std::string LockFreeQueueTestTool::parent(const std::string& value)
{
    std::string result(value);
    while (!result.empty() && (result.back() == '/' || result.back() == '\\'))
    {
        result.pop_back();
    }
    size_t position = result.find_last_of("/\\");
    return position == std::string::npos ? "." : result.substr(0, position);
}

std::string LockFreeQueueTestTool::name(const std::string& value)
{
    return CSystem::GetName(value, 1);
}

std::string LockFreeQueueTestTool::path(const std::string& value, bool existing)
{
    std::string result = CSystem::canonicalPathUtf8(value, existing);
    if (result.empty())
    {
        throw std::runtime_error("Invalid path: " + value);
    }
    return result;
}

bool LockFreeQueueTestTool::exists(const std::string& value)
{
    return !CSystem::canonicalPathUtf8(value, true).empty();
}

void LockFreeQueueTestTool::directory(const std::string& value)
{
    if (!CSystem::createDirectoriesUtf8(value))
    {
        throw std::runtime_error("Cannot create directory: " + value);
    }
}

void LockFreeQueueTestTool::inside(const std::string& value, const std::string& allowed)
{
    std::string current = path(value, false), base = path(allowed, false);
    if (!CSystem::isPathWithin(current, base, false))
    {
        throw std::runtime_error("Output escapes test temp: " + value);
    }
    // Resolve every existing ancestor too, so a junction cannot redirect the output.
    while (!exists(current) && current != parent(current))
    {
        current = parent(current);
    }
    std::string actual = path(current);
    std::string lexical = path(current, false);
    if (actual != lexical)
    {
        throw std::runtime_error("Output ancestor resolves through a link: " + current);
    }
}

std::vector<std::string> LockFreeQueueTestTool::sources(const std::string& directoryName)
{
#ifdef _WIN32
    // CSystem's legacy finder is recursive/ANSI. Whitebox inputs require one UTF8 directory,
    // with reparse entries rejected; keep that narrower test-input policy here.
    std::string pattern = join(directoryName, "*");
    int32_t count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, pattern.c_str(), -1, nullptr, 0);
    if (!count)
    {
        throw std::runtime_error("Invalid source directory encoding");
    }
    std::vector<wchar_t> wide(count);
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, pattern.c_str(), -1, wide.data(), count);
    WIN32_FIND_DATAW entry = {};
    HANDLE search = FindFirstFileW(wide.data(), &entry);
    if (search == INVALID_HANDLE_VALUE)
    {
        throw std::runtime_error("Cannot list source directory: " + directoryName);
    }
    std::vector<std::string> result;
    try
    {
        do
        {
            if (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            {
                continue;
            }
            int32_t size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, entry.cFileName, -1, nullptr, 0, nullptr, nullptr);
            if (!size)
            {
                throw std::runtime_error("Invalid source filename");
            }
            std::vector<char> utf8(size);
            WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, entry.cFileName, -1, utf8.data(), size, nullptr, nullptr);
            std::string filename(utf8.data()), suffix = filename.substr(filename.find_last_of('.') == std::string::npos ? filename.size() : filename.find_last_of('.'));
            if (suffix != ".h" && suffix != ".inl" && suffix != ".cpp")
            {
                continue;
            }
            if (entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
            {
                throw std::runtime_error("Source entry is a reparse point");
            }
            result.push_back(join(directoryName, filename));
        }
        while (FindNextFileW(search, &entry));
        if (GetLastError() != ERROR_NO_MORE_FILES)
        {
            throw std::runtime_error("Incomplete source directory listing");
        }
    }
    catch (...)
    {
        FindClose(search);
        throw;
    }
    FindClose(search);
#else
    std::vector<std::string> all = CSystem::findFilePath(directoryName, 2, "h.inl.cpp");
    std::vector<std::string> result;
    std::string base = path(directoryName);
    for (size_t i = 0; i < all.size(); ++i)
    {
        if (path(parent(all[i])) == base)
        {
            result.push_back(all[i]);
        }
    }
#endif
    std::sort(result.begin(), result.end());
    return result;
}

std::string LockFreeQueueTestTool::read(const std::string& file)
{
    intptr_t handle = CSystem::openFileHandle(file.c_str(), 1);
    if (handle == -1)
    {
        throw std::runtime_error("Cannot open input: " + file);
    }
    std::string data;
    try
    {
        uint64_t size = 0;
        if (!CSystem::fileHandleSize(handle, &size) || size > kMaxFileBytes)
        {
            throw std::runtime_error("Input is unreadable or exceeds 256MiB: " + file);
        }
        data.resize(static_cast<size_t>(size));
        for (uint64_t offset = 0; offset < size;)
        {
            uint32_t count = static_cast<uint32_t>((std::min)(uint64_t(16 * 1024 * 1024), size - offset)), received = 0;
            if (!CSystem::readFileHandle(handle, offset, reinterpret_cast<uint8_t*>(&data[static_cast<size_t>(offset)]), count, &received) || received != count)
            {
                throw std::runtime_error("Incomplete input: " + file);
            }
            offset += count;
        }
    }
    catch (...)
    {
        CSystem::closeFileHandle(&handle);
        throw;
    }
    if (!CSystem::closeFileHandle(&handle))
    {
        throw std::runtime_error("Input close failed: " + file);
    }
    return data;
}

void LockFreeQueueTestTool::write(const std::string& file, const std::string& data)
{
    if (data.size() > kMaxFileBytes)
    {
        throw std::runtime_error("Output exceeds 256 MiB. Split the batch: " + file);
    }
    directory(parent(file));
    intptr_t handle = CSystem::openFileHandle(file.c_str(), exists(file) ? 3 : 2);
    if (handle == -1)
    {
        throw std::runtime_error("Cannot open output: " + file);
    }
    bool valid = CSystem::resizeFileHandle(handle, data.size());
    for (size_t offset = 0; valid && offset < data.size();)
    {
        uint32_t count = static_cast<uint32_t>((std::min)(size_t(16 * 1024 * 1024), data.size() - offset));
        valid = CSystem::writeFileHandle(handle, offset, reinterpret_cast<const uint8_t*>(data.data() + offset), count);
        offset += count;
    }
    valid = CSystem::flushFileHandle(handle) && valid;
    valid = CSystem::closeFileHandle(&handle) && valid;
    if (!valid || read(file) != data)
    {
        throw std::runtime_error("Write verification failed: " + file);
    }
}

std::string LockFreeQueueTestTool::plain(const std::string& data)
{
    std::string result;
    size_t begin = data.compare(0, 3, "\xef\xbb\xbf") == 0 ? 3 : 0;
    for (size_t i = begin; i < data.size(); ++i)
    {
        if (data[i] == '\r')
        {
            result += '\n';
            if (i + 1 < data.size() && data[i + 1] == '\n')
            {
                ++i;
            }
        }
        else
        {
            result += data[i];
        }
    }
    return result;
}

std::string LockFreeQueueTestTool::compiled(const std::string& text)
{
    std::string result("\xef\xbb\xbf"), normalized = plain(text);
    for (size_t i = 0; i < normalized.size(); ++i)
    {
        if (normalized[i] == '\n')
        {
            result += '\r';
        }
        result += normalized[i];
    }
    return result;
}

std::string LockFreeQueueTestTool::digest(const std::string& data)
{
    unsigned char hash[32] = {};
#ifdef _WIN32
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE object = nullptr;
    NTSTATUS code = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0);
    if (code >= 0)
    {
        code = BCryptCreateHash(algorithm, &object, nullptr, 0, nullptr, 0, 0);
    }
    if (code >= 0 && data.size() <= (std::numeric_limits<ULONG>::max)())
    {
        code = BCryptHashData(object, reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())), static_cast<ULONG>(data.size()), 0);
    }
    else if (code >= 0)
    {
        code = -1;
    }
    if (code >= 0)
    {
        code = BCryptFinishHash(object, hash, sizeof(hash), 0);
    }
    if (object)
    {
        BCryptDestroyHash(object);
    }
    if (algorithm)
    {
        BCryptCloseAlgorithmProvider(algorithm, 0);
    }
    if (code < 0)
    {
        throw std::runtime_error("SHA256 failed");
    }
#elif defined(__APPLE__)
    if (data.size() > (std::numeric_limits<CC_LONG>::max)() || !CC_SHA256(data.data(), static_cast<CC_LONG>(data.size()), hash))
    {
        throw std::runtime_error("SHA256 failed");
    }
#else
    if (!SHA256(reinterpret_cast<const unsigned char*>(data.data()), data.size(), hash))
    {
        throw std::runtime_error("SHA256 failed");
    }
#endif
    std::ostringstream output;
    for (size_t i = 0; i < sizeof(hash); ++i)
    {
        output << std::hex << std::setfill('0') << std::setw(2) << static_cast<int32_t>(hash[i]);
    }
    return output.str();
}

Json::Value LockFreeQueueTestTool::load(const std::string& file)
{
    Json::Value result;
    Json::Reader reader;
    if (!reader.parse(plain(read(file)), result, false))
    {
        throw std::runtime_error("Invalid JSON: " + file);
    }
    return result;
}

void LockFreeQueueTestTool::save(const std::string& file, const Json::Value& value)
{
    write(file, Json::StyledWriter().write(value));
}

std::string LockFreeQueueTestTool::replaceOnce(const std::string& text, const std::string& before, const std::string& after)
{
    size_t pos = text.find(before);
    if (before.empty() || pos == std::string::npos || text.find(before, pos + before.size()) != std::string::npos)
    {
        throw std::runtime_error("Patch context must occur exactly once: " + before.substr(0, 100));
    }
    std::string result(text);
    result.replace(pos, before.size(), after);
    return result;
}

std::vector<std::string> LockFreeQueueTestTool::split(const std::string& text, char delimiter)
{
    std::vector<std::string> result;
    size_t begin = 0, end = 0;
    while ((end = text.find(delimiter, begin)) != std::string::npos)
    {
        result.push_back(text.substr(begin, end - begin));
        begin = end + 1;
    }
    result.push_back(text.substr(begin));
    return result;
}

std::string LockFreeQueueTestTool::integer(int64_t value)
{
    std::ostringstream stream;
    stream << value;
    return stream.str();
}

std::string LockFreeQueueTestTool::executable()
{
    return CSystem::currentExecutablePathUtf8();
}

std::string LockFreeQueueTestTool::quote(const std::string& value)
{
    if (value.find_first_of("\r\n\"%!") != std::string::npos)
    {
        throw std::runtime_error("Unsafe cmd argument: " + value);
    }
    std::string result = "\"" + value;
    for (size_t i = value.size(); i && value[i - 1] == '\\'; --i)
    {
        result += '\\';
    }
    return result + "\"";
}

#ifdef _WIN32
/** 计算宿主剩余等待时间，按毫秒向上取整，避免截断亚毫秒尾数或误用无限等待
@param [in] limit 从启动前开始计时的纳秒预算
@param [in] elapsed 宿主已观察到的耗时，单位为纳秒
@return 0 表示观察窗口已结束，正数表示单次可等待的毫秒数
*/
static DWORD remainingProcessWait(uint64_t limit, uint64_t elapsed)
{
    if (elapsed >= limit)
    {
        return 0;
    }
    return static_cast<DWORD>((std::min)((limit - elapsed + 999999ULL) / 1000000ULL, uint64_t(INFINITE - 1)));
}
#endif

Json::Value LockFreeQueueTestTool::process(const std::vector<std::string>& command, const std::string& cwd,
    const std::string& log, int32_t timeoutSeconds)
{
#ifdef _WIN32
    if (command.empty())
    {
        throw std::runtime_error("Empty command");
    }
    directory(parent(log));
    std::vector<std::string> arguments(command.begin() + 1, command.end());
    uint32_t pid = 0;
    uint64_t monitor = 0;
    const uint64_t limit = timeoutSeconds > 0 ? static_cast<uint64_t>(timeoutSeconds) * 1000000000ULL : 0;
    const uint64_t begin = LockFreeQueueRawTicks();
    uint32_t error = CSystem::startCapturedProcess(command[0], arguments, log, pid, monitor);
    if (error)
    {
        Json::Value result;
        result["not_run"] = "Child launch failed " + integer(error) + ": " + command[0];
        result["validated_exit"] = 1;
        result["seconds"] = 0.0;
        return result;
    }
    // 编译适配器必须等到加入本次作业才能创建后代。用子进程 PID 区分外层已有作业。
    const bool script = command.size() == 3 && command[1] == "run-script";
    wchar_t jobName[64] = {};
    if (script)
    {
        swprintf_s(jobName, 64, L"Local\\LockFreeQueueTestTool-%lu", static_cast<unsigned long>(pid));
    }
    HANDLE job = CreateJobObjectW(nullptr, script ? jobName : nullptr);
    const bool alreadyExists = script && GetLastError() == ERROR_ALREADY_EXISTS;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    HANDLE child = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(monitor));
    // 自检让无后代的短进程先退出，再走加入失败分支。普通测试可能在宿主调度前就结束。
    const bool exitedInSelfTest = command.size() == 2 && command[1] == "self-test-quick-exit" &&
        WaitForSingleObject(child, 3000) == WAIT_OBJECT_0;
    // 仅当无后代的测试已确认退出时才允许未加入作业，退出码及日志仍按真实结果核验。
    // 编译适配器会创建后代，必须始终加入本次作业。
    if (!job || alreadyExists || !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) ||
        ((exitedInSelfTest || !AssignProcessToJobObject(job, child)) &&
            (script || WaitForSingleObject(child, 0) != WAIT_OBJECT_0)))
    {
        if (job)
        {
            CloseHandle(job);
        }
        TerminateProcess(child, 125);
        CSystem::closeProcessMonitor(monitor);
        throw std::runtime_error("Cannot establish child-process cleanup boundary");
    }
    // 截止时间针对宿主观察窗口，含创建进程、建立作业和等到退出信号。
    // 信号返回后再次校时，避免将最后不足一毫秒的向上取整计入可用预算。
    uint64_t elapsed = LockFreeQueueElapsed(begin);
    DWORD state = WAIT_TIMEOUT;
    while (state == WAIT_TIMEOUT && elapsed < limit)
    {
        state = WaitForSingleObject(child, remainingProcessWait(limit, elapsed));
        elapsed = LockFreeQueueElapsed(begin);
    }
    const bool timeout = elapsed >= limit;
    int32_t code = 0;
    if (timeout)
    {
        TerminateJobObject(job, 124);
        WaitForSingleObject(child, 5000);
        code = 124;
    }
    else if (state != WAIT_OBJECT_0 || CSystem::pollProcessMonitor(monitor, code) != 1)
    {
        code = 125;
    }
    CSystem::closeProcessMonitor(monitor);
    CloseHandle(job);
    Json::Value result;
    result["exit"] = code;
    result["seconds"] = elapsed / 1000000000.0;
    result["timeout"] = timeout;
    // CSystem launches in the executable directory. cwd is the workload's
    // logical directory (build scripts explicitly cd there), not a launch option.
    result["cwd"] = cwd;
    result["launch_cwd"] = path(parent(command[0]));
    result["log"] = log;
    for (size_t i = 0; i < command.size(); ++i)
    {
        result["command"].append(command[i]);
    }
    return result;
#else
    (void)command;
    (void)cwd;
    (void)log;
    (void)timeoutSeconds;
    throw std::runtime_error("The VS2013 host matrix requires Windows. Use native CMake/CTest on other hosts.");
#endif
}

uint64_t LockFreeQueueTestTool::affinity()
{
#ifdef _WIN32
    DWORD_PTR actual = 0, system = 0;
    if (!GetProcessAffinityMask(GetCurrentProcess(), &actual, &system))
    {
        throw std::runtime_error("Get affinity failed");
    }
    return actual;
#else
    return 0;
#endif
}

void LockFreeQueueTestTool::affinity(uint64_t mask)
{
#ifdef _WIN32
    DWORD_PTR actual = 0, system = 0;
    if (!GetProcessAffinityMask(GetCurrentProcess(), &actual, &system) || !mask || (mask & system) != mask ||
        !SetProcessAffinityMask(GetCurrentProcess(), static_cast<DWORD_PTR>(mask)))
    {
        throw std::runtime_error("Unavailable CPU affinity");
    }
    if (affinity() != mask)
    {
        throw std::runtime_error("Affinity verification failed");
    }
#else
    (void)mask;
    throw std::runtime_error("Affinity matrix is Windows-only");
#endif
}

int32_t LockFreeQueueTestTool::run()
{
    if (m_command == "help" || m_command == "--help")
    {
        std::cout << "QueueTest C++ host: whitebox | tests | performance | scheduling | shared-ptr | summarize | self-test\n"
            "All outputs: --batch NAME under src/temp/LockFreeQueueTest. Lists use commas.\n"
            "tests --cases all|instant|stress|1,3-8 --matrix --consumers --projects\n"
            "whitebox --source DIR --output PRIVATE_TEMP_DIR\n"
            "--arch both|x64|Win32 --rounds N --plan (validate/list matrix without measuring)\n"
            "--prepare-only then --measure-only --resume freezes source and binary identities.\n"
            "See LockFreeQueueTest.h for all cases, defaults and interpretation.\n";
        return 0;
    }
    if (m_command == "whitebox")
    {
        LockFreeQueueTestWhitebox::prepare(*this, source(), option("output"));
        return 0;
    }
    if (m_command == "self-test")
    {
        selfTest();
        return 0;
    }
    LockFreeQueueTestRunner runner(*this);
    return runner.run(m_command);
}

/** Execute this isolated test program and report failure through its exit code
@param [in] argc Number of command-line arguments including the program name
@param [in] argv Argument array borrowed until main returns
@return Zero on success; nonzero for invalid arguments or failed verification
*/
int main(int argc, char** argv)
{
    try
    {
        std::vector<std::string> utf8Arguments;
        if (!CSystem::commandArguments(argc, argv, utf8Arguments))
        {
            std::cerr << "HARNESS_FAIL Invalid command-line encoding" << std::endl;
            return 1;
        }
        utf8Arguments.insert(utf8Arguments.begin(), LockFreeQueueTestTool::executable());
        std::vector<char*> pointers;
        for (size_t i = 0; i < utf8Arguments.size(); ++i)
        {
            pointers.push_back(const_cast<char*>(utf8Arguments[i].c_str()));
        }
        argc = static_cast<int32_t>(pointers.size());
        argv = pointers.data();
#ifdef _WIN32
        if (argc == 3 && std::string(argv[1]) == "run-script")
        {
            // CSystem intentionally quotes every argv element; cmd.exe does not use CRT argv parsing.
            // Keep this compiler-only adapter in the host test tool. Scripts are generated and hashed.
            try
            {
                wchar_t jobName[64] = {};
                swprintf_s(jobName, 64, L"Local\\LockFreeQueueTestTool-%lu", GetCurrentProcessId());
                BOOL assigned = FALSE;
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
                while (!assigned && std::chrono::steady_clock::now() < deadline)
                {
                    HANDLE job = OpenJobObjectW(JOB_OBJECT_QUERY, FALSE, jobName);
                    if (job)
                    {
                        const BOOL queried = IsProcessInJob(GetCurrentProcess(), job, &assigned);
                        CloseHandle(job);
                        if (!queried)
                        {
                            throw std::runtime_error("Cannot verify compiler job");
                        }
                    }
                    if (!assigned)
                    {
                        CSystem::Sleep(1);
                    }
                }
                if (!assigned)
                {
                    throw std::runtime_error("Compiler adapter was not assigned to its job");
                }
                std::string command = "call " + LockFreeQueueTestTool::quote(argv[2]);
                int32_t count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, command.c_str(), -1, nullptr, 0);
                if (!count)
                {
                    throw std::runtime_error("Compiler script path is not UTF8");
                }
                std::vector<wchar_t> wide(count);
                if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, command.c_str(), -1, wide.data(), count))
                {
                    throw std::runtime_error("Compiler script path conversion failed");
                }
                return _wsystem(wide.data());
            }
            catch (const std::exception& error)
            {
                std::cerr << error.what() << std::endl;
                return 1;
            }
        }
#endif
        if (argc == 2 && std::string(argv[1]) == "self-test-quick-exit")
        {
            std::cout << "QUICK_EXIT" << std::endl;
            return 37;
        }
        if (argc == 2 && std::string(argv[1]) == "self-test-child")
        {
#ifdef _WIN32
            std::cout << "CHILD_PID=" << GetCurrentProcessId() << std::endl;
#endif
            std::cout << "CHILD_CWD=" << LockFreeQueueTestTool::path(".") << std::endl;
            CSystem::Sleep(5000);
            return 0;
        }
        return LockFreeQueueTestTool(argc, argv).run();
    }
    catch (const std::exception& error)
    {
        std::cerr << "HARNESS_FAIL " << error.what() << std::endl;
        return 1;
    }
}

std::string LockFreeQueueTestTool::usageDemo(const std::string& source)
{
    std::vector<std::string> lines = split(plain(source), '\n');
    bool inside = false, complete = false;
    std::string result = "#include \"LockFreeQueueAPI.h\"\n";
    for (size_t i = 0; i < lines.size(); ++i)
    {
        if (lines[i] == "// BEGIN LOCKFREEQUEUE USAGE DEMO")
        {
            if (inside || complete)
            {
                throw std::runtime_error("Duplicate usage demo");
            }
            inside = true;
        }
        else if (lines[i] == "// END LOCKFREEQUEUE USAGE DEMO")
        {
            if (!inside)
            {
                throw std::runtime_error("Unexpected demo end");
            }
            inside = false;
            complete = true;
        }
        else if (inside && !lines[i].empty())
        {
            if (lines[i].compare(0, 2, "//") != 0)
            {
                throw std::runtime_error("Uncommented source inside demo");
            }
            result += lines[i].substr(2) + '\n';
        }
    }
    if (!complete || inside || result.find("int main(") == std::string::npos)
    {
        throw std::runtime_error("Incomplete usage demo");
    }
    return result;
}

void LockFreeQueueTestTool::selfTest() const
{
    int32_t checks = 0;
    /** Count an independent successful check or report its failure through main
    @param [in] condition Whether the independently expected condition holds
    @param [in] description Non-null failure label, borrowed for this call
    */
    const std::function<void(bool, const char*)> check = [&checks](bool condition, const char* description)
    {
        if (!condition)
        {
            throw std::runtime_error(std::string("Self-test failed: ") + description);
        }
        ++checks;
    };
    check(digest("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA256 known vector");
    check(digest("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "SHA256 empty vector");
    check(plain(compiled("a\nb")) == "a\nb", "BOM/CRLF round trip");
    // VS2013 may select std::string's iterator constructor for a two-literal
    // braced insert; exercise the actual command parser, including both pairs.
    std::vector<std::string> whiteboxArguments = {executable(), "whitebox", "--root", root(),
        "--source", source(), "--output", join(batch(), "cli-whitebox")};
    std::vector<char*> whiteboxPointers;
    for (size_t i = 0; i < whiteboxArguments.size(); ++i)
    {
        whiteboxPointers.push_back(&whiteboxArguments[i][0]);
    }
    LockFreeQueueTestTool whiteboxTool(static_cast<int32_t>(whiteboxPointers.size()), whiteboxPointers.data());
    const char* duplicateMasks[] = {"0x1,0X1", "1,01", "1,0x1", "0xA,0xa"};
    for (size_t i = 0; i < sizeof(duplicateMasks) / sizeof(duplicateMasks[0]); ++i)
    {
        bool refused = false;
        try
        {
            whiteboxTool.list("masks", duplicateMasks[i]);
        }
        catch (const std::runtime_error& error)
        {
            refused = std::string(error.what()) == "Empty or duplicate selection: masks";
        }
        check(refused, "equivalent CPU masks rejected before scheduling");
    }
    const std::vector<std::string> masks = whiteboxTool.list("masks", "01,0X2");
    check(masks.size() == 2 && masks[0] == "01" && masks[1] == "0X2", "distinct CPU masks preserve spelling and order");
    // 显式传入空值不能退回默认时长或默认源码路径。
    for (int32_t i = 0; i < 2; ++i)
    {
        char command[] = "tests", whitebox[] = "whitebox", duration[] = "--stress-seconds", sourceOption[] = "--source", empty[] = "";
        char* parameters[] = {whiteboxPointers[0], i ? command : whitebox, i ? duration : sourceOption, empty};
        bool refused = false;
        try
        {
            LockFreeQueueTestTool invalidValue(4, parameters);
        }
        catch (const std::runtime_error& error)
        {
            refused = std::string(error.what()).find("Unknown option or missing value:") == 0;
        }
        check(refused, "empty named value rejected");
    }
    check(whiteboxTool.option("source") == source() && whiteboxTool.option("output") == join(batch(), "cli-whitebox"), "whitebox CLI option pair");
    for (int32_t i = 0; i < 2; ++i)
    {
        std::string arguments[] = {executable(), "tests", "--matrix", i ? "--arch" : "--configuration", i ? "x64" : "Release"};
        char* parameters[] = {&arguments[0][0], &arguments[1][0], &arguments[2][0], &arguments[3][0], &arguments[4][0]};
        bool refused = false;
        try
        {
            LockFreeQueueTestTool invalidMatrix(5, parameters);
        }
        catch (const std::runtime_error& error)
        {
            refused = std::string(error.what()).find("--matrix cannot") == 0;
        }
        check(refused, "matrix and explicit configuration are mutually exclusive");
    }
    check(LockFreeQueueTestRunner::select("all").size() == 49, "registry count");
    check(LockFreeQueueTestRunner::select("instant").size() == 32, "instant registry");
    check(LockFreeQueueTestRunner::select("stress").size() == 17, "pressure registry");
    check(LockFreeQueueTestRunner::select("1,3-5,5").size() == 4, "range deduplication");
    check(LockFreeQueueTestRunner::select("1,24,24-25") == std::set<int32_t>({1, 25}),
        "retired ID is skipped in mixed selections");
    bool retired = false;
    check(LockFreeQueueTestRunner::select("23-25", &retired).size() == 2 && retired, "report skipped case");
    check(LockFreeQueueTestRunner::select("all", &retired).size() == 49 && !retired, "named set has no explicit skip");
    check(LockFreeQueueTestRunner::select("47").size() == 1, "retry contract registered");
    check(LockFreeQueueTestRunner::select("48-49").size() == 2, "new public contracts registered");
    check(usageDemo(read(join(source(), "LockFreeQueue.cpp"))).find("int main(") != std::string::npos, "public demo extracted");
    const char* invalid[] = {"", "0", "51", "24", "3-1", "1,,2", "1-2-3", "99999999999999", "x", "-1", "01", "1-02"};
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i)
    {
        bool rejected = false;
        try
        {
            LockFreeQueueTestRunner::select(invalid[i]);
        }
        catch (const std::exception&)
        {
            rejected = true;
        }
        check(rejected, "invalid selection rejected");
    }
    check(LockFreeQueueTestWhitebox::strip("a\n#ifdef LOCK_FREE_QUEUE_TESTING\n#if X\ntest\n#endif\n#else\nb\n#endif\nc") == "a\nb\nc", "nested reversible patch");
    std::vector<double> even = {1, 9, 3, 7}, odd = {9, 1, 3};
    check(LockFreeQueueTestResults::median(even) == 5 && even.front() == 1 && even.back() == 9, "even median and range");
    check(LockFreeQueueTestResults::median(odd) == 3 && odd.front() == 1 && odd.back() == 9, "odd median and range");
    check(std::string(LockFreeQueueTestResults::rangeEvidence(1, 2, 2, 3, 4, 6)) == "single_sample", "one sample cannot establish spread");
    check(std::string(LockFreeQueueTestResults::rangeEvidence(3, 2, 4, 3, 4, 6)) == "overlapping_ranges", "touching sample ranges overlap");
    check(std::string(LockFreeQueueTestResults::rangeEvidence(3, 1, 3, 3, 4, 6)) == "separate_ranges", "lower sample range is separate");
    check(std::string(LockFreeQueueTestResults::rangeEvidence(3, 7, 9, 3, 4, 6)) == "separate_ranges", "higher sample range is separate");
    Json::Value sample;
    sample["items"] = 100;
    sample["elapsed_ns"] = 100.0;
    LockFreeQueueTestResults::rates(sample, 100);
    check(sample["rate_per_second"].asDouble() == 1e9 && sample["complete_rate_per_second"].asDouble() == 5e8, "separate maintenance cost");
    Json::Value waveSample;
    waveSample["operations"] = 100;
    waveSample["elapsed_ns"] = 100.0;
    waveSample["timed_pushes"] = 50;
    waveSample["timed_pops"] = 100;
    waveSample["cpu_ns"] = 300;
    LockFreeQueueTestResults::rates(waveSample, 0);
    check(waveSample["dequeue_rate_per_second"].asDouble() == 1e9 &&
        waveSample["timed_transfers"].asInt() == 150 && waveSample["cpu_ns_per_operation"].asDouble() == 2,
        "wave throughput and CPU denominators");
    const double invalidCosts[] = {-1.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()};
    for (size_t i = 0; i < 3; ++i)
    {
        bool refused = false;
        try
        {
            LockFreeQueueTestResults::rates(sample, invalidCosts[i]);
        }
        catch (const std::exception&)
        {
            refused = true;
        }
        check(refused, "invalid extra maintenance duration rejected");
    }
    /** 仅捕获判定器的拒绝，样本构造或替换失败不能算作反例通过
    @param [in] log 由有效对照单独变异的输出
    @param [in] request 本轮用例及环境
    @param [in] code 被测程序返回码
    @return 判定器拒绝输出时返回 true
    */
    const auto refusedLog = [](const std::string& log, const Json::Value& request, int32_t code) -> bool
    {
        try
        {
            LockFreeQueueTestResults::parse(log, request, code);
        }
        catch (const std::exception&)
        {
            return true;
        }
        return false;
    };
    Json::Value core;
    core["kind"] = "core";
    core["ids"].append(1);
    check(LockFreeQueueTestResults::parse("PASS id=1\n", core, 0)["samples"].empty(), "exact core PASS accepted");
    Json::Value target = core;
    target["require_target"] = true;
    target["arch"] = "x64";
    target["configuration"] = "Release";
    const std::string targetLine = "TARGET pointer_bytes=8 config=Release threads=1\n";
    check(LockFreeQueueTestResults::parse(targetLine + "PASS id=1\n", target, 0)["samples"].empty(), "actual target matched");
    const std::string wrongTargets[] = {"", targetLine + targetLine, "TARGET pointer_bytes=4 config=Release threads=1\n",
        "TARGET pointer_bytes=8 config=Debug threads=1\n", "TARGET pointer_bytes=8 config=Release threads=0\n"};
    for (size_t i = 0; i < sizeof(wrongTargets) / sizeof(wrongTargets[0]); ++i)
    {
        check(refusedLog(wrongTargets[i] + "PASS id=1\n", target, 0), "missing, duplicate or mismatched target rejected");
    }
    LockFreeQueueLatencySampler sampler(65537);
    size_t samples = 0, boundaries = 0;
    for (size_t i = 0; i < 65537; ++i)
    {
        const bool selected = sampler.selected(i);
        if (selected != sampler.selected(i))
        {
            throw std::runtime_error("Sampling changed on empty retry");
        }
        if (selected)
        {
            ++samples;
            boundaries += i % 256 == 0 ? 1 : 0;
        }
    }
    check(samples == 1025 && boundaries > 1 && boundaries < 32, "sampling rotates within groups and covers the tail");
    for (size_t length = 1; length <= 64; ++length)
    {
        LockFreeQueueLatencySampler tail(length);
        size_t hits = 0;
        for (size_t i = 0; i < length; ++i)
        {
            hits += tail.selected(i) ? 1 : 0;
        }
        check(hits == 1, "one latency sample in each partial group");
    }
    check(LockFreeQueueAllocationFields(true, 0, 0) == " allocation_tracking=disabled", "missing allocation data is not zero");
    const char* badCore[] = {"PASS id=1.00000000000000001\n", "PASS id=1.5\n", "PASS id=0\n", "PASS id=51\n", "PASS id=2\n", "PASS\n", "PASS id=1\nPASS id=1\n", "PASS id=1\nPASS\n", ""};
    for (size_t i = 0; i < sizeof(badCore) / sizeof(badCore[0]); ++i)
    {
        check(refusedLog(badCore[i], core, 0), "fractional/wrong/missing/duplicate core ID rejected");
    }
    core["require_summary"] = true;
    const std::string goodCore = "PASS id=1 elapsed_ns=100\nSUMMARY executed=1 failed=0\n";
    const Json::Value coreReport = LockFreeQueueTestResults::parse(goodCore, core, 0);
    check(coreReport["samples"].empty(), "complete core summary accepted");
    check(coreReport["cases"][0u]["case_id"].asInt() == 1,
        "core evidence includes the individual case ID");
    const std::string badSummaries[] = {"PASS id=1 elapsed_ns=100\n", " FAIL id=1\n" + goodCore, "\tCHECK_FAIL line=3\n" + goodCore,
        "PASS id=1\nSUMMARY executed=1 failed=0\n", goodCore + "SUMMARY executed=1 failed=0\n",
        "PASS id=1 elapsed_ns=100\nSUMMARY executed=2 failed=0\n", "PASS id=1 elapsed_ns=100\nSUMMARY executed=1 failed=1\n"};
    for (size_t i = 0; i < sizeof(badSummaries) / sizeof(badSummaries[0]); ++i)
    {
        check(refusedLog(badSummaries[i], core, 0), "missing, duplicate or contradictory core summary rejected");
    }
    Json::Value timed;
    timed["kind"] = "core";
    timed["ids"].append(36);
    timed["steady_seconds"] = 2;
    const std::string steadyEvidence = "STEADY_SAMPLE index=0 elapsed_ns=0 received=0 capacity=256 retained_bytes=8192 allocations=2 private_bytes=1024 handles=4\n"
        "STEADY producer_context=1 seconds=2 received=80 active_ns=2000000000 observations=1 data_and_resource_valid=1 "
        "used_nodes=1 free_nodes=255 retired_nodes=0 active_producers=0 allocations=2 retained_bytes=8192 "
        "producer_failed=0 positive_threshold=0 prefix_pool=0 prefix_calls=0 final_private_bytes=1024 before_handles=4 after_handles=4 immediate_handles=4\n";
    const std::string done = "PASS id=36 elapsed_ns=2000000000\n";
    check(LockFreeQueueTestResults::parse(steadyEvidence + done, timed, 0)["samples"].empty(), "timed stress confirmed");
    const std::string invalidStress[] = {done, steadyEvidence + steadyEvidence + done,
#ifdef _WIN32
        replaceOnce(steadyEvidence, " private_bytes=1024", " private_bytes=0") + done,
        replaceOnce(steadyEvidence, " handles=4", " handles=4294967295") + done,
        replaceOnce(steadyEvidence, "final_private_bytes=1024", "final_private_bytes=0") + done,
#endif
        steadyEvidence + "PASS id=36 elapsed_ns=1\n",
        replaceOnce(steadyEvidence, "capacity=256 retained_bytes=8192 allocations=2", "capacity=256 retained_bytes=8192 allocations=3") + done,
        replaceOnce(steadyEvidence, "elapsed_ns=0", "elapsed_ns=11999000000") + done,
        replaceOnce(steadyEvidence, "active_ns=2000000000", "active_ns=1") + done,
        replaceOnce(steadyEvidence, "seconds=2", "seconds=1") + done,
        replaceOnce(steadyEvidence, "producer_context=1", "producer_context=0") + done};
    for (size_t i = 0; i < sizeof(invalidStress) / sizeof(invalidStress[0]); ++i)
    {
        check(refusedLog(invalidStress[i], timed, 0), "incorrect timed stress evidence rejected");
    }
    timed["steady_seconds"] = 60;
    const size_t boundary = steadyEvidence.find("STEADY ");
    const std::string sampleLine = steadyEvidence.substr(0, boundary);
    std::string series;
    for (int32_t i = 0; i <= 6; ++i)
    {
        series += replaceOnce(sampleLine, "index=0 elapsed_ns=0", "index=" + integer(i) + " elapsed_ns=" + integer(i * 10000000000LL));
    }
    const std::string completed = replaceOnce(replaceOnce(steadyEvidence.substr(boundary), "seconds=2", "seconds=60"),
        "active_ns=2000000000 observations=1", "active_ns=60000000000 observations=7") + "PASS id=36 elapsed_ns=60000000000\n";
    check(LockFreeQueueTestResults::parse(series + completed, timed, 0)["cases"].size() == 1, "long pressure checkpoints confirmed");
    // 首个间隔为 19.9992 秒，先截断到毫秒会误报 20 秒。恰好 20 秒仍须拒绝。
    const std::string fractional = replaceOnce(sampleLine, "elapsed_ns=0", "elapsed_ns=900000") +
        replaceOnce(sampleLine, "index=0 elapsed_ns=0", "index=1 elapsed_ns=20000100000") +
        replaceOnce(sampleLine, "index=0 elapsed_ns=0", "index=2 elapsed_ns=30001000000") +
        replaceOnce(sampleLine, "index=0 elapsed_ns=0", "index=3 elapsed_ns=40001000000") +
        replaceOnce(sampleLine, "index=0 elapsed_ns=0", "index=4 elapsed_ns=50001000000") +
        replaceOnce(completed, "observations=7", "observations=5");
    check(!refusedLog(fractional, timed, 0), "sub-millisecond pressure spacing preserved");
    check(refusedLog(replaceOnce(fractional, "20000100000", "20000900000"), timed, 0),
        "exactly twenty seconds between checkpoints rejected");
    check(refusedLog(sampleLine + replaceOnce(completed, "observations=7", "observations=1"), timed, 0), "missing tail samples rejected");
    check(refusedLog(replaceOnce(series, "index=2", "index=3") + completed, timed, 0), "skipped sample index rejected");
    const std::string lastOnly = replaceOnce(sampleLine, "elapsed_ns=0", "elapsed_ns=60000000000");
    check(refusedLog(lastOnly + replaceOnce(completed, "observations=7", "observations=1"), timed, 0),
        "a late initial checkpoint cannot represent a long pressure run");
    check(refusedLog(sampleLine + replaceOnce(lastOnly, "index=0", "index=1") +
        replaceOnce(completed, "observations=7", "observations=2"), timed, 0), "missed middle checkpoints rejected");
    check(refusedLog(series + replaceOnce(completed, "observations=7", "observations=6"), timed, 0), "incorrect sample count rejected");
    timed.removeMember("steady_seconds");
    const std::string firstWindow = replaceOnce(replaceOnce(steadyEvidence, "seconds=2", "seconds=1"), "2000000000", "1000000000");
    std::string secondWindow = replaceOnce(replaceOnce(firstWindow, "capacity=256", "capacity=8192"), "free_nodes=255", "free_nodes=8191");
    secondWindow = replaceOnce(secondWindow, "prefix_pool=0 prefix_calls=0", "prefix_pool=1 prefix_calls=2");
    const std::string pair = firstWindow + secondWindow;
    check(LockFreeQueueTestResults::parse(pair + done, timed, 0)["cases"].size() == 1, "two pressure windows confirmed");
    const std::string invalidPair[] = {done, firstWindow + done, secondWindow + done, secondWindow + firstWindow + done,
        pair + secondWindow + done, firstWindow + firstWindow + done, replaceOnce(pair, "prefix_calls=2", "prefix_calls=1") + done,
        replaceOnce(firstWindow, "1000000000", "999999999") + secondWindow + done, pair + replaceOnce(done, "2000000000", "1000000000"),
        replaceOnce(firstWindow, "positive_threshold=0", "positive_threshold=1") + secondWindow + done, pair.substr(pair.find("STEADY ")) + done};
    for (size_t i = 0; i < sizeof(invalidPair) / sizeof(invalidPair[0]); ++i)
    {
        check(refusedLog(invalidPair[i], timed, 0), "invalid default pressure windows rejected");
    }
    // 生成指定阶段的完整资源快照，校验器应拒绝缺失或重复的阶段。
    const auto resource = [](const std::string& phase, size_t count) -> std::string
    {
        std::string data;
        for (size_t i = 0; i < count; ++i)
        {
            data += "RESOURCE phase=" + phase + " memory_ok=1 handles_ok=1 threads_ok=1 handles=1 threads=1 private_bytes=1 working_set=1 peak_working_set=1\n";
        }
        return data;
    };
    const std::string environment = resource("before", 1) + resource("after_destroy", 1);
    Json::Value backlog;
    backlog["kind"] = "core";
    backlog["ids"].append(22);
    std::string backlogRows;
    const char* backlogCounts[] = {"1", "1024", "65536", "262144"};
    for (size_t i = 0; i < 4; ++i)
    {
        backlogRows += std::string("BACKLOG count=") + backlogCounts[i] + " first_pop_ns=1 valid=1\n" +
            "LATENCY operation=pop_backlog samples=" + backlogCounts[i] + " p50_ns=1 p95_ns=1 p99_ns=1 max_ns=1\n";
    }
    const std::string backlogPass = environment + "PASS id=22\n";
    const Json::Value backlogData = LockFreeQueueTestResults::parse(backlogRows + backlogPass, backlog, 0);
    check(backlogData["latencies"].size() == 4 && backlogData["samples"][0u]["case"].asString() == "backlog1" &&
        backlogData["latencies"][3u]["case"].asString() == "backlog262144",
        "all four backlog distributions recorded");
    const std::string badBacklogs[] = {"", backlogRows + backlogRows, backlogRows + resource("before", 1),
        backlogRows + "LATENCY operation=push samples=0 p50_ns=9 p95_ns=1 p99_ns=0 max_ns=0\n",
        backlogRows + "RESOURCE phase=after_destroy memory_ok=0 handles_ok=1 threads_ok=1 threads=1\n",
        backlogRows + "RESOURCE phase=after_destroy memory_ok=1 handles_ok=0 threads_ok=1 threads=1\n",
        backlogRows + "RESOURCE phase=after_destroy memory_ok=1 handles_ok=1 threads_ok=0 threads=1\n",
        backlogRows + "RESOURCE phase=after_destroy memory_ok=1 handles_ok=1 threads_ok=1 threads=0\n",
        replaceOnce(backlogRows, "samples=1024 ", "samples=1 "),
        replaceOnce(backlogRows, "samples=1 ", "samples=1.00000000000000001 "),
        replaceOnce(backlogRows, "count=1024 ", "count=1.024e3 "),
        replaceOnce(backlogRows, "samples=1 p50_ns=1 p95_ns=1 p99_ns=1 ",
            "samples=1 p50_ns=1 p95_ns=1 p99_ns=1.00000000000000001 "),
        replaceOnce(backlogRows, "count=65536 ", "count=1024 "),
        replaceOnce(backlogRows, "samples=262144 p50_ns=1", "samples=262144 p50_ns=2"),
        replaceOnce(backlogRows, "samples=1 p50_ns=1", "samples=1 p50_ns=0"),
        replaceOnce(backlogRows, "samples=65536 p50_ns=1", "samples=65536")};
    for (size_t i = 0; i < sizeof(badBacklogs) / sizeof(badBacklogs[0]); ++i)
    {
        check(refusedLog(badBacklogs[i] + backlogPass, backlog, 0), "incomplete, duplicate or contradictory backlog evidence rejected");
    }
    Json::Value notification;
    notification["kind"] = "core";
    notification["ids"].append(9);
    const std::string wakeCounts = "NOTIFICATION received=6000 wake_permits=191 coalesced_batch=32 finite_wait_ms=5 waited_ns=5000000 committed=0 valid=1\n";
    const std::string wakePass = "PASS id=9\n";
    check(LockFreeQueueTestResults::parse(wakeCounts + wakePass, notification, 0)["samples"].empty(),
        "all notification permits accounted for");
    const std::string badWakes[] = {wakePass, wakeCounts + wakeCounts + wakePass,
        replaceOnce(wakeCounts, "5000000", "1") + wakePass, replaceOnce(wakeCounts, "committed=0", "committed=1") + wakePass,
        replaceOnce(wakeCounts, "191", "189") + wakePass, replaceOnce(wakeCounts, "191", "192") + wakePass,
        replaceOnce(wakeCounts, "6000", "5999") + wakePass};
    for (size_t i = 0; i < sizeof(badWakes) / sizeof(badWakes[0]); ++i)
    {
        check(refusedLog(badWakes[i], notification, 0), "missing, surplus or inconsistent notification data rejected");
    }
    Json::Value evidence;
    const std::string module = "PASS module_consumer engines=2 cross_module_inline=1 producer_context=1 pointer_bytes=8\n";
    const std::string demo = "LockFreeQueue usage demo passed\n";
    for (size_t target = 0; target < 2; ++target)
    {
        const std::string marker = target == 0 ? demo : module;
        evidence["kind"] = target == 0 ? "demo" : "module";
        evidence["pointer_bytes"] = 8;
        LockFreeQueueTestResults::parse(marker, evidence, 0);
        const std::string invalid[] = {"", marker + marker, target == 0 ? module : demo, marker};
        for (size_t i = 0; i < 4; ++i)
        {
            check(refusedLog(invalid[i], evidence, i == 3 ? 1 : 0), "missing/wrong/duplicate marker or child failure rejected");
        }
    }
    evidence["pointer_bytes"] = 4;
    check(refusedLog(module, evidence, 0), "module CPU width mismatch rejected");
    Json::Value meta;
    meta["kind"] = "shared-ptr";
    meta["items"] = 16.0;
    meta["producers"] = 1.0;
    const std::string sharedMetrics = " case=46 status=0 items=16 producers=1 producer_seconds=2 consumer_seconds=1 producer_items_per_second=8 consumer_items_per_second=16 pool_allocations=0 pool_grows=0 prefix_maintenance_calls=0 empty_polls=0 cas_retries=0 retained_bytes=4096 valid=1\n";
    meta["mode"] = "plain";
    const std::string setup = "SETUP case=46 items=16 producers=1 capacity=81 retained_bytes=4096 initial_allocations=2 bound=0 prefix=0 distributed=0 reserved=0\n";
    const std::string separateMetrics = sharedMetrics.substr(0, sharedMetrics.size() - 1) +
        " first_pop_seconds=0.5 overlap=0\n";
    std::string rows = setup + "RESULT phase=separate" + separateMetrics + "RESULT phase=concurrent" +
        sharedMetrics.substr(0, sharedMetrics.size() - 1) + " first_pop_seconds=0.4 overlap=1\n";
    const std::string incomplete = rows;
    const char* sharedPhases[] = {"separate", "concurrent"};
    for (size_t i = 0; i < 2; ++i)
    {
        const std::string lane = std::string("LANE phase=") + sharedPhases[i];
        rows += lane + " index=0 consumer=0 cpu_milliseconds=0\n" + lane + " index=1 consumer=1 cpu_milliseconds=2\n";
    }
    meta["version"] = "current";
    const std::string serialized = replaceOnce(rows, "first_pop_seconds=0.4 overlap=1", "first_pop_seconds=0.4 overlap=0");
    const Json::Value nonoverlap = LockFreeQueueTestResults::parse(
        replaceOnce(serialized, "RESULT phase=concurrent case=46 status=0 items=16 producers=1 producer_seconds=2 consumer_seconds=1 producer_items_per_second=8",
            "RESULT phase=concurrent case=46 status=0 items=16 producers=1 producer_seconds=0.25 consumer_seconds=1 producer_items_per_second=64"), meta, 0);
    check(nonoverlap["samples"][1u]["exclude_from_concurrent"].asBool() &&
        nonoverlap["lanes"][2u]["exclude_from_concurrent"].asBool(), "serialized runs excluded from concurrent summaries");
    const Json::Value parsedShared = LockFreeQueueTestResults::parse(rows, meta, 0);
    // 合成两阶段日志走完整汇总，数值型 case=46 不可直接调用 JsonCpp 的 asString。
    const std::string fixture = join(batch(), "shared-fixture");
    Json::Value task, commands(Json::arrayValue);
    task["meta"] = meta;
    task["command"].append("fixture");
    task["exit"] = 0;
    task["validated_exit"] = 0;
    // 同一指标两组各五轮，第一组的一条通道只有首轮提供 CPU 时间。
    for (int32_t i = 0; i < 10; ++i)
    {
        Json::Value sample = task;
        const std::string label = "shared" + integer(i);
        const std::string path = label + ".raw.log";
        std::string actual = rows;
        if (i > 0 && i < 5)
        {
            const std::string mark = "cpu_milliseconds=2";
            actual.replace(actual.find(mark), mark.size(), "cpu_metrics_available=0");
        }
        sample["meta"]["round"] = i % 5 + 1;
        sample["meta"]["version"] = i < 5 ? "current" : "reference";
        sample["label"] = label;
        sample["relative_log"] = path;
        sample["sha256"] = digest(actual);
        const Json::Value parsed = LockFreeQueueTestResults::parse(actual, sample["meta"], 0);
        sample["parsed_sha256"] = digest(Json::FastWriter().write(parsed));
        commands.append(sample);
        write(join(fixture, path), actual);
    }
    save(join(fixture, "commands.json"), commands);
    save(join(fixture, "plan.json"), commands);
    save(join(fixture, "frozen-hashes.json"), Json::Value(Json::objectValue));
    LockFreeQueueTestResults::summarize(fixture);
    const Json::Value sharedSummary = load(join(fixture, "comparison.json"));
    check(sharedSummary.size() == 6, "shared pointer lanes and numeric cases survive report export");
    // 用同一份可汇总的证据，只改变报告目录的可创建性。
    const std::string blocked = join(batch(), "blocked-fixture");
    write(join(blocked, "reports"), "occupied");
    write(join(blocked, "shared0.raw.log"), rows);
    Json::Value one(Json::arrayValue);
    one.append(commands[0u]);
    save(join(blocked, "commands.json"), one);
    save(join(blocked, "plan.json"), one);
    save(join(blocked, "frozen-hashes.json"), Json::Value(Json::objectValue));
    bool refusedWrite = false;
    try
    {
        LockFreeQueueTestResults::summarize(blocked);
    }
    catch (const std::runtime_error& error)
    {
        const std::string reason = error.what();
        refusedWrite = reason.find("reports") != std::string::npos &&
            (reason.find("Cannot create directory:") == 0 || reason.find("Cannot open output:") == 0);
    }
    check(refusedWrite && !exists(join(blocked, "comparison.json")), "report output failure cannot complete a batch");
    size_t sparse = 0;
    for (Json::Value::UInt i = 0; i < sharedSummary.size(); ++i)
    {
        const Json::Value& row = sharedSummary[i];
        if (row["current_cpu_milliseconds_valid_rounds"].asInt() == 1)
        {
            ++sparse;
            check(row["current_round_count"].asInt() == 5 &&
                row["reference_cpu_milliseconds_valid_rounds"].asInt() == 5 &&
                row["cpu_milliseconds_current_vs_reference_percent_evidence"].asString() == "single_sample",
                "CPU evidence uses effective sample count");
        }
    }
    check(sparse == 1, "one lane has intermittent CPU data");
    const Json::Value firstRecord = commands[0u];
    commands[0u]["parsed_sha256"] = digest("bad evidence");
    save(join(fixture, "commands.json"), commands);
    bool mismatch = false;
    try
    {
        LockFreeQueueTestResults::summarize(fixture);
    }
    catch (const std::exception&)
    {
        mismatch = true;
    }
    check(mismatch, "parsed digest must agree with raw evidence");
    commands[0u] = firstRecord;
    save(join(fixture, "commands.json"), commands);
    check(parsedShared["samples"].size() == 2 && parsedShared["lanes"].size() == 4, "both phases and every lane");
    check(parsedShared["cases"].size() == 1 && parsedShared["cases"][0u]["case_id"].asInt() == 46,
        "two shared pointer phases count as one successful run");
    const char* modes[] = {"bound", "prefix", "distributed", "reserved", "distributed_pop"};
    const char* settings[] = {"1 prefix=0 distributed=0 reserved=0", "1 prefix=1 distributed=0 reserved=0",
        "1 prefix=1 distributed=1 reserved=0", "1 prefix=1 distributed=1 reserved=1", "1 prefix=0 distributed=1 reserved=0"};
    for (size_t i = 0; i < sizeof(modes) / sizeof(modes[0]); ++i)
    {
        Json::Value requested = meta;
        requested["mode"] = modes[i];
        const std::string actual = replaceOnce(rows, "bound=0 prefix=0 distributed=0 reserved=0",
            std::string("bound=") + settings[i]);
        check(LockFreeQueueTestResults::parse(actual, requested, 0)["samples"].size() == 2, "shared-ptr mode accepted");
    }
    const std::string invalidLanes[] = {rows.substr(setup.size()), setup + rows,
        std::string(rows).replace(rows.find("prefix_maintenance_calls=0"), 26, ""), std::string(rows).replace(rows.find("prefix_maintenance_calls=0"), 26, "prefix_maintenance_calls=1"),
        std::string(rows).replace(rows.find("empty_polls=0"), 13, "empty_polls=-1"), std::string(rows).replace(rows.find("retained_bytes=4096"), 19, "retained_bytes=0"),
        std::string(rows).erase(rows.find("pool_allocations=0 "), 19), std::string(rows).erase(rows.find("pool_grows=0 "), 13),
        std::string(rows).erase(rows.find("producer_seconds=2 "), 19),
        std::string(rows).erase(rows.find("consumer_seconds=1 "), 19),
        std::string(rows).erase(rows.find("producer_items_per_second=8 "), 28),
        std::string(rows).erase(rows.find("consumer_items_per_second=16 "), 29),
        replaceOnce(rows, "initial_allocations=2", "initial_allocations=3"),
        replaceOnce(rows, "retained_bytes=4096 initial_allocations", "retained_bytes=8192 initial_allocations"),
        replaceOnce(rows, "first_pop_seconds=0.4", "first_pop_seconds=3"),
        replaceOnce(rows, "overlap=1", "overlap=0"),
        replaceOnce(rows, "phase=separate case=46", "phase=separate case=45"), replaceOnce(rows, "phase=separate case=46 status=0", "phase=separate case=46 status=-1"),
        replaceOnce(rows, "bound=0", "bound=1"), replaceOnce(rows, "prefix=0", "prefix=1"),
        replaceOnce(rows, "distributed=0", "distributed=1"), replaceOnce(rows, "reserved=0", "reserved=1"),
        replaceOnce(rows, "capacity=81", "capacity=16"), replaceOnce(rows, "capacity=81", "capacity=80"), incomplete, rows + "LANE phase=separate index=0 consumer=0 cpu_milliseconds=0\n",
        replaceOnce(rows, "phase=separate index=1 consumer=1", "phase=separate index=1 consumer=0")};
    for (size_t i = 0; i < sizeof(invalidLanes) / sizeof(invalidLanes[0]); ++i)
    {
        check(refusedLog(invalidLanes[i], meta, 0), "wrong shared-ptr setup, result or lane rejected");
    }
    check(refusedLog(replaceOnce(rows, "RESULT phase=separate" + separateMetrics, ""), meta, 0), "missing shared-ptr phase rejected");
    const char* invalidMetrics[] = {"producer_seconds=0", "producer_seconds=-1", "producer_seconds=bad", "producer_seconds=1"};
    for (size_t i = 0; i < sizeof(invalidMetrics) / sizeof(invalidMetrics[0]); ++i)
    {
        std::string broken = rows;
        broken.replace(broken.find("producer_seconds=2"), 18, invalidMetrics[i]);
        check(refusedLog(broken, meta, 0), "invalid or inconsistent shared-ptr time rejected");
    }
    bool rejected = false;
    try
    {
        replaceOnce("same same", "same", "new");
    }
    catch (const std::exception&)
    {
        rejected = true;
    }
    check(rejected, "ambiguous patch rejected");
    rejected = false;
    try
    {
        inside(source(), join(root(), "src/temp/LockFreeQueueTest"));
    }
    catch (const std::exception&)
    {
        rejected = true;
    }
    check(rejected, "production output rejected");
    // The fixture counts are independently fixed by the retained workload contracts.
    Json::Value perf;
    perf["kind"] = "performance";
    perf["suite"] = "35";
    perf["version"] = "push";
    perf["profile"] = "fixed";
    perf["reference"] = false;
    perf["counted"] = true;
    perf["expected_variant"] = 1;
    perf["expected_profile"] = 0;
    const std::string bench = "BENCH variant=1 profile=0 pure_items=4000000 concurrent_items=1000000\n";
    /** 构造合法的延迟样本行，用于校验判定器
    @param [in] operation 记录的操作名称，借用至返回
    @param [in] count 本操作的采样数
    @return 含行尾换行符的测试数据
    */
    const auto latency = [](const std::string& operation, size_t count) -> std::string
    {
        return "LATENCY operation=" + operation + " samples=" + integer(count) +
            " p50_ns=1 p95_ns=1 p99_ns=1 max_ns=1\n";
    };
    Json::Value standalone;
    standalone["kind"] = "core";
    standalone["ids"].append(35);
    standalone["counted"] = true;
    std::string standaloneRows = environment;
    const auto measuredPool = [](int32_t capacity) -> std::string
    {
        return "POOL capacity=" + integer(capacity) + " retained_bytes=" + (capacity == 64 ? "4096" : "90000000") +
            " protection_bytes=1024 retries=0 active_producers=0\n";
    };
    // 根据单个生产阶段的槽数构造相互对应的预热及结束快照。
    const auto verified = [](int32_t slots) -> std::string
    {
        return "PREPARED capacity=" + integer(slots + 1) + " reusable=" + integer(slots) +
            " allocation_calls=2 grow_count=0 retained_bytes=90000000 valid=1\nPREALLOC_VERIFY capacity=" +
            integer(slots + 1) + " allocation_before=2 allocation_after=2 allocation_delta=0 grow_count=0 valid=1\n";
    };
    for (int32_t p = 1; p <= 8; p *= 2)
    {
        standaloneRows += verified(250064 * p) + "REGISTERED_PRODUCERS producers=" + integer(p) +
            " capacity_items=" + integer(250064 * p) +
            " items=" + integer(250000 * p) + " elapsed_ns=" + integer(250000 * p) +
            " producer_elapsed_ns=" + integer(250000 * p) +
            " consumer_elapsed_ns=0 first_pop_ns=0 items_per_second=1e9 rejected_retries=0 capacity_rejections=0 allocation_tracking=enabled allocations=0 allocated_bytes=0 valid=1\n" +
            latency("push", p * ((250000 + 63) / 64)) + measuredPool(250064 * p + 1);
        standaloneRows += verified(50064 * p) + "REGISTERED_MPSC producers=" + integer(p) +
            " capacity_items=" + integer(50064 * p) +
            " items=" + integer(50000 * p) + " elapsed_ns=" + integer(50000 * p) +
            " producer_elapsed_ns=40000 consumer_elapsed_ns=" + integer(50000 * p) +
            " first_pop_ns=40 items_per_second=1e9 rejected_retries=0 capacity_rejections=0 allocation_tracking=enabled allocations=0 allocated_bytes=0 valid=1\n" +
            latency("push", p * ((50000 + 63) / 64)) + latency("pop", (50000 * p + 63) / 64) + measuredPool(50064 * p + 1);
    }
    standaloneRows += "PASS id=35\n";
    check(LockFreeQueueTestResults::parse(standaloneRows, standalone, 0)["samples"].size() == 8,
        "independent producer and consumer timing accepted");
    const std::string badWindows[] = {
        replaceOnce(standaloneRows, measuredPool(250065), ""), replaceOnce(standaloneRows, measuredPool(250065), measuredPool(250065) + measuredPool(250065)),
        replaceOnce(standaloneRows, measuredPool(250065), measuredPool(250064)),
        std::string(standaloneRows).erase(standaloneRows.find("rejected_retries=0 "), 19),
        std::string(standaloneRows).replace(standaloneRows.find("capacity_rejections=0"), 21, "capacity_rejections=1"),
        std::string(standaloneRows).replace(standaloneRows.find("rejected_retries=0"), 18, "rejected_retries=0.5"),
        std::string(standaloneRows).replace(standaloneRows.find("allocation_after=2"), 18, "allocation_after=3"),
        std::string(standaloneRows).replace(standaloneRows.find("allocated_bytes=0"), 17, "allocated_bytes=1"),
        std::string(standaloneRows).replace(standaloneRows.find("allocation_tracking=enabled"), 27, "allocation_tracking=disabled"),
        replaceOnce(standaloneRows, "capacity_items=250064", "capacity_items=250063"),
        replaceOnce(standaloneRows, "producer_elapsed_ns=250000 consumer_elapsed_ns=0 ", "producer_elapsed_ns=250000 consumer_elapsed_ns=1 "),
        replaceOnce(standaloneRows, "consumer_elapsed_ns=50000 ", "consumer_elapsed_ns=40000 "),
        replaceOnce(standaloneRows, "producer_elapsed_ns=40000 consumer_elapsed_ns=50000 ", "producer_elapsed_ns=50001 consumer_elapsed_ns=50000 ")
    };
    for (size_t i = 0; i < sizeof(badWindows) / sizeof(badWindows[0]); ++i)
    {
        check(refusedLog(badWindows[i], standalone, 0), "independent inconsistent timing rejected");
    }
    // 固定充足池的准备、核验和操作记录必须属于同一负载。
    const auto snapshots = [&](int32_t slots) -> std::string
    {
        const std::string capacity = integer(slots + 1);
        return "\nPREPARED capacity=" + capacity + " warm=" + integer(slots) +
            " allocation_calls=2 grow_count=0 retained_bytes=90000000 valid=1\nPOOL_VERIFY capacity=" + capacity +
            " allocation_before=2 allocation_after=2 allocation_delta=0 grow_count=0 grow_delta=0 peak_capacity=" +
            capacity + " valid=1\n" + measuredPool(slots + 1);
    };
    std::string sufficient = bench;
    for (int32_t p = 1; p <= 16; p *= 2)
    {
        sufficient += "SCENARIO phase=producer producers=" + integer(p) + snapshots(4000000 + 64 * p) + "REGISTERED_PRODUCERS producers=" + integer(p) + " items=4000000 elapsed_ns=100 producer_elapsed_ns=100 consumer_elapsed_ns=0 first_pop_ns=0 items_per_second=4e13 retry_metrics_available=0 allocation_tracking=enabled allocations=0 allocated_bytes=0 capacity_items=" + integer(4000000 + 64 * p) + " valid=1\n";
        sufficient += resource("timed_filled", 1) + resource("after_validation", 1);
        sufficient += latency("push", p * ((4000000 / p + 63) / 64));
        sufficient += "SCENARIO phase=mpsc producers=" + integer(p) + snapshots(1000000 + 64 * p) + "REGISTERED_MPSC producers=" + integer(p) + " items=1000000 elapsed_ns=100 producer_elapsed_ns=90 consumer_elapsed_ns=100 items_per_second=1e13 first_pop_ns=30 retry_metrics_available=0 allocation_tracking=enabled allocations=0 allocated_bytes=0 capacity_items=" + integer(1000000 + 64 * p) + " valid=1\n";
        sufficient += resource("timed_drained", 1) + resource("after_validation", 1);
        sufficient += latency("push", p * ((1000000 / p + 63) / 64)) + latency("pop", 15625);
    }
    sufficient += environment + "PASS id=35\n";
    check(LockFreeQueueTestResults::parse(sufficient, perf, 0)["samples"].size() == 10, "sufficient pool row/verification contract");
    // 纯生产排空前有 400 万个在队项，收发并行时则可始终维持初始容量。
    Json::Value coldMeta = perf;
    coldMeta["profile"] = "default";
    coldMeta["expected_profile"] = 2;
    std::string cold = replaceOnce(sufficient, "profile=0", "profile=2");
    const std::string prepared = "\nPREPARED capacity=64 warm=63 allocation_calls=2 grow_count=0 retained_bytes=4096 valid=1\n";
    const std::string grown = "POOL_VERIFY capacity=4194304 allocation_before=2 allocation_after=18 allocation_delta=16 grow_count=16 grow_delta=16 peak_capacity=4194304 valid=1\n";
    const std::string unchanged = "POOL_VERIFY capacity=64 allocation_before=2 allocation_after=2 allocation_delta=0 grow_count=0 grow_delta=0 peak_capacity=64 valid=1\n";
    for (int32_t p = 1; p <= 16; p *= 2)
    {
        const size_t start = cold.find(snapshots(4000000 + 64 * p));
        const std::string counters = "allocations=0 allocated_bytes=0";
        cold.replace(cold.find(counters, start), counters.size(), "allocations=16 allocated_bytes=80000000");
        cold = replaceOnce(cold, snapshots(4000000 + 64 * p), prepared + grown + measuredPool(4194304));
        cold = replaceOnce(cold, snapshots(1000000 + 64 * p), prepared + unchanged + measuredPool(64));
    }
    check(LockFreeQueueTestResults::parse(cold, coldMeta, 0)["samples"].size() == 10, "cold production and overlapping consumption");
    const std::string allocated = "allocations=16 allocated_bytes=80000000";
    check(refusedLog(std::string(cold).replace(cold.find(allocated), allocated.size(),
            "allocations=0 allocated_bytes=0"), coldMeta, 0), "cold growth without allocation rejected");
    check(refusedLog(std::string(cold).replace(cold.find(grown), grown.size(),
        "POOL_VERIFY capacity=4194304 allocation_before=2 allocation_after=3 allocation_delta=1 grow_count=1 grow_delta=1 peak_capacity=4194304 valid=1\n"),
        coldMeta, 0), "one growth cannot turn 64 nodes into four million");
    check(refusedLog(std::string(cold).replace(cold.find(measuredPool(64)), measuredPool(64).size(),
        "POOL capacity=64 retained_bytes=8192 protection_bytes=1024 retries=0 active_producers=0\n"),
        coldMeta, 0), "unchanged pool cannot gain retained bytes");
    cold.replace(cold.find(grown), grown.size(), unchanged);
    check(refusedLog(cold, coldMeta, 0), "cold production cannot hold four million items in 64 nodes");
    Json::Value tryMeta = perf;
    tryMeta["version"] = "tryPush";
    tryMeta["expected_variant"] = 2;
    std::string tryLog = replaceOnce(sufficient, "BENCH variant=1", "BENCH variant=2");
    const std::string unavailable = "retry_metrics_available=0";
    for (size_t offset = tryLog.find(unavailable); offset != std::string::npos; offset = tryLog.find(unavailable, offset))
    {
        tryLog.replace(offset, unavailable.size(), "rejected_retries=1 capacity_rejections=0");
    }
    check(LockFreeQueueTestResults::parse(tryLog, tryMeta, 0)["samples"].size() == 10, "contention retry accepted");
    for (size_t full = 1; full <= 2; ++full)
    {
        std::string invalid = tryLog;
        invalid.replace(invalid.find("capacity_rejections=0"), 21, "capacity_rejections=" + integer(full));
        check(refusedLog(invalid, tryMeta, 0), "capacity rejection in a sufficient pool refused");
    }
    std::vector<std::string> badLogs;
    badLogs.push_back(std::string(sufficient).insert(sufficient.find("REGISTERED_MPSC ") + 16, "phase_group=preflight "));
    badLogs.push_back(std::string(sufficient).insert(sufficient.find("REGISTERED_MPSC ") + 16, "version=other "));
    badLogs.push_back(std::string(sufficient).erase(sufficient.find("PREPARED"), 8));
    badLogs.push_back(std::string(sufficient).replace(sufficient.find("allocation_after=2"), 18, "allocation_after=3"));
    badLogs.push_back(replaceOnce(sufficient, "capacity_items=4000064", "capacity_items=4000063"));
    badLogs.push_back(replaceOnce(sufficient, "POOL_VERIFY capacity=4000065", "POOL_VERIFY capacity=4000064"));
    badLogs.push_back(replaceOnce(sufficient, "producers=1 items=1000000 elapsed_ns=100 producer_elapsed_ns=90",
        "producers=1 items=1000000 elapsed_ns=100 producer_elapsed_ns=30"));
    const size_t firstLatency = sufficient.find("LATENCY ");
    badLogs.push_back(std::string(sufficient).erase(firstLatency, latency("push", 62500).size()));
    badLogs.push_back(std::string(sufficient).replace(sufficient.find("samples=62500"), 13, "samples=62501"));
    badLogs.push_back(std::string(sufficient).replace(sufficient.find("p95_ns=1"), 8, "p95_ns=2"));
    badLogs.push_back(sufficient.substr(0, sufficient.rfind("PASS")));
    badLogs.push_back(std::string(sufficient).erase(sufficient.find(" valid=1", sufficient.find("POOL_VERIFY")), 8));
    badLogs.push_back(std::string(sufficient).replace(sufficient.find("allocation_tracking=enabled"), 27, "allocation_tracking=disabled"));
    badLogs.push_back(std::string(sufficient).erase(sufficient.find("allocated_bytes=0"), 17));
    badLogs.push_back(std::string(sufficient).replace(sufficient.find("allocated_bytes=0"), 17, "allocated_bytes=1"));
    badLogs.push_back(std::string(sufficient).erase(sufficient.find("allocations=0"), 13));
    badLogs.push_back(sufficient + "POOL_VERIFY allocation_delta=0 grow_delta=0 valid=1\n");
    std::string allocationFailure = sufficient;
    allocationFailure.replace(allocationFailure.find("allocations=0"), 13, "allocations=1");
    badLogs.push_back(allocationFailure);
    badLogs.push_back(replaceOnce(sufficient, "REGISTERED_MPSC producers=1 items=1000000 elapsed_ns=100 producer_elapsed_ns=90 consumer_elapsed_ns=100 items_per_second=1e13",
        "REGISTERED_MPSC producers=1 items=1000000 elapsed_ns=100 producer_elapsed_ns=90 consumer_elapsed_ns=100 items_per_second=2e13"));
    badLogs.push_back(replaceOnce(sufficient, "REGISTERED_MPSC producers=1 items=1000000 elapsed_ns=100 producer_elapsed_ns=90 consumer_elapsed_ns=100 items_per_second=1e13",
        "REGISTERED_MPSC producers=1 items=1000000 elapsed_ns=100 producer_elapsed_ns=0 consumer_elapsed_ns=100 items_per_second=1e13"));
    badLogs.push_back(replaceOnce(sufficient, "REGISTERED_PRODUCERS producers=1 items=4000000 elapsed_ns=100 producer_elapsed_ns=100 consumer_elapsed_ns=0 first_pop_ns=0 items_per_second=4e13",
        "REGISTERED_PRODUCERS producers=1 items=4000000 elapsed_ns=100 producer_elapsed_ns=200 consumer_elapsed_ns=0 first_pop_ns=0 items_per_second=4e13"));
    badLogs.push_back(std::string(sufficient).replace(sufficient.find("first_pop_ns=0"), 14, "first_pop_ns=1"));
    badLogs.push_back(std::string(sufficient).erase(sufficient.find("first_pop_ns=0"), 14));
    badLogs.push_back(sufficient.substr(bench.size()));
    badLogs.push_back(bench + sufficient);
    badLogs.push_back(replaceOnce(sufficient, "BENCH variant=1", "BENCH variant=3"));
    badLogs.push_back(replaceOnce(sufficient, "profile=0", "profile=1"));
    badLogs.push_back(replaceOnce(sufficient, "pure_items=4000000", "pure_items=400000"));
    badLogs.push_back(replaceOnce(sufficient, "concurrent_items=1000000", "concurrent_items=100000"));
    badLogs.push_back(replaceOnce(sufficient, "REGISTERED_MPSC producers=16 ", "REGISTERED_PRODUCERS producers=16 "));
    badLogs.push_back(replaceOnce(sufficient, "REGISTERED_PRODUCERS producers=8 ", "REGISTERED_MPSC producers=8 "));
    badLogs.push_back(replaceOnce(sufficient, "REGISTERED_MPSC producers=4 ", "REGISTERED_MPSC producers=2 "));
    badLogs.push_back(replaceOnce(sufficient, "REGISTERED_PRODUCERS producers=2 ", "REGISTERED_PRODUCERS "));
    badLogs.push_back(replaceOnce(sufficient, "REGISTERED_MPSC producers=1 ", "POLICY_RESULT producers=1 "));
    const char* brokenBefore[] = {"producers=16", " items=4000000", "elapsed_ns=100", "elapsed_ns=100", "id=35", "producers=1\n"};
    const char* brokenAfter[] = {"producers=1", " items=3999999", "missing=100", "elapsed_ns=0", "id=38", "producers=1.5\n"};
    for (size_t i = 0; i < 6; ++i)
    {
        std::string broken = sufficient;
        broken.replace(broken.find(brokenBefore[i]), std::string(brokenBefore[i]).size(), brokenAfter[i]);
        badLogs.push_back(broken);
    }
    for (size_t i = 0; i < badLogs.size(); ++i)
    {
        check(refusedLog(badLogs[i], perf, 0), ("invalid registered benchmark fixture " + integer(i)).c_str());
    }
    Json::Value poolMeta = perf;
    poolMeta["suite"] = "38";
    std::string poolLog = bench;
    const auto policyPool = [](int32_t capacity, int32_t grows) -> std::string
    {
        return "POLICY_POOL active=0 reserved=0 capacity=" + integer(capacity) + " used=1 free=" + integer(capacity - 1) +
            " retired=0 pending=0 peak=" + integer(capacity == 64 ? 4096 : capacity) +
            " retained_bytes=" + integer(capacity == 64 ? 65536 : 2097152) + " grows=" +
            integer(grows) + " allocations=" + integer(grows + 2) + " retries=0\n";
    };
    const char* poolCases[] = {"default_zero", "default_positive", "finite_fixed_zero", "finite_fixed_positive",
        "finite_proportional", "shrink_regrow_zero", "shrink_regrow_positive"};
    for (size_t kind = 0; kind < 7; ++kind)
    {
        for (int32_t cycle = 0; cycle < (kind >= 5 ? 8 : 4); ++cycle)
        {
            poolLog += std::string("POLICY case=") + poolCases[kind] + " phase=" +
                (kind >= 5 || cycle == 0 ? "growth" : "reuse") + " cycle=" + integer(cycle) +
                " threshold=" + integer(kind == 0 || kind == 2 || kind == 5 ? 0 : 8) +
                " growth_policy=" + integer(kind < 2 ? 0 : (kind < 4 ? 1 : (kind == 4 ? 2 : 3))) +
                (kind < 2 ? " finite_limit=-1 items=32768\n" : " finite_limit=4096 items=4095\n");
            poolLog += std::string("POLICY_RESULT operations=") + (kind < 2 ? "32768 items_per_second=327680000000" : "4095 items_per_second=40950000000") + " elapsed_ns=100 allocation_tracking=enabled " +
                (kind >= 5 || cycle == 0 ? (kind < 2 || kind == 4 ? "grow_delta=10 allocations=10 allocated_bytes=2097152" :
                    (kind < 4 ? "grow_delta=16 allocations=16 allocated_bytes=131072" :
                    "grow_delta=8 allocations=8 allocated_bytes=131072")) :
                    "grow_delta=0 allocations=0 allocated_bytes=0") + " valid=1\n";
            const int32_t grows = kind < 2 || kind == 4 ? 10 : (kind < 4 ? 16 : 8 * (cycle + 1));
            poolLog += policyPool(kind < 2 ? 65536 : 4096, grows);
            poolLog += latency("push", kind < 2 ? 512 : 64) + latency("pop", kind < 2 ? 512 : 64);
            poolLog += resource("policy_drained", 1);
            poolLog += "MAINTENANCE phase=reclaim elapsed_ns=10 valid=1\n";
            if (kind >= 5)
            {
                poolLog += "MAINTENANCE phase=shrink elapsed_ns=20 valid=1 released=4032 before_capacity=4096 after_capacity=64\n";
                poolLog += policyPool(64, grows);
                poolLog += resource("policy_after_shrink", 1);
            }
        }
    }
    for (int32_t threshold = 0; threshold < 2; ++threshold)
    {
        for (int32_t producers = 1; producers <= 16; producers *= 4)
        {
            poolLog += "POLICY case=bounded" + integer(threshold) + "_p" + integer(producers) + " phase=pressure cycle=0 threshold=" + integer(threshold) +
                " growth_policy=0 finite_limit=256 items=200000\n"
                "MAINTENANCE phase=reclaim elapsed_ns=10 valid=1\n"
                "POLICY_RESULT operations=200000 elapsed_ns=100 items_per_second=2e12 producer_elapsed_ns=90 consumer_elapsed_ns=100 first_pop_ns=40 grow_delta=0 allocation_tracking=enabled allocations=0 allocated_bytes=0 retry_metrics_available=0 valid=1\n";
            poolLog += policyPool(256, 0);
            poolLog += latency("push_including_retry", producers * ((200000 / producers + 63) / 64));
            poolLog += resource("bounded_after_join", 1);
        }
    }
    poolLog += "PASS id=38\n";
    check(LockFreeQueueTestResults::parse(poolLog, poolMeta, 0)["maintenance"].size() == 58, "every reclaim and shrink cost retained");
    check(refusedLog(std::string(poolLog).replace(poolLog.find("used=1 free=63 "), 15, "used=2 free=62 "), poolMeta, 0),
        "only the sentinel may remain after shrink");
    const size_t boundedCalls = poolLog.find("allocations=2 ", poolLog.find("POLICY case=bounded0_p1 "));
    check(refusedLog(std::string(poolLog).replace(boundedCalls, 14, "allocations=4103 "), poolMeta, 0),
        "fixed pool cannot allocate more than its auxiliary segment limit");
    const size_t reuseCalls = poolLog.find("allocations=12", poolLog.find("POLICY case=default_zero phase=reuse"));
    check(refusedLog(std::string(poolLog).replace(reuseCalls, 14, "allocations=13"), poolMeta, 0),
        "reuse cannot change cumulative pool allocations");
    const char* invalidPasses[] = {"PASS id=1e100\n", "PASS id=-1e100\n", "PASS id=38.5\n"};
    for (size_t i = 0; i < sizeof(invalidPasses) / sizeof(invalidPasses[0]); ++i)
    {
        check(refusedLog(replaceOnce(poolLog, "PASS id=38\n", invalidPasses[i]), poolMeta, 0), "benchmark PASS integer checked before narrowing");
    }
    check(refusedLog(std::string(poolLog).replace(poolLog.find("first_pop_ns=40"), 15, "first_pop_ns=90"), poolMeta, 0),
        "bounded producer and consumer must overlap");
    check(refusedLog(std::string(poolLog).insert(poolLog.find("MAINTENANCE ") + 12, "cycle=99 "), poolMeta, 0),
        "maintenance cannot change its policy cycle");
    const std::string shrunk = policyPool(64, 8);
    check(refusedLog(std::string(poolLog).replace(poolLog.find(shrunk), shrunk.size(),
        replaceOnce(shrunk, "retained_bytes=65536", "retained_bytes=2097152")), poolMeta, 0), "shrink must release bytes");
    check(refusedLog(std::string(poolLog).replace(poolLog.find(shrunk), shrunk.size(),
        replaceOnce(shrunk, "allocations=10", "allocations=11")), poolMeta, 0), "shrink cannot allocate a new block");
    const std::string boundedFree = "used=1 free=255";
    check(refusedLog(std::string(poolLog).replace(poolLog.find(boundedFree), boundedFree.size(), "used=2 free=254"), poolMeta, 0),
        "bounded post-maintenance pool must contain only the sentinel");
    Json::Value pinned = poolMeta;
    pinned["expected_cpu_plan"] = "02,8";
    const std::string binding = "AFFINITY plan=02,8 consumer=2 valid=1\n";
    check(!refusedLog(binding + poolLog, pinned, 0), "CPU plan and consumer matched");
    Json::Value cliProbe;
    cliProbe["kind"] = "cli";
    cliProbe["expected_exit"] = 2;
    cliProbe["expected_cpu_plan"] = "02,8";
    check(!refusedLog(binding, cliProbe, 2) && refusedLog("", cliProbe, 2) && refusedLog(binding, cliProbe, 0),
        "benchmark CLI must pin successfully before rejecting malformed arguments");
    check(refusedLog(poolLog, pinned, 0) && refusedLog(binding + binding + poolLog, pinned, 0), "CPU plan missing or repeated");
    check(refusedLog(binding + poolLog, poolMeta, 0), "unexpected CPU plan");
    check(refusedLog(replaceOnce(binding, "02,8", "02,9") + poolLog, pinned, 0), "incorrect producer plan");
    check(refusedLog(replaceOnce(binding, "consumer=2", "consumer=8") + poolLog, pinned, 0), "incorrect consumer CPU");
    check(refusedLog(replaceOnce(binding, "valid=1", "valid=0") + poolLog, pinned, 0), "failed CPU binding");
    const std::string policyCount = "POLICY_RESULT operations=32768";
    const char* invalidPolicies[] = {"POLICY_RESULT items=32768 operations=0", "POLICY_RESULT items=32768", "POLICY_RESULT"};
    for (size_t i = 0; i < sizeof(invalidPolicies) / sizeof(invalidPolicies[0]); ++i)
    {
        std::string malformed = poolLog;
        malformed.replace(malformed.find(policyCount), policyCount.size(), invalidPolicies[i]);
        check(refusedLog(malformed, poolMeta, 0), "pool result needs a unique operation count");
    }
    const std::string reclaimLine = "MAINTENANCE phase=reclaim elapsed_ns=10 valid=1\n";
    for (size_t mutation = 0; mutation < 4; ++mutation)
    {
        std::string broken = poolLog;
        if (mutation < 2)
        {
            broken.replace(broken.find(reclaimLine), reclaimLine.size(), mutation ? reclaimLine + reclaimLine : "");
        }
        else if (mutation == 2)
        {
            const std::string phase = resource("policy_drained", 1);
            broken.erase(broken.find(phase), phase.size());
            broken.insert(broken.find(phase), phase);
        }
        else
        {
            const std::string time = "elapsed_ns=100 items_per_second=2e12";
            broken.replace(broken.find(time), time.size(), "elapsed_ns=30000000000 items_per_second=6666.67");
        }
        check(refusedLog(broken, poolMeta, 0), "omitted or duplicated maintenance cannot change complete throughput silently");
    }
    check(refusedLog(std::string(poolLog).replace(poolLog.find(policyPool(65536, 10)), policyPool(65536, 10).size(), policyPool(32769, 10)), poolMeta, 0), "exact doubling required");
    const char* poolFields[] = {"threshold=8", "released=4032", "capacity=65536", "growth_policy=2", "items_per_second=2e12", "retry_metrics_available=0", "grow_delta=16", "allocations=10",
        "used=1", "free=65535", "retired=0", "pending=0", "peak=65536", "grows=10", "retained_bytes=2097152", "retries=0"};
    for (size_t i = 0; i < sizeof(poolFields) / sizeof(poolFields[0]); ++i)
    {
        std::string broken = poolLog;
        broken.replace(broken.find(poolFields[i]), std::string(poolFields[i]).size(),
            std::string(poolFields[i]) == "allocations=10" ? "allocations=1" :
            (std::string(poolFields[i]) == "grow_delta=16" ? "grow_delta=2" : "invalid=0"));
        check(refusedLog(broken, poolMeta, 0), "invalid policy evidence");
    }
    Json::Value waveMeta = perf;
    waveMeta["suite"] = "40";
    std::string waveLog = bench;
    for (int32_t threshold = 0; threshold <= 8; threshold += 8)
    {
        for (int32_t producers = 1; producers <= 16; producers *= 2)
        {
            waveLog += "WAVE case=wave750_t" + integer(threshold) + "_p" + integer(producers) +
                " initial=750 peak_items=1000 valley_items=500 maximum=1500 grow_step=128 threshold=" + integer(threshold) +
                " idle_ms=10 owner_interval_ms=1 owner_budget=64 cycles=4\n";
            waveLog += resource("wave_before", 1);
            for (int32_t cycle = 0; cycle < 4; ++cycle)
            {
                for (int32_t phase = 0; phase < 3; ++phase)
                {
                    waveLog += "WAVE_STAGE cycle=" + integer(cycle) + " phase=" + integer(phase) +
                        " backlog=" + integer(phase == 0 ? 1000 : 500) + " capacity=1134 grows=3\n";
                }
            }
            waveLog += "WAVE_RESULT operations=1182148 timed_pushes=1181648 timed_pops=1182148 elapsed_ns=1000001 allocation_tracking=enabled allocations=3 allocated_bytes=16384 retry_metrics_available=0 valid=1 explicit_maintenance_calls=1 explicit_maintenance_ns=1 explicit_released=0 peak_capacity=1134\n";
            waveLog += latency("push", 4 * (producers * ((499 + 64 * producers) / (64 * producers)) + 4608)) +
                latency("pop", (1182148 + 63) / 64);
            waveLog += resource("wave_after", 1);
        }
    }
    waveLog += "PASS id=40\n";
    const Json::Value wave = LockFreeQueueTestResults::parse(waveLog, waveMeta, 0);
    const size_t valley = waveLog.find("capacity=1134", waveLog.find("cycle=0 phase=1"));
    check(refusedLog(std::string(waveLog).replace(valley, 13, "capacity=1006"), waveMeta, 0),
        "capacity cannot rebound without a new growth");
    const std::string waveCount = "WAVE_RESULT operations=1182148";
    check(refusedLog(std::string(waveLog).replace(waveLog.find(waveCount), waveCount.size(),
        "WAVE_RESULT operations=1 items=1182148"), waveMeta, 0), "ambiguous wave count rejected");
    check(wave["pools"].size() == 120 && wave["samples"].size() == 10, "all wave stages retained");
    check(wave["cases"].size() == 1 && wave["cases"][0u]["case_id"].asInt() == 40,
        "wave scenarios count as one successful run");
    for (Json::Value::UInt stage = 0; stage < 120; ++stage)
    {
        check(!wave["pools"][stage]["cycle"].isNull() &&
            wave["pools"][stage]["cycle"].asUInt() == stage % 12 / 3 &&
            wave["pools"][stage]["phase"].asUInt() == stage % 3,
            "wave export preserves the original cycle and phase");
    }
    const char* waveBefore[] = {"backlog=1000", "capacity=1134", "cycle=0 phase=1", "cycle=0 phase=0", "grows=3", "peak_capacity=1134", "explicit_released=0", "capacity=1134", "grows=3", "samples=18472", "elapsed_ns=1000001", "explicit_maintenance_calls=1", "explicit_maintenance_ns=1", "retry_metrics_available=0", "allocations=3", "allocated_bytes=16384", "explicit_released=0"};
    const char* waveAfter[] = {"backlog=1000.5", "capacity=1134.5", "cycle=0 phase=0", "cycle=0.5 phase=0", "grows=0", "peak_capacity=1024", "missing=0", "capacity=1000", "grows=2", "samples=18464", "elapsed_ns=60000000000", "explicit_maintenance_calls=2", "explicit_maintenance_ns=2", "missing=0", "allocations=2", "allocated_bytes=0", "explicit_released=1"};
    for (size_t mutation = 0; mutation < sizeof(waveBefore) / sizeof(waveBefore[0]); ++mutation)
    {
        std::string broken = waveLog;
        broken.replace(broken.find(waveBefore[mutation]), std::string(waveBefore[mutation]).size(), waveAfter[mutation]);
        check(refusedLog(broken, waveMeta, 0), "fractional wave counts and duplicate stages rejected");
    }
    Json::Value extra = perf;
    extra["suite"] = "extra";
    std::string extraLog = bench + resource("before_extra", 1) + "BURST_BEGIN width=1" + snapshots(1) + "BURST width=1 rounds=2000000 items=2000000 elapsed_ns=100 items_per_second=20000000000000 allocation_tracking=enabled allocations=0 allocated_bytes=0 valid=1\n" +
        latency("push", 31250) + latency("pop", 31250) + resource("drained", 1) + "BURST_BEGIN width=4096" + snapshots(4096) + "BURST width=4096 rounds=256 items=1048576 elapsed_ns=100 items_per_second=10485760000000 allocation_tracking=enabled allocations=0 allocated_bytes=0 valid=1\n" +
        latency("push", 16384) + latency("pop", 16384) + resource("drained", 1) + "BURST_BEGIN width=65536" + snapshots(65536) + "BURST width=65536 rounds=16 items=1048576 elapsed_ns=100 items_per_second=10485760000000 allocation_tracking=enabled allocations=0 allocated_bytes=0 valid=1\n";
    extraLog += latency("push", 16384) + latency("pop", 16384) + resource("drained", 1);
    const char* observers[] = {"size_empty", "empty_empty", "pop_empty", "size_one", "push_pop_empty_cycle"};
    const int32_t highs[] = {1, 16, 128};
    for (size_t high = 0; high < 3; ++high)
    {
        extraLog += "OBSERVER record_high_water=" + integer(highs[high]) + "\n";
        for (size_t operation = 0; operation < 5; ++operation)
        {
            extraLog += std::string("EXTRA operation=") + observers[operation] + " operations=" +
                (operation == 4 ? "10000 elapsed_ns=10000" : "20000000 elapsed_ns=20000000") +
                " ns_per_operation=1 allocation_tracking=enabled allocations=0 allocated_bytes=0 valid=1\n";
        }
        extraLog += latency("pop_empty_after_activity", 10000) + latency("pop_empty_poll_burst16", 160000);
    }
    const char* extras[] = {"default_construct_destroy", "configured_destroy_init", "clear_65536", "destroy_65536",
        "full_pool_failure", "context_acquire_release", "payload_inline256", "payload_string64", "payload_string1024",
        "payload_string16384", "payload_shared256kb"};
    const int32_t counts[] = {2000, 2000, 65536, 65536, 10000, 5000000, 262144, 262144, 131072, 8192, 262144};
    for (size_t operation = 0; operation < 11; ++operation)
    {
        extraLog += std::string("EXTRA operation=") + extras[operation] + " operations=" + integer(counts[operation]) +
            " elapsed_ns=" + integer(counts[operation]) +
            " ns_per_operation=1 allocation_tracking=enabled allocations=0 allocated_bytes=0 valid=1" + (operation == 4 ? " actual_call=tryPush\n" : "\n");
        if (operation == 4)
        {
            extraLog += latency("full_pool_failure", counts[operation]);
        }
        else if (operation >= 6)
        {
            extraLog += latency("payload_push", counts[operation] / 64) + latency("payload_pop", counts[operation] / 64);
        }
    }
    const std::string shrinkEvidence = "SHRINK before_retained_bytes=256 after_retained_bytes=128 initial_capacity=2 drained_capacity=2 valid=1\n";
    extraLog += shrinkEvidence;
    extraLog += resource("before_clear_65536", 1) + resource("after_clear_65536", 1) + resource("after_extra", 1);
    extraLog += backlogRows + latency("growth_allocate_publish", 50) + latency("full_pool_reject", 50) +
        latency("shrink_detach_free_budget256", 50) + latency("direct_destroy_256kb_payload", 64) +
        latency("pop_destroy_256kb_payload", 64) + "PASS suite=extra\n";
    const Json::Value extraData = LockFreeQueueTestResults::parse(extraLog, extra, 0);
    check(extraData["samples"].size() == 29, "extended short-operation windows");
    check(refusedLog(replaceOnce(extraLog, shrinkEvidence, ""), extra, 0) &&
        refusedLog(extraLog + shrinkEvidence, extra, 0) &&
        refusedLog(replaceOnce(extraLog, "after_retained_bytes=128", "after_retained_bytes=256"), extra, 0),
        "shrink must report one physical byte reduction");
    check(refusedLog(replaceOnce(extraLog, "rounds=256", "rounds=256 operations=1048576"), extra, 0),
        "burst cannot report an additional operation count");
    check(refusedLog(replaceOnce(extraLog, "rounds=256", "rounds=255"), extra, 0) &&
        refusedLog(replaceOnce(extraLog, "rounds=16 ", ""), extra, 0) &&
        refusedLog(replaceOnce(extraLog, "items_per_second=20000000000000 ", ""), extra, 0) &&
        refusedLog(replaceOnce(extraLog, "rounds=256", "rounds=255.5"), extra, 0),
        "burst requires integral rounds, consistent width and a measured rate");
    const Json::Value& resourceRows = extraData["resources"];
    check(resourceRows.size() == 7 && resourceRows[4u]["case"].asString() == "clear_65536" &&
        resourceRows[6u]["case"].asString().empty(), "resource snapshots belong to their actual scenario");
    const char* oldWindows[] = {"operations=20000000", "operations=5000000", "ns_per_operation=1", "BURST_BEGIN width=1", "allocations=0 allocated_bytes=0"};
    for (size_t window = 0; window < sizeof(oldWindows) / sizeof(oldWindows[0]); ++window)
    {
        std::string broken = extraLog;
        broken.replace(broken.find(oldWindows[window]), std::string(oldWindows[window]).size(),
            window == 4 ? "allocations=1 allocated_bytes=8" : (window == 2 ? "ns_per_operation=2" : "operations=1000000"));
        check(refusedLog(broken, extra, 0), "old short-operation window cannot enter new result batch");
    }
    Json::Value schedule;
    schedule["kind"] = "scheduling";
    schedule["producers"] = 1.0;
    schedule["duration_ms"] = 2000;
    const std::string lanes = "LANE index=0 consumer=0 priority=0 count=1 active_count=1 active_attempts=1 attempts=1 capacity_failures=0 busy=0 unavailable=0 empty=0 cycles=1 cpu_ms=1 progress_basis=success sampled_progress_gap_ms=10 sampled_cpu_gap_ms=1800\n"
        "LANE index=1 consumer=1 priority=0 count=1 active_count=1 active_attempts=1 attempts=1 capacity_failures=0 busy=0 unavailable=0 empty=0 cycles=1 cpu_ms=1 progress_basis=success sampled_progress_gap_ms=10 sampled_cpu_gap_ms=10\n";
    const std::string noProgress = lanes + "SCHEDULE producers=1 capacity=65536 items=1 consumed=1 active_ms=2000 drain_ms=0 items_per_second=0.5 max_cpu_gap_ms=500 data_valid=1 same_priority=1 negative_control=0 progress_valid=0 valid=0\n";
    schedule["version"] = "current";
    check(refusedLog(noProgress, schedule, 3), "candidate no-progress is failure");
    check(refusedLog(lanes + "SCHEDULE producers=1 capacity=65536 items=1 consumed=1 active_ms=2000 drain_ms=0 items_per_second=0.5 max_cpu_gap_ms=500 data_valid=1 same_priority=1 negative_control=0 progress_valid=1 valid=1\n", schedule, 0), "long lane stall cannot claim fairness success");
    schedule["negative_control"] = true;
    schedule["stalled_lane"] = 0;
    const std::string controlled = replaceOnce(noProgress, "negative_control=0", "negative_control=1");
    check(LockFreeQueueTestResults::parse(controlled, schedule, 3)["samples"].size() == 1, "explicit stall negative control accepted");
    const std::string invalidControls[] = {replaceOnce(controlled, "negative_control=1", ""),
        replaceOnce(controlled, "progress_valid=0", ""), replaceOnce(controlled, "sampled_cpu_gap_ms=1800", "sampled_cpu_gap_ms=1")};
    for (size_t i = 0; i < 4; ++i)
    {
        schedule["stalled_lane"] = i == 3 ? 1 : 0;
        check(refusedLog(i == 3 ? controlled : invalidControls[i], schedule, 3),
            "negative control requires the requested stall and original verdict");
    }
    schedule.removeMember("stalled_lane");
    schedule["negative_control"] = false;
    const std::string waitingLanes = "LANE index=0 consumer=0 priority=0 count=1 active_count=0 active_attempts=0 attempts=1 capacity_failures=0 busy=0 unavailable=0 empty=0 cycles=1 cpu_ms=1 progress_basis=returned_calls sampled_progress_gap_ms=10 sampled_cpu_gap_ms=10\n"
        "LANE index=1 consumer=1 priority=0 count=1 active_count=1 active_attempts=1 attempts=1 capacity_failures=0 busy=0 unavailable=0 empty=0 cycles=1 cpu_ms=1 progress_basis=success sampled_progress_gap_ms=10 sampled_cpu_gap_ms=10\n";
    check(LockFreeQueueTestResults::parse(waitingLanes +
        "SCHEDULE producers=1 mode=7 capacity=256 items=1 consumed=1 active_ms=2000 drain_ms=0 items_per_second=0.5 max_cpu_gap_ms=500 data_valid=1 same_priority=1 negative_control=0 progress_valid=1 valid=1\n",
        schedule, 0)["samples"].size() == 1, "extended ordinary push may finish its capacity wait during drain");
    Json::Value configured = schedule;
    configured["mode"] = 7;
    configured["capacity"] = 256;
    configured["cancelable"] = 0;
    configured["expected_mask"] = "5";
    const std::string exactSchedule = waitingLanes +
        "SCHEDULE producers=1 mode=7 cpu_mask=m5 consumer_interval=65536 capacity=256 cancelable=0 items=1 consumed=1 active_ms=2000 drain_ms=0 items_per_second=0.5 max_cpu_gap_ms=500 data_valid=1 same_priority=1 negative_control=0 progress_valid=1 valid=1\n";
    check(LockFreeQueueTestResults::parse(exactSchedule, configured, 0)["samples"].size() == 1, "scheduling actual configuration matches request");
    const char* beforeFields[] = {"sampled_cpu_gap_ms=10", "sampled_progress_gap_ms=10", "progress_basis=returned_calls", "sampled_progress_gap_ms=10", "cpu_ms=1", "cpu_mask=m5", "consumer_interval=65536", "producers=1", "mode=7", "capacity=256", "cancelable=0", "index=0", "consumer=0", "active_count=0", "priority=0", "items=1", "consumed=1", "cycles=1", "active_ms=2000", "drain_ms=0", "items_per_second=0.5",
        " attempts=1", "capacity_failures=0", "busy=0", "unavailable=0", "empty=0", "active_attempts=0", "consumer=1 priority=0 count=1 active_count=1 active_attempts=1 attempts=1"};
    const char* afterFields[] = {"sampled_cpu_gap_ms=2001", "sampled_progress_gap_ms=2001", "progress_basis=success", "sampled_progress_gap_ms=-1", "cpu_ms=-1", "cpu_mask=m1", "consumer_interval=4096", "producers=2", "mode=0", "capacity=65536", "cancelable=1", "index=0.5", "consumer=0.5", "active_count=2", "priority=1", "items=2", "consumed=2", "cycles=1.5", "active_ms=1999", "drain_ms=-1", "items_per_second=0.6",
        " attempts=0", "capacity_failures=1", "busy=1", "unavailable=1", "empty=1", "active_attempts=2", "consumer=1 priority=0 count=1 active_count=1 active_attempts=1 attempts=2"};
    check(sizeof(beforeFields) == sizeof(afterFields), "scheduling field fixture pairs");
    for (size_t i = 0; i < sizeof(beforeFields) / sizeof(beforeFields[0]); ++i)
    {
        std::string broken = exactSchedule;
        broken.replace(broken.find(beforeFields[i]), std::string(beforeFields[i]).size(), afterFields[i]);
        check(refusedLog(broken, configured, 0), "mismatched configuration/fractional lane/impossible active count rejected");
    }
    check(refusedLog(replaceOnce(exactSchedule, "active_attempts=1 attempts=1 capacity_failures=0 busy=0 unavailable=0 empty=0",
        "active_attempts=2 attempts=2 capacity_failures=0 busy=0 unavailable=0 empty=1"), configured, 0),
        "active attempts are sampled at first return and multiples of 64");
    // 总量与速率保持合法，只改变采样点。前缀消费可在首批一次取到两项。
    std::string twoItems = replaceOnce(exactSchedule, "items=1 consumed=1", "items=2 consumed=2");
    twoItems = replaceOnce(twoItems, "items_per_second=0.5", "items_per_second=1");
    twoItems = replaceOnce(twoItems, "count=1 active_count=0 active_attempts=0 attempts=1",
        "count=2 active_count=1 active_attempts=1 attempts=2");
    twoItems = replaceOnce(twoItems, "count=1 active_count=1 active_attempts=1 attempts=1",
        "count=2 active_count=1 active_attempts=1 attempts=2");
    check(!refusedLog(twoItems, configured, 0), "two returns after the first sample");
    for (size_t lane = 0; lane < 2; ++lane)
    {
        std::string badSample = twoItems;
        const size_t index = badSample.find("active_count=1", badSample.find("LANE index=" + integer(lane)));
        badSample.replace(index, 14, "active_count=2");
        check(refusedLog(badSample, configured, 0), "success count not on a single-item sampling boundary");
    }
    Json::Value batched = configured;
    batched["mode"] = 6;
    std::string firstBatch = replaceOnce(twoItems, "mode=7", "mode=6");
    firstBatch.replace(firstBatch.rfind("active_count=1 active_attempts=1 attempts=2"),
        std::string("active_count=1 active_attempts=1 attempts=2").size(), "active_count=2 active_attempts=1 attempts=1");
    check(!refusedLog(firstBatch, batched, 0), "prefix may report two items after one return");
    firstBatch.replace(firstBatch.rfind("attempts=1"), 10, "attempts=2");
    check(refusedLog(firstBatch, batched, 0), "two successful single-item batches cannot report two items in the first");
    const std::string gapField = "sampled_cpu_gap_ms=10";
    std::string gapBoundary = exactSchedule;
    gapBoundary.replace(gapBoundary.find(gapField), gapField.size(), "sampled_cpu_gap_ms=500");
    check(!refusedLog(gapBoundary, configured, 0), "CPU gap at the exact threshold is allowed");
    check(refusedLog(replaceOnce(gapBoundary, "sampled_cpu_gap_ms=500", "sampled_cpu_gap_ms=500.000001"), configured, 0),
        "one nanosecond beyond the active gap limit is not progress");
    const char* nonwaitingModes[] = {"2", "6"};
    for (size_t i = 0; i < 2; ++i)
    {
        std::string notWaiting = replaceOnce(exactSchedule, "mode=7", std::string("mode=") + nonwaitingModes[i]);
        if (i == 0)
        {
            notWaiting = replaceOnce(notWaiting, "consumer_interval=65536", "consumer_interval=4096");
        }
        configured["mode"] = std::atoi(nonwaitingModes[i]);
        check(LockFreeQueueTestResults::parse(replaceOnce(notWaiting, "active_attempts=0", "active_attempts=1"),
            configured, 0)["samples"].size() == 1, "nonwaiting API made an active attempt");
        rejected = false;
        try
        {
            LockFreeQueueTestResults::parse(notWaiting, configured, 0);
        }
        catch (const std::exception& error)
        {
            rejected = std::string(error.what()) == "Scheduling lane progress disagrees with summary";
        }
        check(rejected, "nonwaiting API still requires an active-window returned call");
    }
    rejected = false;
    try
    {
        LockFreeQueueTestResults::fields("ROW elapsed_ns=NaN");
    }
    catch (const std::exception&)
    {
        rejected = true;
    }
    check(rejected, "nonfinite evidence rejected");
    rejected = false;
    try
    {
        LockFreeQueueTestResults::fields("ROW valid=1 valid=0");
    }
    catch (const std::exception&)
    {
        rejected = true;
    }
    check(rejected, "duplicate evidence field rejected");
    std::string destination = batch();
    directory(destination);
    Json::Value manifest = LockFreeQueueTestWhitebox::prepare(*this, source(), join(destination, "whitebox"));
    check(manifest["files"].size() == sources(source()).size(), "all production files instrumented");
    write(join(destination, "io.bin"), std::string("a\0b\r\n", 5));
    check(read(join(destination, "io.bin")) == std::string("a\0b\r\n", 5), "binary file IO");
#ifdef _WIN32
    check(remainingProcessWait(1000000000, 999999999) == 1 && remainingProcessWait(1000000000, 998999999) == 2,
        "round the remaining wait up to milliseconds");
    check(remainingProcessWait(1000000000, 1000000000) == 0 && remainingProcessWait(1000000000, 1000000001) == 0,
        "no remaining time at or after the host deadline");
    const std::string quickLog = join(destination, "quick-" + integer(std::chrono::steady_clock::now().time_since_epoch().count()) + ".raw.log");
    const Json::Value quick = process({executable(), "self-test-quick-exit"}, destination, quickLog, 5);
    check(quick["exit"].asInt() == 37 && !quick["timeout"].asBool() &&
        read(quickLog).find("QUICK_EXIT") != std::string::npos, "preserve early child exit and log");
    std::string timeoutLog = "timeout-" + integer(std::chrono::steady_clock::now().time_since_epoch().count()) + ".raw.log";
    Json::Value child = process({CSystem::currentExecutablePathUtf8(), "self-test-child"}, destination, join(destination, timeoutLog), 1);
    check(child["exit"].asInt() == 124 && child["timeout"].asBool(), "child deadline/cleanup");
    check(child["launch_cwd"].asString() == path(parent(executable())), "actual child launch directory");
    check(read(join(destination, timeoutLog)).find("CHILD_CWD=" + child["launch_cwd"].asString()) != std::string::npos,
        "child confirms launch directory independently of requested workload directory");
    // 模拟 MSBuild 启动编译器。适配器超时后，实际工作进程也必须随作业终止。
    const std::string script = join(destination, "timeout-tree.cmd");
    const std::string treeLog = join(destination, "timeout-tree.raw.log");
    write(script, "@echo off\r\nchcp 65001 >nul\r\n" + quote(executable()) + " self-test-child\r\n");
    const Json::Value tree = process({executable(), "run-script", script}, destination, treeLog, 2);
    const std::string treeOutput = read(treeLog);
    const size_t pidAt = treeOutput.find("CHILD_PID=");
    check(tree["exit"].asInt() == 124 && tree["timeout"].asBool() && pidAt != std::string::npos,
        "compiler adapter started a descendant before timeout");
    const DWORD descendant = std::stoul(treeOutput.substr(pidAt + 10));
    HANDLE worker = OpenProcess(SYNCHRONIZE, FALSE, descendant);
    const bool stopped = worker ? WaitForSingleObject(worker, 1000) == WAIT_OBJECT_0 :
        GetLastError() == ERROR_INVALID_PARAMETER;
    if (worker)
    {
        CloseHandle(worker);
    }
    check(descendant != 0 && stopped, "compiler descendant stopped with job");
#endif
    std::cout << "SELF_TEST PASS checks=" << checks << std::endl;
}