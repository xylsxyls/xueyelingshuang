#include "NetSenderTestReport.h"
#include "NetSenderTest.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <memory>
#include <sstream>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#else
#include <sys/stat.h>
#include <sys/file.h>
#include <fcntl.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#else
#include <link.h>
#endif
#endif

// CLI 每个进程只执行一个批次；停止标记仅由该进程的用例执行线程读取。
static std::wstring senderStopFile;
static bool senderStopped = false;

/** 转义 TSV 行列分隔符与反斜杠，使路径和诊断可还原。
@param [in] text 原始 UTF-8 字段
@return 单行字段内容
*/
static std::string Field(const std::string& text)
{
    std::string value;
    for (char c : text)
    {
        if (c == '\\') { value += "\\\\"; }
        else if (c == '\t') { value += "\\t"; }
        else if (c == '\r') { value += "\\r"; }
        else if (c == '\n') { value += "\\n"; }
        else { value += c; }
    }
    return value;
}

/** 以二进制模式读取映像或追加报告。
@param [in] path UTF-8 路径
@param [in] read 为 true 时只读，为 false 时追加
@return 当前 CRT 的流，失败为空，成功须由调用方 fclose
*/
static FILE* OpenReportFile(const std::string& path, bool read)
{
#ifdef _WIN32
    return _wfopen(CStringManager::Utf8ToUnicode(path).c_str(), read ? L"rb" : L"ab");
#else
    return std::fopen(path.c_str(), read ? "rb" : "ab");
#endif
}

/** 在返回前写完本项并关闭文件，写入或关闭失败抛出含路径的异常。
@param [in] path 批次内的目标文件
@param [in] text 本轮追加的 UTF-8 文本
*/
static void Save(const std::string& path, const std::string& text)
{
    FILE* file = OpenReportFile(path, false);
    if (!file) { throw std::runtime_error("Cannot open report: " + path); }
    const bool written = std::fwrite(text.data(), 1, text.size(), file) == text.size();
    if (std::fclose(file) != 0 || !written) { throw std::runtime_error("Cannot write report: " + path); }
}

/** 分块读取实际映像计算其摘要。
@param [in] path 实际映像的 UTF-8 路径
@return SHA-256 小写十六进制文本，无法完整读取时抛出异常
*/
static std::string BinaryHash(const std::string& path)
{
    std::unique_ptr<FILE, int(*)(FILE*)> file(OpenReportFile(path, true), &std::fclose);
    NetInterfaceHashHandle handle = nullptr;
    if (!file || NetInterface::hashCreate(&handle) != NI_OK) { throw std::runtime_error("Cannot hash image: " + path); }
    uint8_t buffer[65536], digest[32];
    size_t size;
    int rc = NI_OK;
    while ((size = std::fread(buffer, 1, sizeof(buffer), file.get())) != 0 && rc == NI_OK)
    {
        rc = NetInterface::hashUpdate(handle, buffer, static_cast<uint32_t>(size));
    }
    if (rc == NI_OK) { rc = NetInterface::hashFinish(handle, digest, sizeof(digest)); }
    NetInterface::hashDestroy(handle);
    if (rc != NI_OK || std::ferror(file.get())) { throw std::runtime_error("Cannot hash image: " + path); }
    static const char hex[] = "0123456789abcdef";
    std::string result;
    for (uint8_t byte : digest) { result += hex[byte >> 4]; result += hex[byte & 15]; }
    return result;
}

/** 只收集本测试相关的已加载项目模块，静态链接对象由程序摘要覆盖。
@param [in] path 加载器报告的映像路径
@param [in,out] paths 相关映像路径集合
*/
static void RecordModule(const std::string& path, std::vector<std::string>& paths)
{
    std::string name = path.substr(path.find_last_of("/\\") + 1);
    if (name.compare(0, 3, "lib") == 0) { name.erase(0, 3); }
    name = name.substr(0, name.find('.'));
    static const char* const projects[] = {"NetSender", "NetInterface", "NetChannel", "ProcessWork", "SharedMemory", "CorrespondParam",
        "CStringManager", "CTaskThreadManager", "Semaphore", "Compress", "ProtoMessageManager", "Variant", "CEncodeDecode", "CSystem", "PlatformTest"};
    for (const char* project : projects)
    {
        if (name == project || name == std::string(project) + "d") { paths.push_back(path); return; }
    }
}

/** 从当前进程的运行时加载器获取实际动态依赖。
@return 已加载的相关项目库路径，使用全静态项目依赖时为空
*/
static std::vector<std::string> LoadedModules()
{
    std::vector<std::string> paths;
#ifdef _WIN32
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (snapshot == INVALID_HANDLE_VALUE) { throw std::runtime_error("Cannot enumerate loaded images"); }
    std::unique_ptr<void, decltype(&CloseHandle)> owned(snapshot, &CloseHandle);
    MODULEENTRY32W module = {};
    module.dwSize = sizeof(module);
    BOOL next = Module32FirstW(snapshot, &module);
    while (next)
    {
        RecordModule(CStringManager::UnicodeToUtf8(module.szExePath), paths);
        next = Module32NextW(snapshot, &module);
    }
    const DWORD status = GetLastError();
    if (status != ERROR_NO_MORE_FILES) { throw std::runtime_error("Cannot enumerate loaded images"); }
#elif defined(__APPLE__)
    for (uint32_t i = 0; i < _dyld_image_count(); ++i)
    {
        const char* image = _dyld_get_image_name(i);
        if (image) { RecordModule(image, paths); }
    }
#else
    dl_iterate_phdr([](dl_phdr_info* info, size_t, void* data) -> int {
        RecordModule(info->dlpi_name, *static_cast<std::vector<std::string>*>(data));
        return 0;
    }, &paths);
#endif
    return paths;
}

SenderTestFailure::SenderTestFailure(const char* file, int line, const std::string& detail, int code)
    : std::runtime_error(std::string(file) + ":" + std::to_string(line) + ": " + detail), m_code(code)
{
    // 先保存检查位置；若随后客户端收尾超时，监督进程仍可读到首条失败信息。
    std::fprintf(stderr, "%s\n", what());
    std::fflush(stderr);
}

NetSenderTestReport::NetSenderTestReport(const std::string& output, const std::string& selection, const std::string& purpose)
    : m_output(output), m_selection(selection), m_purpose(purpose), m_cancelled(0), m_failed(0), m_stress(0), m_started(NetInterface::monotonicMilliseconds())
{
}

bool NetSenderTestReport::stopRequested()
{
    if (!senderStopped && !senderStopFile.empty()) { senderStopped = CSystem::fileExists(senderStopFile); }
    return senderStopped;
}

bool NetSenderTestReport::start(const SenderTestCase& item)
{
    if (m_batch.empty())
    {
        const std::string exe = CSystem::currentExecutablePathUtf8();
        if (exe.empty()) { throw std::runtime_error("Cannot locate NetSenderTest executable"); }
        const std::string parent = m_output.empty() ? CSystem::joinPath(CSystem::GetName(exe, 4), "reports") : m_output;
        if (!CSystem::createDirectoriesUtf8(parent)) { throw std::runtime_error("Cannot create report directory: " + parent); }
        const auto stamp = std::chrono::system_clock::now().time_since_epoch();
        const std::string resolved = CSystem::canonicalPathUtf8(parent);
        if (resolved.empty()) { throw std::runtime_error("Cannot resolve report directory: " + parent); }
        m_batch = CSystem::joinPath(resolved, "NetSenderTest-" + std::to_string(CSystem::currentProcessPid()) + "-" +
            std::to_string(std::chrono::duration_cast<std::chrono::microseconds>(stamp).count()));
#ifdef _WIN32
        const bool created = CreateDirectoryW(CStringManager::Utf8ToUnicode(m_batch).c_str(), nullptr) != 0;
        const char* os = "Windows";
#else
        const bool created = mkdir(m_batch.c_str(), 0700) == 0;
#ifdef __APPLE__
        const char* os = "macOS";
#else
        const char* os = "Linux";
#endif
#endif
        if (!created) { throw std::runtime_error("Cannot create exclusive report batch: " + m_batch); }
#if defined(_M_ARM64) || defined(__aarch64__)
        const char* arch = "arm64";
#elif defined(_M_ARM) || defined(__arm__)
        const char* arch = "arm32";
#else
        const char* arch = sizeof(void*) == 8 ? "x64" : "x86";
#endif
#if defined(_DEBUG) || !defined(NDEBUG)
        const char* config = "Debug";
#else
        const char* config = "Release";
#endif
        m_executableHash = BinaryHash(exe);
        std::ostringstream metadata;
        metadata << "suite\tNetSenderTest\npurpose\t" << m_purpose << " functional regression\nselection\t" << Field(m_selection) << "\nplatform\t" << os
            << "\narchitecture\t" << arch << "\nconfiguration\t" << config << "\nexecutable\t" << Field(exe)
            << "\nexecutable_sha256\t" << m_executableHash << "\n";
        for (const auto& image : LoadedModules()) { metadata << "loaded_module\t" << Field(image) << '\t' << BinaryHash(image) << '\n'; }
        Save(CSystem::joinPath(m_batch, "batch.tsv"), metadata.str());
        senderStopFile = CStringManager::Utf8ToUnicode(CSystem::joinPath(m_batch, "STOP"));
        std::printf("NetSenderTest report %s\n", m_batch.c_str());
        std::fflush(stdout);
    }
    if (stopRequested())
    {
        m_skipped.push_back(item.id);
        return false;
    }
    std::ostringstream row;
    row << "id\t" << item.id << "\nname\t" << Field(item.name) << "\ntype\t" << (item.stress ? "stress" : "instant")
        << "\ninput\t" << Field(item.input) << "\nexpected\t" << Field(item.expected) << "\nselection\t" << Field(m_selection) << "\ncase_version_sha256\t" << m_executableHash
        << "\nbatch_metadata\tbatch.tsv\n";
    if (item.id == kSenderRepeated) { row << "stress_rounds\t" << kSenderWindowRounds << '\n'; }
    row << "status\trunning\n";
    Save(CSystem::joinPath(m_batch, "case-" + std::to_string(item.id) + ".tsv"), row.str());
    return true;
}

void NetSenderTestReport::finish(const SenderTestCase& item, int code, bool cancelled, uint64_t milliseconds, const std::string& detail)
{
    std::ostringstream row;
    row << "status\t" << (cancelled ? "cancelled" : (code ? "failed" : "passed")) << "\nexit_code\t" << code << "\nelapsed_ms\t" << milliseconds << "\n";
    if (!detail.empty()) { row << "detail\t" << Field(detail) << '\n'; }
    else if (code != 0) { row << "detail\tCase " << item.id << " returned " << code << '\n'; }
    Save(CSystem::joinPath(m_batch, "case-" + std::to_string(item.id) + ".tsv"), row.str());
    m_finished.push_back(item.id);
    if (cancelled) { ++m_cancelled; }
    else if (code) { ++m_failed; }
    if (item.stress) { ++m_stress; }
}

void NetSenderTestReport::complete(const SenderTestCase* cases, size_t count)
{
    if (m_batch.empty()) { return; }
    std::ostringstream summary;
    summary << "executed\t" << m_finished.size() << "\ninstant\t" << m_finished.size()-m_stress << "\nstress\t" << m_stress
        << "\npassed\t" << m_finished.size()-m_failed-m_cancelled << "\nfailed\t" << m_failed << "\ncancelled\t" << m_cancelled << "\nnot_run\t" << count-m_finished.size()
        << "\ndeleted_skipped\t0\nelapsed_ms\t" << (NetInterface::monotonicMilliseconds() - m_started) << "\n";
    for (size_t i = 0; i < count; ++i)
    {
        if (std::find(m_finished.begin(), m_finished.end(), cases[i].id) == m_finished.end())
        {
            const bool stopped = std::find(m_skipped.begin(), m_skipped.end(), cases[i].id) != m_skipped.end();
            summary << (stopped ? "not_run_batch_stopped\t" : "not_selected\t") << cases[i].id << '\t' << Field(cases[i].name) << '\n';
        }
    }
    Save(CSystem::joinPath(m_batch, "summary.tsv"), summary.str());
}

#ifndef _WIN32
/** 删除本测试释放的单个POSIX租约文件，确认用户、独占锁和目录项身份
@param [in] path 只由固定角色、本进程PID与独占测试scope组成
@return 成功删除和关闭为true
*/
static bool SenderRemoveLeaseFile(const std::string& path)
{
    const int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) { return false; }
    struct stat file = {}, entry = {};
    const bool owned = flock(fd, LOCK_EX | LOCK_NB) == 0 && fstat(fd, &file) == 0 &&
        file.st_uid == geteuid() && file.st_nlink == 1 && S_ISREG(file.st_mode) &&
        lstat(path.c_str(), &entry) == 0 && file.st_dev == entry.st_dev && file.st_ino == entry.st_ino;
    const bool removed = owned && unlink(path.c_str()) == 0;
    return close(fd) == 0 && removed;
}
#endif

bool SenderReleaseTestLease(const std::string& role, const std::string& scope, std::vector<uint64_t>& state)
{
    if (state.empty()) { return true; }
    CSystem::releaseProcessLease(state);
    bool passed = false;
    try
    {
#ifdef _WIN32
        (void)role; (void)scope;
        passed = true;
#else
        const std::string pid = std::to_string(CSystem::currentProcessPid());
        const bool isolated = scope == pid || scope == "NetSenderTest-" + pid;
        if (isolated)
        {
            const std::string base = "/tmp/xyls." + role;
            const bool ready = SenderRemoveLeaseFile(base + ".ready." + pid);
            const bool owner = SenderRemoveLeaseFile(base + ".test." + scope + ".lease");
            passed = ready && owner;
        }
#endif
    }
    catch (...) { }
    if (!passed) { std::fputs("Sender isolated lease file cleanup failed\n", stderr); }
    return passed;
}