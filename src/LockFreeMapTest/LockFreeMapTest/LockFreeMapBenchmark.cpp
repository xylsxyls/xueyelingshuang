#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "LockFreeMapBenchmark.h"
#include "LockFreeMapBenchmarkClock.h"
#include "LockFreeMapTestThread.h"
#ifdef LOCK_FREE_MAP_BENCHMARK_PROGRESS
#include "LockFreeMapProgressTest.h"
#endif
#include <fstream>
#ifdef __APPLE__
#include <TargetConditionals.h>
#endif
#include <cerrno>
#include <iomanip>
#include <sstream>
#include <set>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstddef>
#include <type_traits>
#include <vector>
#include <thread>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif
#ifdef _WIN32
#include <Windows.h>
#include <Psapi.h>
#include <io.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#ifdef __EMSCRIPTEN__
/** 区分 Windows 下的 Node 和其他 Wasm 宿主
@return Windows 上的 Node 返回 1，其余返回 0
*/
EM_JS(int, IsWindowsNodeHost, (), {
    return typeof process === 'object' && process.platform === 'win32' ? 1 : 0;
});
#endif

#if defined(_WIN32) || defined(__EMSCRIPTEN__)
/** 在打开前识别 Windows 设备名，Node 能用这些名字创建普通 Win32 路径无法读取的文件
@param [in] path 正式、预热或汇总报告的非空路径
@return Windows 宿主下文件名为保留设备名时返回 true
*/
static bool IsWindowsDeviceReport(const char* path)
{
#ifdef __EMSCRIPTEN__
    if (!IsWindowsNodeHost())
    {
        return false;
    }
#endif
    const std::string full(path);
    const size_t separator = full.find_last_of("/\\");
    const size_t drive = full.size() > 1 && full[1] == ':' ? 2 : 0;
    const size_t first = separator == std::string::npos ? drive : separator + 1;
    std::string name = full.substr(first);
    name = name.substr(0, name.find_first_of(".:"));
    while (!name.empty() && name.back() == ' ')
    {
        name.pop_back();
    }
    for (size_t index = 0; index < name.size(); ++index)
    {
        if (name[index] >= 'a' && name[index] <= 'z')
        {
            name[index] = static_cast<char>(name[index] - 'a' + 'A');
        }
    }
    return name == "NUL" || name == "CON" || name == "PRN" || name == "AUX" || name == "CONIN$" ||
        name == "CONOUT$" || (name.size() == 4 && name[3] >= '1' && name[3] <= '9' &&
        (name.compare(0, 3, "COM") == 0 || name.compare(0, 3, "LPT") == 0));
}
#endif

LockFreeMapBenchmarkReport::LockFreeMapBenchmarkReport(const char* path) :
m_file(nullptr)
{
#if defined(_WIN32) || defined(__EMSCRIPTEN__)
    if (IsWindowsDeviceReport(path))
    {
        return;
    }
#endif
#ifdef _WIN32
    // 设备名可能通过路径属性检查，后续还要检查实际句柄。
    const DWORD attributes = GetFileAttributesA(path);
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_DEVICE)) == 0)
    {
        m_file = std::fopen(path, "ab");
    }
#else
    struct stat info;
    if (::stat(path, &info) == 0 ? !S_ISREG(info.st_mode) : errno != ENOENT)
    {
        return;
    }
    // 避免路径在检查后被换成管道时等待阅读者。Node 在 Windows 上截断文件需要普通写权限。
    const int descriptor = ::open(path, O_WRONLY | O_CREAT | O_NONBLOCK, 0666);
    if (descriptor >= 0)
    {
        m_file = ::fdopen(descriptor, "wb");
        if (!m_file)
        {
            ::close(descriptor);
        }
    }
#endif
}

LockFreeMapBenchmarkReport::~LockFreeMapBenchmarkReport()
{
    if (m_file)
    {
        close();
    }
}

bool LockFreeMapBenchmarkReport::valid() const
{
    if (!m_file)
    {
        return false;
    }
#ifdef _WIN32
    const int descriptor = _fileno(m_file);
    return descriptor >= 0 && GetFileType(reinterpret_cast<HANDLE>(_get_osfhandle(descriptor))) == FILE_TYPE_DISK;
#else
    struct stat info;
    return ::fstat(::fileno(m_file), &info) == 0 && S_ISREG(info.st_mode);
#endif
}

std::streambuf* LockFreeMapBenchmarkReport::start(const LockFreeMapBenchmarkReport* measurement)
{
    if (!valid() || (measurement && !measurement->valid()))
    {
        return nullptr;
    }
#ifdef _WIN32
    const int descriptor = _fileno(m_file);
    if (measurement)
    {
        BY_HANDLE_FILE_INFORMATION warmup, actual;
        if (!GetFileInformationByHandle(reinterpret_cast<HANDLE>(_get_osfhandle(descriptor)), &warmup) ||
            !GetFileInformationByHandle(reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(measurement->m_file))), &actual) ||
            (warmup.dwVolumeSerialNumber == actual.dwVolumeSerialNumber &&
            warmup.nFileIndexHigh == actual.nFileIndexHigh && warmup.nFileIndexLow == actual.nFileIndexLow))
        {
            return nullptr;
        }
    }
    return _chsize_s(descriptor, 0) == 0 ? this : nullptr;
#else
    const int descriptor = ::fileno(m_file);
    if (measurement)
    {
        struct stat warmup, actual;
        if (::fstat(descriptor, &warmup) != 0 || ::fstat(::fileno(measurement->m_file), &actual) != 0 ||
            (warmup.st_dev == actual.st_dev && warmup.st_ino == actual.st_ino))
        {
            return nullptr;
        }
    }
    return ::ftruncate(descriptor, 0) == 0 ? this : nullptr;
#endif
}

bool LockFreeMapBenchmarkReport::close()
{
    if (!m_file)
    {
        return false;
    }
    const bool written = std::ferror(m_file) == 0;
    const int result = std::fclose(m_file);
    m_file = nullptr;
    return written && result == 0;
}

LockFreeMapBenchmarkReport::int_type LockFreeMapBenchmarkReport::overflow(int_type character)
{
    if (traits_type::eq_int_type(character, traits_type::eof()))
    {
        return traits_type::not_eof(character);
    }
    return m_file && std::fputc(traits_type::to_char_type(character), m_file) != EOF ? character : traits_type::eof();
}

std::streamsize LockFreeMapBenchmarkReport::xsputn(const char* data, std::streamsize count)
{
    return m_file && count > 0 ? static_cast<std::streamsize>(std::fwrite(data, 1, static_cast<size_t>(count), m_file)) : 0;
}

int LockFreeMapBenchmarkReport::sync()
{
    return m_file && std::fflush(m_file) == 0 ? 0 : -1;
}

std::atomic<size_t> LockFreeMapBenchmark::m_bytes(0), LockFreeMapBenchmark::m_peak(0);
std::atomic<uint64_t> LockFreeMapBenchmark::m_newCalls(0);
int LockFreeMapBenchmark::m_iterations = 200000;
bool LockFreeMapBenchmark::m_steady = false;
bool LockFreeMapBenchmark::m_pinWorkers = false;
std::vector<uintptr_t> LockFreeMapBenchmark::m_workerMasks;

bool LockFreeMapBenchmark::initializePlacement()
{
    if (!m_pinWorkers)
    {
        return true;
    }
#ifdef _WIN32
    DWORD_PTR processMask = 0, systemMask = 0;
    DWORD bytes = 0;
    if (!GetProcessAffinityMask(GetCurrentProcess(), &processMask, &systemMask) ||
        GetLogicalProcessorInformation(nullptr, &bytes) || GetLastError() != ERROR_INSUFFICIENT_BUFFER ||
        bytes == 0 || bytes % sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION) != 0)
    {
        return false;
    }
    std::vector<SYSTEM_LOGICAL_PROCESSOR_INFORMATION> topology(bytes / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION));
    if (!GetLogicalProcessorInformation(topology.data(), &bytes))
    {
        return false;
    }
    for (size_t index = 0; index < bytes / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION); ++index)
    {
        if (topology[index].Relationship == RelationProcessorCore)
        {
            const DWORD_PTR available = topology[index].ProcessorMask & processMask;
            if (available != 0)
            {
                // 无符号运算提取最低有效位，只选择进程当前获准使用的处理器
                m_workerMasks.push_back(static_cast<uintptr_t>(available & (~available + 1)));
            }
        }
    }
    return !m_workerMasks.empty() && placeWorker(0);
#else
    return false;
#endif
}

bool LockFreeMapBenchmark::placeWorker(unsigned worker)
{
    if (!m_pinWorkers)
    {
        return true;
    }
#ifdef _WIN32
    return !m_workerMasks.empty() && SetThreadAffinityMask(GetCurrentThread(),
        static_cast<DWORD_PTR>(m_workerMasks[worker % m_workerMasks.size()])) != 0;
#else
    (void)worker;
    return false;
#endif
}

/** 在维护前校验保留量，标准库只保留当前条目，容器还可能保留旧版本
@param [in] retained 当前采得的键数或值版本数
@param [in] visible 负载要求的可见数量
@param [in] exact 标准库对照要求精确相等
@return 满足本负载的保留下界及静止空表要求时为真
*/
static bool ValidRetained(uint64_t retained, uint64_t visible, bool exact)
{
    return exact || visible == 0 ? retained == visible : retained >= visible;
}

#ifdef LOCK_FREE_MAP_BENCHMARK_STD_MUTEX
// 标准库对照不保留独立退役版本
static const bool kExactRetained = true;
#else
// 容器在显式维护前可能仍保留旧版本
static const bool kExactRetained = false;
#endif

/** 给生成报告和读取报告提供相同的阶段规模
@param [in] name 已知业务场景名称
@param [in] steady 是否正式预热并加长采样
@return 负载操作数或组合轮数，未知阶段返回零
*/
static int PhaseCount(const std::string& name, bool steady)
{
    if (name == "clear_empty")
    {
        return steady ? 2097152 : 1000;
    }
    if (name == "maintain_idle")
    {
        return steady ? 262144 : 1000;
    }
    const int factor = steady ? 40 : 1;
    if (name == "get" || name == "get_after_history" || name == "history_churn")
    {
        return 20000 * factor;
    }
    if (name == "update" || name == "erase_insert")
    {
        return 5000 * factor;
    }
    return name == "maximum" ? 10000 * factor : 0;
}

int LockFreeMapBenchmark::phase(std::ostream& report, LockFreeMapBenchmarkMap<int, int>& map, const char* name, int kind)
{
    const int count = name ? PhaseCount(name, m_steady) : 0;
    if (count <= 0 || kind < 0 || kind > 6)
    {
        return 1;
    }
#ifndef LOCK_FREE_MAP_BENCHMARK_STD_MUTEX
    const uint64_t previousRetries = map.lockFreeMapStats().casRetries;
#endif
    const uint64_t beforeNew = LockFreeMapBenchmark::m_newCalls.load();
    LockFreeMapBenchmark::m_peak.store(LockFreeMapBenchmark::m_bytes.load());
    int errors = 0;
    uint64_t checksum = 0;
    /** 执行一次被测操作，两种采样方式共用同一负载
    @param [in] iteration 当前批次中的序号
    */
    const auto perform = [&](int iteration)
    {
        int key = iteration % 128, value = -1;
        if (kind == 0)
        {
            if (!map.get(key, value) || value != key * 2)
            {
                ++errors;
            }
            checksum += value;
        }
        else if (kind == 1)
        {
            if (!map.set(key, iteration + 1000))
            {
                ++errors;
            }
        }
        else if (kind == 2)
        {
            if (!map.erase(key) || !map.set(key, key * 2))
            {
                ++errors;
            }
        }
        else if (kind == 3)
        {
            if (!map.last(key, value) || key != 127 || value != 254)
            {
                ++errors;
            }
            checksum += value;
        }
        else if (kind == 4)
        {
            if (!map.set(100000 + iteration, iteration) || !map.erase(100000 + iteration))
            {
                ++errors;
            }
        }
        else if (kind == 5)
        {
#ifndef LOCK_FREE_MAP_BENCHMARK_STD_MUTEX
            size_t released = 0;
            if (map.lockFreeMapMaintain(4096, released) != LOCK_FREE_MAP_OK || released != 0)
            {
                ++errors;
            }
#endif
        }
        else if (kind == 6)
        {
            map.clear();
        }
    };
    /** 独立检查每批的内容，恢复下一批的输入，均在计时区间外执行
    */
    const auto verify = [&]()
    {
        if (kind == 0)
        {
            const uint64_t tail = static_cast<uint64_t>(count % 128);
            const uint64_t expected = static_cast<uint64_t>(count / 128) * 128 * 127 + tail * (tail == 0 ? 0 : tail - 1);
            errors += checksum == expected ? 0 : 1;
        }
        else if (kind == 3)
        {
            errors += checksum == static_cast<uint64_t>(count) * 254 ? 0 : 1;
        }
        if (kind <= 4)
        {
            errors += map.size() == 128 ? 0 : 1;
            for (int key = 0; key < 128; ++key)
            {
                int value = -1;
                const int expected = kind == 1 ? 1000 + count - 1 - (count - 1 - key) % 128 : key * 2;
                errors += map.get(key, value) && value == expected ? 0 : 1;
                if (kind == 1 && !map.set(key, key * 2))
                {
                    ++errors;
                }
            }
        }
        else
        {
            errors += map.empty() ? 0 : 1;
            if (kind == 5)
            {
                errors += map.retainedNodeCount() == 0 && map.retainedValueCount() == 0 ? 0 : 1;
            }
        }
        checksum = 0;
    };
    const uint64_t start = LockFreeMapBenchmarkClock::nanoseconds();
    for (int iteration = 0; iteration < count; ++iteration)
    {
        perform(iteration);
    }
    const uint64_t end = LockFreeMapBenchmarkClock::nanoseconds();
    if (start == 0 || end <= start)
    {
        return 1;
    }
    const double seconds = static_cast<double>(end - start) / 1000000000.0;
    const uint64_t allocations = LockFreeMapBenchmark::m_newCalls.load() - beforeNew;
#ifndef LOCK_FREE_MAP_BENCHMARK_PLAIN
    // 仪表记录受跟踪分配的绝对字节数，含测试设施；只有分配次数取负载前后差值。
    const size_t peakBytes = m_peak.load(), liveBytes = m_bytes.load();
#endif
    // 所有资源指标取自同一批吞吐结束时，排除校验、状态复原和延迟采样。
#ifdef LOCK_FREE_MAP_BENCHMARK_STD_MUTEX
    const size_t nodes = map.retainedNodeCount(), values = map.retainedValueCount();
#else
    const LockFreeMapStats stats = map.lockFreeMapStats();
    const size_t nodes = stats.nodes.retained, values = stats.values.retained;
    const uint64_t retries = stats.casRetries - previousRetries;
#endif
    const size_t live = kind <= 4 ? 128 : 0;
    if (!ValidRetained(nodes, live, kExactRetained) || !ValidRetained(values, live, kExactRetained))
    {
        ++errors;
    }
#ifndef LOCK_FREE_MAP_BENCHMARK_STD_MUTEX
    if (stats.nodes.capacity < nodes || stats.values.capacity < values || stats.totalBytes == 0 ||
        stats.totalBytes != stats.nodes.bytes + stats.values.bytes + stats.indexBytes + stats.metadataBytes)
    {
        ++errors;
    }
#endif
    verify();
    std::vector<uint64_t> samples(count);
    // 延迟分布单独采集，每次读时钟的开销不计入批量吞吐。
    for (int iteration = 0; iteration < count; ++iteration)
    {
        const uint64_t begin = LockFreeMapBenchmarkClock::nanoseconds();
        perform(iteration);
        const uint64_t finish = LockFreeMapBenchmarkClock::nanoseconds();
        if (begin == 0 || finish < begin)
        {
            return 1;
        }
        samples[iteration] = finish - begin;
    }
    verify();
    std::sort(samples.begin(), samples.end());
    report << name << ',' << count << ',' << count / seconds << ',' << samples[count / 2] << ',' <<
    samples[count * 95 / 100] << ',' << samples[count * 99 / 100] << ',';
#ifdef LOCK_FREE_MAP_BENCHMARK_PLAIN
    (void)allocations;
    report << "NA,NA,NA,";
#else
    report << allocations << ',' << peakBytes << ',' << liveBytes << ',';
#endif
    report << nodes << ',' << values << ',';
#ifdef LOCK_FREE_MAP_BENCHMARK_STD_MUTEX
    report << "NA,NA,NA,NA,";
#else
    report << stats.nodes.capacity << ',' << stats.values.capacity << ',' << stats.totalBytes << ',' << retries << ',';
#endif
    const size_t zero = static_cast<size_t>(std::upper_bound(samples.begin(), samples.end(), UINT64_C(0)) - samples.begin());
    report << errors << ',' << zero << ',' << (zero == 0 ? "measured" : "below_resolution") << ',' << (end - start) << '\n';
    return errors;
}

/** 在校验或维护前一次采集插删负载保留的键和值
@param [in] map 已停止写入的容器
@return 保留键数与值数，标准库对照均为当前元素数
*/
static std::pair<size_t, size_t> RetainedAfterBatch(LockFreeMapBenchmarkMap<int, int>& map)
{
#ifdef LOCK_FREE_MAP_BENCHMARK_STD_MUTEX
    const size_t count = map.size();
    return std::make_pair(count, count);
#else
    const LockFreeMapStats stats = map.lockFreeMapStats();
    return std::make_pair(stats.nodes.retained, stats.values.retained);
#endif
}

/** 在计时范围外逐键验证删除确实生效，覆盖写不能掩盖删除误报成功
@param [in,out] map 已含128个键的基准表，成功时恢复原始值
@param [in] cycles 与对应计时批相同的轮数
@return 每次删除后缺失，重插后大小与内容正确时为真
*/
static bool CheckEraseCycle(LockFreeMapBenchmarkMap<int, int>& map, int cycles)
{
    for (int iteration = 0; iteration < cycles; ++iteration)
    {
        const int key = iteration % 128;
        int value = -1;
        if (!map.erase(key) || map.size() != 127 || map.get(key, value) ||
            !map.set(key, key * 2) || map.size() != 128 || !map.get(key, value) || value != key * 2)
        {
            return false;
        }
    }
    return true;
}

int LockFreeMapBenchmark::diagnoseErase(std::ostream& report)
{
#ifdef __EMSCRIPTEN__
    // 仅测试模块使用；计数包装由独立JS助手安装，不给容器增加平台接口
    if (emscripten_run_script_int("globalThis.lockFreeMapInvokeWrappers > 0 ? 1 : 0") != 1)
    {
        report << "missing_invoke_instrumentation=1\nfailures=1\n";
        return 1;
    }
#endif
    LockFreeMapBenchmarkMap<int, int> map;
    int errors = 0;
    for (int key = 0; key < 128; ++key)
    {
        errors += !map.set(key, key * 2);
    }
    if (!CheckEraseCycle(map, m_iterations))
    {
        return 1;
    }
    report << "diagnostic=erase_128\n";
    errors += phase(report, map, "erase_insert", 2);
#ifdef __EMSCRIPTEN__
    emscripten_run_script("globalThis.lockFreeMapInvokeCounts = {}; globalThis.lockFreeMapDynCallCounts = {}; globalThis.lockFreeMapInvokeFailed = false; globalThis.lockFreeMapInvokeEnabled = true;");
#endif
    const uint64_t begin = LockFreeMapBenchmarkClock::nanoseconds();
    for (int iteration = 0; iteration < m_iterations; ++iteration)
    {
        const int key = iteration % 128;
        errors += !map.erase(key);
        errors += !map.set(key, key * 2);
    }
    const uint64_t end = LockFreeMapBenchmarkClock::nanoseconds();
#ifdef __EMSCRIPTEN__
    emscripten_run_script("globalThis.lockFreeMapInvokeEnabled = false;");
    if (emscripten_run_script_int("globalThis.lockFreeMapInvokeFailed ? 1 : 0") != 0)
    {
        report << "invoke_diagnostic_failed=1\n";
        ++errors;
    }
#endif
    if (begin == 0 || end <= begin)
    {
        ++errors;
    }
    const double seconds = end > begin ? static_cast<double>(end - begin) / 1000000000.0 : 1;
    const auto retained = RetainedAfterBatch(map);
    errors += map.size() != 128 || !ValidRetained(retained.first, 128, kExactRetained) ||
        !ValidRetained(retained.second, 128, kExactRetained);
    for (int key = 0; key < 128; ++key)
    {
        int value = -1;
        errors += !map.get(key, value) || value != key * 2;
    }
    report << "erase_insert_bulk,cycles=" << m_iterations << ",cycles_per_second=" << m_iterations / seconds <<
        ",nanoseconds_per_cycle=" << seconds * 1000000000.0 / m_iterations << ",errors=" << errors << '\n';
#ifdef __EMSCRIPTEN__
    const char* bridges = emscripten_run_script_string("JSON.stringify(globalThis.lockFreeMapInvokeCounts)");
    if (bridges == nullptr)
    {
        ++errors;
    }
    else
    {
        report << "exception_bridge_unit=successful_lookups_by_wrapper_table_slot_target_name\n";
        report << "exception_bridge_counts=" << bridges << '\n';
    }
    // dynCall 在 Wasm 内部查表，只能观测转发尝试，不能混入 JS 成功查表数。
    const char* attempts = emscripten_run_script_string("JSON.stringify(globalThis.lockFreeMapDynCallCounts)");
    if (attempts == nullptr)
    {
        ++errors;
    }
    else
    {
        report << "dyn_call_attempts=" << attempts << '\n';
    }
#endif
    report << "retained_keys=" << retained.first << ",retained_values=" << retained.second << '\n';
    report << "failures=" << errors << '\n';
    return errors == 0 && report.good() ? 0 : 1;
}

int LockFreeMapBenchmark::changing(std::ostream& report, int keys, int workers)
{
    if (keys < 1 || workers < 1 || workers > 64 || (keys != 1 && (keys < workers || keys % workers != 0)))
    {
        return 1;
    }
    LockFreeMapBenchmarkMap<int, int> map;
    int errors = 0;
    const int iterations = m_iterations;
    for (int key = 0; key < keys; ++key)
    {
        if (!map.set(key, 0))
        {
            ++errors;
        }
    }
    // 测量稳定状态前预热备用值槽和索引退役
    // 计时内每次设置仍会改变值，单键容器也相同
    for (int key = 0; key < keys; ++key)
    {
        if (!map.set(key, -1))
        {
            ++errors;
        }
    }
    std::atomic<int> failures(0);
    // 线程只写自己的结束时刻，汇合后由主线程取最大值。
    uint64_t finished[64] = {};
    uint64_t allocationEnds[64] = {};

    /** 执行当前工作者的真实值覆盖负载，将失败累计到failures
    @param [in] worker 从零起的线程编号
    */
    const auto work = [&](int worker)
    {
        for (int iteration = 0; iteration < iterations; ++iteration)
        {
            const int key = (iteration * workers + worker) % keys;
            if (!map.set(key, iteration * workers + worker + 1))
            {
                failures.fetch_add(1);
            }
        }
    };
#ifndef LOCK_FREE_MAP_BENCHMARK_SINGLE
    std::atomic<bool> start(false);
    std::atomic<int> ready(0);
    bool runWorkers = false;
    std::vector<LockFreeMapTestThread> threads;
    threads.reserve(workers);
    LockFreeMapTestThreadGroup cleanup(threads, &start);
    if (workers > 1)
    {
        try
        {
            for (int worker = 0; worker < workers; ++worker)
            {
                /** 完成处理器放置和共同起跑后执行work，结果在join后读取
                */
                threads.push_back(LockFreeMapTestThread([&, worker]()
                {
                    if (!placeWorker(static_cast<unsigned>(worker)))
                    {
                        failures.fetch_add(1);
                    }
                    ready.fetch_add(1);
                    while (!start.load())
                    {
                        std::this_thread::yield();
                    }
                    if (!runWorkers)
                    {
                        return;
                    }
                    try
                    {
                        work(worker);
                    }
                    catch (...)
                    {
                        failures.fetch_add(1);
                    }
                    finished[worker] = LockFreeMapBenchmarkClock::nanoseconds();
                    allocationEnds[worker] = LockFreeMapBenchmark::m_newCalls.load();
                }));
            }
        }
        catch (...)
        {
            return 1;
        }
        // 只有全部线程就绪才允许执行负载。错误退出由守卫负责开门和汇合。
        const uint64_t waiting = LockFreeMapBenchmarkClock::nanoseconds();
        for (;;)
        {
            const bool arrived = ready.load() == workers;
            const uint64_t current = LockFreeMapBenchmarkClock::nanoseconds();
            if (!waiting || current < waiting || current - waiting >= UINT64_C(10000000000))
            {
                return 1;
            }
            if (arrived)
            {
                break;
            }
            std::this_thread::yield();
        }
        if (failures.load() != 0)
        {
            return 1;
        }
        runWorkers = true;
    }
#else
    if (workers != 1)
    {
        return 1;
    }
#endif
    const uint64_t beforeNew = LockFreeMapBenchmark::m_newCalls.load();
    const uint64_t begin = LockFreeMapBenchmarkClock::nanoseconds();
#ifndef LOCK_FREE_MAP_BENCHMARK_SINGLE
    start.store(true);
#endif
    if (workers == 1)
    {
        work(0);
        finished[0] = LockFreeMapBenchmarkClock::nanoseconds();
        allocationEnds[0] = LockFreeMapBenchmark::m_newCalls.load();
    }
#ifndef LOCK_FREE_MAP_BENCHMARK_SINGLE
    for (size_t index = 0; index < threads.size(); ++index)
    {
        if (!threads[index].join())
        {
            ++errors;
        }
    }
#endif
    uint64_t end = begin;
    uint64_t lastAllocation = beforeNew;
    for (int worker = 0; worker < workers; ++worker)
    {
        if (begin == 0 || finished[worker] <= begin)
        {
            return 1;
        }
        end = (std::max)(end, finished[worker]);
        lastAllocation = (std::max)(lastAllocation, allocationEnds[worker]);
    }
    const uint64_t elapsed = end - begin;
    const uint64_t allocations = lastAllocation - beforeNew;
    const size_t retained = map.retainedValueCount();
    errors += map.size() != static_cast<size_t>(keys) || !ValidRetained(retained, keys, kExactRetained);
    errors += failures.load();
    for (int key = 0; key < keys; ++key)
    {
        int value = 0;
        // 同键时最终提交者可以是任一线程，分键时由全局序号唯一确定。
        const int total = iterations * workers;
        const int highest = total - (total - 1 - key) % keys;
        if (!map.get(key, value) || (keys == 1 ? (value <= total - workers || value > total) : value != highest))
        {
            ++errors;
        }
    }
#ifndef LOCK_FREE_MAP_BENCHMARK_STD_MUTEX
    size_t released = 0;
    errors += map.lockFreeMapMaintain(65536, released) != LOCK_FREE_MAP_OK;
    if (map.retainedValueCount() != static_cast<size_t>(keys))
    {
        ++errors;
    }
#endif
    report << "changing,keys=" << keys << ",threads=" << workers << ",operations=" << iterations * workers <<
        ",ops_per_second=" << static_cast<double>(iterations) * workers * 1000000000.0 / elapsed <<
        ",new_calls=";
#ifdef LOCK_FREE_MAP_BENCHMARK_PLAIN
    (void)allocations;
    report << "NA";
#else
    report << allocations;
#endif
    report << ",retained=" << retained << ",errors=" << errors << ",elapsed_ns=" << elapsed << '\n';
    return errors;
}

int LockFreeMapBenchmark::randomUpdates(std::ostream& report, int keys)
{
    if (keys < 1)
    {
        return 1;
    }
    const int iterations = m_iterations;
    const uint32_t seed = 179424673;
    uint32_t state = seed;
    std::vector<int> sequence(iterations), expected(keys, 0);
    LockFreeMapBenchmarkMap<int, int> map;
    int errors = 0;
    for (int key = 0; key < keys; ++key)
    {
        errors += !map.set(key, 0);
        errors += !map.set(key, 0);
    }
    for (int index = 0; index < iterations; ++index)
    {
        state = state * 1664525u + 1013904223u;
        sequence[index] = static_cast<int>((state >> 8) % keys);
        expected[sequence[index]] = index + 1;
    }
    const uint64_t beforeNew = LockFreeMapBenchmark::m_newCalls.load();
    const uint64_t begin = LockFreeMapBenchmarkClock::nanoseconds();
    for (int index = 0; index < iterations; ++index)
    {
        errors += !map.set(sequence[index], index + 1);
    }
    const uint64_t end = LockFreeMapBenchmarkClock::nanoseconds();
    if (begin == 0 || end <= begin)
    {
        return 1;
    }
    const uint64_t elapsed = end - begin;
    const uint64_t allocations = LockFreeMapBenchmark::m_newCalls.load() - beforeNew;
    const size_t retained = map.retainedValueCount();
    errors += map.size() != static_cast<size_t>(keys) || !ValidRetained(retained, keys, kExactRetained);
    for (int key = 0; key < keys; ++key)
    {
        int value = -1;
        errors += !map.get(key, value) || value != expected[key];
    }
#ifndef LOCK_FREE_MAP_BENCHMARK_STD_MUTEX
    size_t released = 0;
    errors += map.lockFreeMapMaintain(65536, released) != LOCK_FREE_MAP_OK;
    errors += map.retainedValueCount() != static_cast<size_t>(keys);
#endif
    report << "random_updates,keys=" << keys << ",threads=1,seed=" << seed << ",operations=" << iterations <<
        ",ops_per_second=" << static_cast<double>(iterations) * 1000000000.0 / elapsed << ",new_calls=";
#ifdef LOCK_FREE_MAP_BENCHMARK_PLAIN
    (void)allocations;
    report << "NA";
#else
    report << allocations;
#endif
    report << ",retained=" << retained << ",errors=" << errors << ",elapsed_ns=" << elapsed << '\n';
    return errors;
}

int LockFreeMapBenchmark::longKeyChurn(std::ostream& report)
{
    LockFreeMapBenchmarkMap<std::string, int> map;
    const std::string key(4096, 'k');
    const int iterations = m_iterations / 4;
    const std::string query(4096, 'k');
    std::string other(query);
    other[4095] = 'x';
    int value = 0;
    if (!map.set(key, -1) || map.size() != 1 || !map.get(query, value) || value != -1 ||
        map.get(other, value) || !map.erase(query) || !map.empty() || map.get(key, value) || map.erase(key))
    {
        return 1;
    }
    int errors = 0;
    const uint64_t beforeNew = m_newCalls.load();
    const uint64_t begin = LockFreeMapBenchmarkClock::nanoseconds();
    for (int index = 0; index < iterations; ++index)
    {
        if (!map.set(key, index) || !map.erase(key))
        {
            ++errors;
        }
    }
    const uint64_t end = LockFreeMapBenchmarkClock::nanoseconds();
    if (begin == 0 || end <= begin)
    {
        return 1;
    }
    const uint64_t elapsed = end - begin;
    const uint64_t allocations = m_newCalls.load() - beforeNew;
    errors += map.empty() && !map.get(query, value) && !map.erase(query) ? 0 : 1;
    report << "long_key_churn,keys=1,threads=1,operations=" << iterations * 2 << ",ops_per_second=" <<
        static_cast<double>(iterations) * 2 * 1000000000.0 / elapsed << ",new_calls=";
#ifdef LOCK_FREE_MAP_BENCHMARK_PLAIN
    (void)allocations;
    report << "NA";
#else
    report << allocations;
#endif
    report << ",errors=" << errors << ",elapsed_ns=" << elapsed << '\n';
    return errors;
}

int LockFreeMapBenchmark::timerOverhead(std::ostream& report, int count)
{
    if (count < 1)
    {
        return 1;
    }
    std::vector<uint64_t> samples(count);
    const uint64_t start = LockFreeMapBenchmarkClock::nanoseconds();
    for (int index = 0; index < count; ++index)
    {
        const uint64_t begin = LockFreeMapBenchmarkClock::nanoseconds();
        const uint64_t end = LockFreeMapBenchmarkClock::nanoseconds();
        if (begin == 0 || end < begin)
        {
            return 1;
        }
        samples[index] = end - begin;
    }
    const uint64_t end = LockFreeMapBenchmarkClock::nanoseconds();
    if (start == 0 || end <= start)
    {
        return 1;
    }
    const uint64_t elapsed = end - start;
    uint64_t checksum = 0;
    for (int index = 0; index < count; ++index)
    {
        checksum += samples[index];
    }
    report << "timer_only,iterations=" << count << ",ops_per_second=" <<
        static_cast<double>(count) * 1000000000.0 / elapsed << ",ns_per_iteration=" <<
        static_cast<double>(elapsed) / count << ",checksum=" << checksum << ",elapsed_ns=" << elapsed << '\n';
    return 0;
}

int LockFreeMapBenchmark::eraseInsertBulk(std::ostream& report)
{
    LockFreeMapBenchmarkMap<int, int> map;
    int errors = 0;
    for (int key = 0; key < 128; ++key)
    {
        errors += !map.set(key, key * 2);
    }
    // 对照和容器均在计时外逐轮验证相同序列，计时循环中不读时钟或输出报告
    if (!CheckEraseCycle(map, m_iterations))
    {
        return 1;
    }
    const uint64_t allocations = m_newCalls.load();
    const uint64_t begin = LockFreeMapBenchmarkClock::nanoseconds();
    for (int iteration = 0; iteration < m_iterations; ++iteration)
    {
        const int key = iteration % 128;
        errors += !map.erase(key);
        errors += !map.set(key, key * 2);
    }
    const uint64_t end = LockFreeMapBenchmarkClock::nanoseconds();
    if (begin == 0 || end <= begin)
    {
        return 1;
    }
    const uint64_t allocated = m_newCalls.load() - allocations;
    const auto retained = RetainedAfterBatch(map);
    errors += map.size() != 128 || !ValidRetained(retained.first, 128, kExactRetained) ||
        !ValidRetained(retained.second, 128, kExactRetained);
    for (int key = 0; key < 128; ++key)
    {
        int value = -1;
        errors += !map.get(key, value) || value != key * 2;
    }
    report << "erase_insert_bulk,keys=128,threads=1,cycles=" << m_iterations << ",ops_per_second=" <<
        static_cast<double>(m_iterations) * 1000000000.0 / (end - begin) << ",new_calls=";
#ifdef LOCK_FREE_MAP_BENCHMARK_PLAIN
    (void)allocated;
    report << "NA";
#else
    report << allocated;
#endif
    report << ",retained_keys=" << retained.first << ",retained_values=" << retained.second << ",errors=" << errors << ",elapsed_ns=" << (end - begin) << '\n';
    return errors;
}

/** 输出常规吞吐、回收和逐线程报告的目标、线程模型及分配仪表口径
@param [in,out] report 已打开的独立报告
@param [in] container 本场景实际调用的容器名
*/
static void WriteBenchmarkTarget(std::ostream& report, const char* container)
{
    // 平台、指针位宽和构建方式都必须一致，防止跨目标合并中位数。
    report << "target=";
#if defined(__EMSCRIPTEN__)
    report << "wasm";
#ifdef __wasm_exception_handling__
    report << "-native-exceptions";
#else
    report << "-js-exceptions";
#endif
#ifdef __EMSCRIPTEN_PTHREADS__
    report << "-pthread";
#else
    report << "-single";
#endif
#elif defined(_WIN32)
    report << "windows";
#elif defined(__ANDROID__)
    report << "android";
#elif defined(__APPLE__) && TARGET_OS_IPHONE && TARGET_OS_SIMULATOR
    report << "ios-simulator";
#elif defined(__APPLE__) && TARGET_OS_IPHONE
    report << "ios";
#elif defined(__APPLE__)
    report << "mac";
#else
    report << "linux";
#endif
#if defined(__aarch64__) || defined(__arm__) || defined(_M_ARM) || defined(_M_ARM64)
    report << "-arm";
#elif !defined(__EMSCRIPTEN__)
    report << "-x86";
#endif
    report << sizeof(void*) * 8;
#ifdef NDEBUG
    report << "-release";
#else
    report << "-checked";
#endif
#if defined(__clang__) && defined(_MSC_VER)
    report << "-clangcl" << __clang_major__;
#elif defined(_MSC_VER)
    report << "-msvc" << _MSC_VER;
#elif defined(__clang__)
    report << "-clang" << __clang_major__;
#else
    report << "-gcc" << __GNUC__;
#endif
    report << '\n';
    report << "container=" << container << '\n';
#ifdef LOCK_FREE_MAP_BENCHMARK_SINGLE
    report << "thread_model=single\n";
#else
    report << "thread_model=concurrent\n";
#endif
#ifdef LOCK_FREE_MAP_BENCHMARK_PLAIN
    report << "allocator_instrumentation=disabled\n";
#else
    report << "allocator_instrumentation=enabled\n";
#endif
}

/** 保持原有阶段输入，仅在所有独立检查通过后返回成功
*/
int LockFreeMapBenchmark::run(std::ostream& report)
{
#ifdef LOCK_FREE_MAP_BENCHMARK_STD_MUTEX
    WriteBenchmarkTarget(report, "std_map_mutex");
    // 标准库对照没有显式维护接口
    report << "interface_set=std_mutex\n";
#else
    WriteBenchmarkTarget(report, "lock_free_map");
    report << "interface_set=full\n";
#endif
    report << "rate_units=cycles_per_second:erase_insert|history_churn|erase_insert_bulk,calls_per_second:other_business_rows\n";
    report << "phase,iterations,ops_per_second,p50_ns,p95_ns,p99_ns,new_calls,peak_bytes,live_bytes,retained_keys,retained_values,node_capacity,value_capacity,managed_bytes,retries,errors,zero_samples,latency_status,elapsed_ns\n";
    // 先初始化当前报告流的整数和浮点格式化状态，再观察容器生命周期净申请
    // 运行库可能把这部分缓存持有到报告流析构，必须与容器保留量分开记录
    const size_t beforeFormat = m_bytes.load();
    report << "format_warmup=" << static_cast<uint64_t>(0) << '/' << 0.0 << '\n';
#ifdef LOCK_FREE_MAP_BENCHMARK_PLAIN
    (void)beforeFormat;
    report << "format_warmup_bytes=NA\n";
#else
    report << "format_warmup_bytes=" << m_bytes.load() - beforeFormat << '\n';
#endif
    report << "measurement_iterations=" << m_iterations << '\n';
    report << "steady_measurement=" << (m_steady ? 1 : 0) << '\n';
    report << "worker_placement=" << (m_pinWorkers ? "windows:" : "runtime");
    for (size_t index = 0; index < m_workerMasks.size(); ++index)
    {
        report << (index == 0 ? "" : "/") << m_workerMasks[index];
    }
    report << '\n';
    report << "bulk_erase_insert=1\n";
    const size_t initialBytes = LockFreeMapBenchmark::m_bytes.load();
    int errors = 0;
    try
    {
#ifndef LOCK_FREE_MAP_BENCHMARK_PLAIN
        // 在计时前独立确认非抛出申请和对应释放使用同一个字节跟踪器
        for (int array = 0; array < 2; ++array)
        {
            const uint64_t before = m_newCalls.load();
            void* memory = array == 0 ? ::operator new(31, std::nothrow) : ::operator new[](31, std::nothrow);
            const bool tracked = memory != nullptr && m_newCalls.load() == before + 1 && m_bytes.load() == initialBytes + 31;
            if (array == 0)
            {
                ::operator delete(memory, std::nothrow);
            }
            else
            {
                ::operator delete[](memory, std::nothrow);
            }
            if (!tracked || m_bytes.load() != initialBytes)
            {
                ++errors;
            }
        }
#endif
        LockFreeMapBenchmarkMap<int, int> map;
        // 先核对缺失键、空末项和重复删除，失败不能进入有效吞吐对照
        int absentKey = 0, absentValue = 0;
        errors += !map.empty() || map.get(0, absentValue) || map.erase(0) || map.last(absentKey, absentValue);
        errors += !map.set(-1, 42) || !map.erase(-1) || map.erase(-1) || !map.empty() || map.get(-1, absentValue);
        for (int key = 0; key < 128; ++key)
        {
            if (!map.set(key, key * 2))
            {
                ++errors;
            }
        }
        errors += LockFreeMapBenchmark::phase(report, map, "get", 0);
        errors += LockFreeMapBenchmark::phase(report, map, "update", 1);
        errors += !CheckEraseCycle(map, PhaseCount("erase_insert", m_steady));
        errors += LockFreeMapBenchmark::phase(report, map, "erase_insert", 2);
        errors += LockFreeMapBenchmark::phase(report, map, "maximum", 3);
        // 检查整批临时高键的可见性，正式计时仍只检查返回值。
        const int highEnd = 100000 + PhaseCount("history_churn", m_steady);
        for (int key = 100000; key < highEnd; ++key)
        {
            int value = -1;
            if (map.get(key, value) || !map.set(key, key - 100000) || map.size() != 129 ||
                !map.get(key, value) || value != key - 100000 || !map.erase(key) ||
                map.get(key, value) || map.size() != 128)
            {
                ++errors;
            }
        }
        errors += LockFreeMapBenchmark::phase(report, map, "history_churn", 4);
        errors += LockFreeMapBenchmark::phase(report, map, "get_after_history", 0);
        // 非空清空及重建在单线程整批用例中测量，这里只测空表和无待回收项的维护。
        map.clear();
#ifndef LOCK_FREE_MAP_BENCHMARK_STD_MUTEX
        size_t released = 0;
        errors += map.lockFreeMapMaintain(65536, released) != LOCK_FREE_MAP_OK;
#endif
        errors += LockFreeMapBenchmark::phase(report, map, "clear_empty", 6);
#ifndef LOCK_FREE_MAP_BENCHMARK_STD_MUTEX
        errors += LockFreeMapBenchmark::phase(report, map, "maintain_idle", 5);
#endif
        map.clearAndFreeMemory();
#ifdef LOCK_FREE_MAP_BENCHMARK_PLAIN
        report << "explicit_free_bytes=NA\n";
#else
        report << "explicit_free_bytes=" << LockFreeMapBenchmark::m_bytes.load() << '\n';
#endif
        errors += LockFreeMapBenchmark::changing(report, 1, 1);
        errors += LockFreeMapBenchmark::changing(report, 128, 1);
        errors += LockFreeMapBenchmark::changing(report, 4096, 1);
#ifndef LOCK_FREE_MAP_BENCHMARK_SINGLE
        errors += LockFreeMapBenchmark::changing(report, 128, 4);
        errors += LockFreeMapBenchmark::changing(report, 128, 8);
        errors += LockFreeMapBenchmark::changing(report, 1, 4);
#endif
        errors += LockFreeMapBenchmark::randomUpdates(report, 128);
        errors += LockFreeMapBenchmark::randomUpdates(report, 4096);
        errors += LockFreeMapBenchmark::longKeyChurn(report);
        errors += LockFreeMapBenchmark::eraseInsertBulk(report);
#ifndef LOCK_FREE_MAP_BENCHMARK_PLAIN
        const size_t beforeTimers = m_bytes.load();
#endif
        errors += LockFreeMapBenchmark::timerOverhead(report, 5000);
#ifndef LOCK_FREE_MAP_BENCHMARK_PLAIN
        errors += m_bytes.load() == beforeTimers ? 0 : 1;
#endif
        errors += LockFreeMapBenchmark::timerOverhead(report, 200000);
#ifndef LOCK_FREE_MAP_BENCHMARK_PLAIN
        errors += m_bytes.load() == beforeTimers ? 0 : 1;
#endif
    }
    catch (...)
    {
        ++errors;
    }
#ifdef LOCK_FREE_MAP_BENCHMARK_PLAIN
    report << "destruction_delta_bytes=NA\n";
#else
    report << "destruction_delta_bytes=" << static_cast<int64_t>(LockFreeMapBenchmark::m_bytes.load()) - static_cast<int64_t>(initialBytes) << '\n';
#endif
    if (LockFreeMapBenchmark::m_bytes.load() != initialBytes)
    {
        ++errors;
    }
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS memory = {};
    memory.cb = sizeof(memory);
    DWORD handles = 0;
    FILETIME created, exited, kernel, user;
    if (!GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory)) ||
        !GetProcessHandleCount(GetCurrentProcess(), &handles) || !GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user))
    {
        ++errors;
    }
    else
    {
        const uint64_t cpu = (static_cast<uint64_t>(kernel.dwHighDateTime) << 32) + kernel.dwLowDateTime +
        (static_cast<uint64_t>(user.dwHighDateTime) << 32) + user.dwLowDateTime;
        report << "process_peak_working_set=" << memory.PeakWorkingSetSize << " handles=" << handles << " cpu_100ns=" << cpu << '\n';
    }
#endif
#ifndef LOCK_FREE_MAP_BENCHMARK_SINGLE
    if (LockFreeMapTestThread::m_errors.load() != 0)
    {
        ++errors;
    }
#endif
    report << "failures=" << errors << '\n';
    return errors == 0 && report.good() ? 0 : 1;
}

bool LockFreeMapBenchmark::validWorkload(const std::vector<std::string>& fields, unsigned iterations, bool steady, bool single, unsigned& count)
{
    if (fields.size() < 3 || iterations == 0)
    {
        return false;
    }
    const std::string& name = fields[0];
    count = 0;
    size_t column = 1;
    std::string prefix;
    if (name == "changing")
    {
        const bool one = fields[2] == "threads=1";
        const bool four = !single && fields[2] == "threads=4";
        const bool eight = !single && fields[2] == "threads=8";
        if (fields.size() != 8 || !((one && (fields[1] == "keys=1" || fields[1] == "keys=128" || fields[1] == "keys=4096")) ||
            (four && (fields[1] == "keys=1" || fields[1] == "keys=128")) || (eight && fields[1] == "keys=128")))
        {
            return false;
        }
        count = iterations * (one ? 1 : four ? 4 : 8);
        column = 3;
        prefix = "operations=";
    }
    else if (name == "random_updates")
    {
        if (fields.size() != 9 || (fields[1] != "keys=128" && fields[1] != "keys=4096") ||
            fields[2] != "threads=1" || fields[3] != "seed=179424673")
        {
            return false;
        }
        count = iterations;
        column = 4;
        prefix = "operations=";
    }
    else if (name == "long_key_churn" || name == "erase_insert_bulk")
    {
        const bool longKey = name == "long_key_churn";
        if (fields.size() != (longKey ? 7 : 9) || fields[1] != (longKey ? "keys=1" : "keys=128") || fields[2] != "threads=1")
        {
            return false;
        }
        count = longKey ? iterations / 2 : iterations;
        column = 3;
        prefix = longKey ? "operations=" : "cycles=";
    }
    else
    {
        if (fields.size() != 18)
        {
            return false;
        }
        count = static_cast<unsigned>(PhaseCount(name, steady));
        if (count == 0)
        {
            return false;
        }
    }
    // 数量由已验证的模式推导，再逐字核对，不接受符号、尾随字符或溢出文本
    std::ostringstream expected;
    expected << prefix << count;
    return expected.good() && fields[column] == expected.str();
}

/** 严格解析计数，拒绝负值、尾随文本和溢出
@param [in] field 十进制字段
@param [out] value 解析值
@return 每个字符合法且可表示时为真
*/
static bool ReadCount(const std::string& field, uint64_t& value)
{
    value = 0;
    for (size_t i = 0; i < field.size(); ++i)
    {
        const unsigned digit = static_cast<unsigned>(field[i] - '0');
        if (digit > 9 || value > ((std::numeric_limits<uint64_t>::max)() - digit) / 10)
        {
            return false;
        }
        value = value * 10 + digit;
    }
    return !field.empty();
}

/** 校验报告中的正计时量，拒绝零、非有限值及尾随文本
@param [in] field 指标字段
@param [out] result 实际测量值
@return 字段合法返回真
*/
static bool ReadRate(const std::string& field, double& result)
{
    if (field.empty() || field.find_first_not_of("0123456789eE+-.") != std::string::npos)
    {
        return false;
    }
    char* end = nullptr;
    errno = 0;
    result = std::strtod(field.c_str(), &end);
    return errno == 0 && end == field.c_str() + field.size() && result > 0 && result <= (std::numeric_limits<double>::max)();
}

/** 读取完整报告行，兼容本机和其他平台换行
@param [in,out] input 报告流
@param [out] line 不含行尾的内容
@return 成功且不含空行、零字符或空尾列时为真
*/
static bool ReadReportLine(std::istream& input, std::string& line)
{
    if (!std::getline(input, line))
    {
        return false;
    }
    if (!line.empty() && line.back() == '\r')
    {
        line.pop_back();
    }
    return !line.empty() && line.back() != ',' && line.find('\0') == std::string::npos;
}

/** 核对与本程序写出规则一致的目标平台、位宽、构建配置和编译器版本
@param [in] target 完整目标记录
@return 四部分均可识别且版本为正整数时返回真
*/
static bool ValidTarget(const std::string& target)
{
    const char* const platforms[] = {
        "windows-x86", "windows-arm", "android-x86", "android-arm", "linux-x86", "linux-arm",
        "ios-arm", "ios-simulator-arm", "ios-simulator-x86", "mac-arm", "mac-x86",
        "wasm-js-exceptions-pthread", "wasm-js-exceptions-single",
        "wasm-native-exceptions-pthread", "wasm-native-exceptions-single"
    };
    const size_t mode = target.rfind("-release-") != std::string::npos ? target.rfind("-release-") : target.rfind("-checked-");
    if (mode == std::string::npos || mode < 10)
    {
        return false;
    }
    const std::string width = target.substr(mode - 2, 2);
    if (width != "32" && width != "64")
    {
        return false;
    }
    if (width == "32" && (target.find("target=mac-") == 0 || target.find("target=ios-") == 0))
    {
        return false;
    }
    bool known = false;
    for (size_t index = 0; index < sizeof(platforms) / sizeof(platforms[0]); ++index)
    {
        if (target.compare(0, mode - 2, std::string("target=") + platforms[index]) == 0)
        {
            known = true;
            break;
        }
    }
    const size_t digits = target.find_first_of("0123456789", mode + 9);
    if (!known || digits == std::string::npos)
    {
        return false;
    }
    const std::string compiler = target.substr(mode + 9, digits - mode - 9);
    uint64_t version = 0;
    return (compiler == "msvc" || compiler == "clangcl" || compiler == "clang" || compiler == "gcc") &&
        ReadCount(target.substr(digits), version) && version != 0;
}

/** 核对线程放置记录
@param [in] line 放置记录
@param [in] target 目标和位宽
@param [in] steady 是否完整预热
@return 运行库调度或合法的 Windows 单核掩码序列返回真
*/
static bool ValidPlacement(const std::string& line, const std::string& target, bool steady)
{
    if (line == "worker_placement=runtime")
    {
        return true;
    }
    const std::string prefix = "worker_placement=windows:";
    if (!steady || target.find("target=windows-") != 0 || line.find(prefix) != 0)
    {
        return false;
    }
    const bool narrow = target.find("32-") != std::string::npos;
    uint64_t used = 0;
    size_t start = prefix.size();
    for (;;)
    {
        const size_t end = line.find('/', start);
        uint64_t mask = 0;
        if (!ReadCount(line.substr(start, end - start), mask) || mask == 0 || (mask & (mask - 1)) != 0 ||
            (used & mask) != 0 || (narrow && mask > (std::numeric_limits<uint32_t>::max)())) { return false; }
        used |= mask;
        if (end == std::string::npos)
        {
            return true;
        }
        start = end + 1;
    }
}

/** 验证 Windows 进程诊断字段
@param [in] line 进程诊断记录
@param [in] sizeLimit 生成报告平台的最大 size_t 值
@return 工作集和句柄数分别符合 SIZE_T 和 DWORD 的宽度且三个字段均完整时为真
*/
static bool ValidProcessSample(const std::string& line, uint64_t sizeLimit)
{
    const char* const names[] = { "process_peak_working_set=", "handles=", "cpu_100ns=" };
    size_t start = 0;
    for (size_t index = 0; index < 3; ++index)
    {
        const std::string prefix(names[index]);
        if (line.compare(start, prefix.size(), prefix) != 0)
        {
            return false;
        }
        start += prefix.size();
        const size_t end = line.find(' ', start);
        uint64_t count = 0;
        if (!ReadCount(line.substr(start, end - start), count) || (end == std::string::npos) != (index == 2) ||
            (index == 0 && count > sizeLimit) || (index == 1 && count > UINT32_MAX))
        {
            return false;
        }
        if (end != std::string::npos)
        {
            start = end + 1;
        }
    }
    return true;
}

bool LockFreeMapBenchmark::read(const char* path, std::map<std::string, std::pair<double, unsigned>>& output, unsigned& outputIterations,
    bool& outputSteady, std::string& outputPlacement)
{
    // 每份报告从空表独立解析，全部核对成功后才替换调用方的输出。
    std::map<std::string, std::pair<double, unsigned>> values;
    unsigned iterations = 0;
    bool steady = false;
    std::string placement;
    if (path == nullptr || *path == 0)
    {
        return false;
    }
    std::ifstream input(path, std::ios::binary);
    std::string line;
    // 按写入顺序解析正式报告，拒绝未知、缺失或重复的元数据。
    std::string target;
    if (!ReadReportLine(input, line) || line != "sample=measurement" ||
        !ReadReportLine(input, target) || !ValidTarget(target) ||
        !ReadReportLine(input, line) || (line != "container=std_map_mutex" && line != "container=lock_free_map")) { return false; }
    const bool stdMutex = line == "container=std_map_mutex";
    // 跨位宽比较时依据报告生产端的 size_t 限制，不能用读取端的 sizeof(size_t)。
    const uint64_t sizeLimit = target.find("32-") != std::string::npos ? UINT32_MAX : UINT64_MAX;
    if (!ReadReportLine(input, line) || (line != "thread_model=single" && line != "thread_model=concurrent"))
    {
        return false;
    }
    const bool single = line == "thread_model=single";
    if ((target.find("-single") != std::string::npos) != single)
    {
        return false;
    }
    if (!ReadReportLine(input, line) || line != "allocator_instrumentation=disabled" ||
        !ReadReportLine(input, line) || line != (stdMutex ? "interface_set=std_mutex" : "interface_set=full") ||
        !ReadReportLine(input, line) || line != "rate_units=cycles_per_second:erase_insert|history_churn|erase_insert_bulk,calls_per_second:other_business_rows" ||
        !ReadReportLine(input, line) || line != "phase,iterations,ops_per_second,p50_ns,p95_ns,p99_ns,new_calls,peak_bytes,live_bytes,retained_keys,retained_values,node_capacity,value_capacity,managed_bytes,retries,errors,zero_samples,latency_status,elapsed_ns" ||
        !ReadReportLine(input, line) || line != "format_warmup=0/0" ||
        !ReadReportLine(input, line) || line != "format_warmup_bytes=NA" ||
        !ReadReportLine(input, line)) { return false; }
    if (line == "measurement_iterations=200000")
    {
        iterations = 200000;
    }
    else if (line == "measurement_iterations=4000000")
    {
        iterations = 4000000;
    }
    else
    {
        return false;
    }
    if (!ReadReportLine(input, line) || (line != "steady_measurement=0" && line != "steady_measurement=1"))
    {
        return false;
    }
    steady = line == "steady_measurement=1";
    if ((steady && iterations != 4000000) || !ReadReportLine(input, placement) || !ValidPlacement(placement, target, steady) ||
        !ReadReportLine(input, line) || line != "bulk_erase_insert=1") { return false; }

    unsigned timers = 0;
    bool freed = false;
    while (timers < 2)
    {
        if (!ReadReportLine(input, line))
        {
            return false;
        }
        if (line == "explicit_free_bytes=NA")
        {
            if (freed || values.size() != (stdMutex ? 7U : 8U))
            {
                return false;
            }
            freed = true;
            continue;
        }
        std::vector<std::string> fields;
        std::istringstream row(line);
        std::string field;
        while (std::getline(row, field, ','))
        {
            fields.push_back(field);
        }
        uint64_t integer = 0;
        double value = 0;
        if (!fields.empty() && fields[0] == "timer_only")
        {
            uint64_t timerElapsed = 0;
            double duration = 0;
            if (!freed || fields.size() != 6 || fields[1] != (timers ? "iterations=200000" : "iterations=5000") ||
                fields[2].find("ops_per_second=") != 0 || !ReadRate(fields[2].substr(15), value) ||
                fields[3].find("ns_per_iteration=") != 0 || !ReadRate(fields[3].substr(17), duration) ||
                fields[4].find("checksum=") != 0 || !ReadCount(fields[4].substr(9), integer) ||
                fields[5].find("elapsed_ns=") != 0 || !ReadCount(fields[5].substr(11), timerElapsed) ||
                timerElapsed == 0 || integer > timerElapsed)
            {
                return false;
            }
            // 从同一个正整数纳秒数复算两列，允许默认六位有效数字的输出舍入。
            const double count = timers ? 200000.0 : 5000.0;
            const double expectedRate = count * 1000000000.0 / timerElapsed;
            const double expectedDuration = timerElapsed / count;
            if (value < expectedRate * 0.999994 || value > expectedRate * 1.000006 ||
                duration < expectedDuration * 0.999994 || duration > expectedDuration * 1.000006)
            {
                return false;
            }
            ++timers;
            continue;
        }
        if (fields.empty())
        {
            return false;
        }
        const bool named = fields.back().find("elapsed_ns=") == 0;
        uint64_t elapsed = 0;
        if (named == (fields.size() == 19) || !ReadCount(fields.back().substr(named ? 11 : 0), elapsed) || elapsed < 1000000)
        {
            return false;
        }
        fields.pop_back();
        unsigned operations = 0;
        if (!validWorkload(fields, iterations, steady, single, operations))
        {
            return false;
        }
        std::string name = fields[0];
        std::string rate;
        if (name == "changing" || name == "random_updates" || name == "long_key_churn" || name == "erase_insert_bulk")
        {
            if (!freed || timers != 0)
            {
                return false;
            }
            name += '/' + fields[1] + '/' + fields[2];
            if (fields.back() != "errors=0")
            {
                return false;
            }
            const size_t column = fields[0] == "random_updates" ? 5 : 4;
            if (fields[column].find("ops_per_second=") != 0 || fields[column + 1] != "new_calls=NA")
            {
                return false;
            }
            if (fields[0] == "erase_insert_bulk")
            {
                if (fields[6].find("retained_keys=") != 0 || !ReadCount(fields[6].substr(14), integer) ||
                    integer > sizeLimit || !ValidRetained(integer, 128, stdMutex) || fields[7].find("retained_values=") != 0 ||
                    !ReadCount(fields[7].substr(16), integer) || integer > sizeLimit || !ValidRetained(integer, 128, stdMutex))
                {
                    return false;
                }
            }
            else if (fields[0] != "long_key_churn")
            {
                uint64_t keys = 0;
                if (!ReadCount(fields[1].substr(5), keys) || fields[column + 2].find("retained=") != 0 ||
                    !ReadCount(fields[column + 2].substr(9), integer) || integer > sizeLimit || !ValidRetained(integer, keys, stdMutex))
                {
                    return false;
                }
            }
            rate = fields[column].substr(15);
        }
        else
        {
            if (freed || fields[15] != "0")
            {
                return false;
            }
            uint64_t length = 0, zero = 0;
            if (!ReadCount(fields[1], length) || !ReadCount(fields[16], zero) || zero > length ||
                fields[17] != (zero == 0 ? "measured" : "below_resolution")) { return false; }
            uint64_t p50 = 0, p95 = 0, p99 = 0;
            if (!ReadCount(fields[3], p50) || !ReadCount(fields[4], p95) || !ReadCount(fields[5], p99) ||
                (p50 == 0) != (zero > length / 2) || (p95 == 0) != (zero > length * 95 / 100) ||
                (p99 == 0) != (zero > length * 99 / 100) ||
                p50 > p95 || p95 > p99 || fields[6] != "NA" || fields[7] != "NA" || fields[8] != "NA")
            {
                return false;
            }
            uint64_t resource[6] = {};
            for (size_t index = 9; index <= 14; ++index)
            {
                // 最后一列为 uint64_t 竞争次数，其余五列均为 size_t 资源数量。
                if (stdMutex && index >= 11 ? fields[index] != "NA" :
                    !ReadCount(fields[index], resource[index - 9]) || (index < 14 && resource[index - 9] > sizeLimit))
                {
                    return false;
                }
            }
            // 静止采样时，活跃键值数是两个池保留数的下界。已维护的空表不得保留对象。
            const uint64_t live = name == "clear_empty" || name == "maintain_idle" ? 0 : 128;
            if (!ValidRetained(resource[0], live, stdMutex) || !ValidRetained(resource[1], live, stdMutex) ||
                (!stdMutex && (resource[2] < resource[0] || resource[3] < resource[1] || resource[4] == 0 ||
                    resource[4] / sizeof(int) < resource[2] || resource[4] / sizeof(int) - resource[2] < resource[3])))
            {
                return false;
            }
            rate = fields[2];
        }
        // 仅允许生产端规定的阶段顺序。标准库跳过维护，单线程跳过三个竞争负载。
        static const char* const kOrder[] = {
            "get", "update", "erase_insert", "maximum", "history_churn", "get_after_history", "clear_empty", "maintain_idle",
            "changing/keys=1/threads=1", "changing/keys=128/threads=1", "changing/keys=4096/threads=1",
            "changing/keys=128/threads=4", "changing/keys=128/threads=8", "changing/keys=1/threads=4",
            "random_updates/keys=128/threads=1", "random_updates/keys=4096/threads=1",
            "long_key_churn/keys=1/threads=1", "erase_insert_bulk/keys=128/threads=1"
        };
        size_t position = values.size();
        if (stdMutex && position >= 7)
        {
            ++position;
        }
        if (single && position >= 11)
        {
            position += 3;
        }
        if (position >= sizeof(kOrder) / sizeof(kOrder[0]) || name != kOrder[position])
        {
            return false;
        }
        // 从完整批次纳秒独立计算吞吐，文本速率仅作六位有效数字的交叉校验。
        const double measured = static_cast<double>(operations) * 1000000000.0 / elapsed;
        if (!ReadRate(rate, value) || value < measured * 0.999994 || value > measured * 1.000006 ||
            !values.insert(std::make_pair(name, std::make_pair(measured, operations))).second)
        {
            return false;
        }
    }
    if (!ReadReportLine(input, line) || line != "destruction_delta_bytes=NA")
    {
        return false;
    }
    if (target.find("target=windows-") == 0 && (!ReadReportLine(input, line) || !ValidProcessSample(line, sizeLimit)))
    {
        return false;
    }
    if (!ReadReportLine(input, line) || line != "failures=0" || std::getline(input, line))
    {
        return false;
    }
    placement = target + "/" + placement;
    const bool complete = input.eof() && !input.bad() &&
        values.size() == static_cast<size_t>((stdMutex ? 17 : 18) - (single ? 3 : 0));
    if (!complete)
    {
        return false;
    }
    output.swap(values);
    outputPlacement.swap(placement);
    outputIterations = iterations;
    outputSteady = steady;
    return true;
}

int LockFreeMapBenchmark::compare(int argc, char** argv)
{
    if (argc < 3 || argc % 2 != 1)
    {
        return 2;
    }
    // 已存在的文件可能是输入的别名，比较结果只允许写入新文件。
    if (*argv[0] == 0)
    {
        return 3;
    }
#if defined(_WIN32) || defined(__EMSCRIPTEN__)
    if (IsWindowsDeviceReport(argv[0]))
    {
        return 3;
    }
#endif
    std::map<std::string, std::vector<double>> before, after;
    bool leftHasMaintenance = false, rightHasMaintenance = false;
    unsigned iterations = 0;
    bool steady = false;
    std::string placement;
    std::map<std::string, std::pair<double, unsigned>> left, right;
    std::set<std::string> paths;
    for (int index = 1; index < argc; index += 2)
    {
        // 允许在单对内自比。跨对重复同一路径不能被当成多个独立进程的样本。
        if (paths.count(argv[index]) != 0 || paths.count(argv[index + 1]) != 0)
        {
            return 1;
        }
        paths.insert(argv[index]);
        paths.insert(argv[index + 1]);
        unsigned leftCount = 0, rightCount = 0;
        bool leftSteady = false, rightSteady = false;
        std::string leftPlacement, rightPlacement;
        if (!read(argv[index], left, leftCount, leftSteady, leftPlacement) ||
            !read(argv[index + 1], right, rightCount, rightSteady, rightPlacement) ||
            leftCount != rightCount ||
            leftSteady != rightSteady || leftPlacement != rightPlacement ||
            (iterations != 0 && (iterations != leftCount ||
                steady != leftSteady || placement != leftPlacement)))
        {
            return 1;
        }
        const bool leftFull = left.count("maintain_idle") != 0;
        const bool rightFull = right.count("maintain_idle") != 0;
        if (iterations != 0 && (leftFull != leftHasMaintenance || rightFull != rightHasMaintenance))
        {
            return 1;
        }
        leftHasMaintenance = leftFull;
        rightHasMaintenance = rightFull;
        if (leftFull != rightFull)
        {
            // 两份完整报告唯一允许省略的对照项是标准库没有的显式维护。
            left.erase("maintain_idle");
            right.erase("maintain_idle");
        }
        if (left.size() != right.size() || (iterations != 0 && before.size() != left.size()))
        {
            return 1;
        }
        iterations = leftCount;
        steady = leftSteady;
        placement = leftPlacement;
        for (auto item = left.begin(); item != left.end(); ++item)
        {
            const auto match = right.find(item->first);
            if (match == right.end() || item->second.second != match->second.second)
            {
                return 1;
            }
            before[item->first].push_back(item->second.first);
            after[item->first].push_back(match->second.first);
        }
    }
    std::ostringstream report;
    report << "phase,measurement_iterations,pairs,before_min,before_median,before_max,after_min,after_median,after_max,change_percent,steady_measurement,unit,measured_units\n";
    report << std::setprecision(12);
    for (auto entry = before.begin(); entry != before.end(); ++entry)
    {
        std::vector<double>& left = entry->second;
        const unsigned rightUnits = right.find(entry->first)->second.second;
        std::vector<double>& rightSamples = after.find(entry->first)->second;
        std::sort(left.begin(), left.end());
        std::sort(rightSamples.begin(), rightSamples.end());
        const size_t count = left.size();
        const size_t low = (count - 1) / 2;
        const double leftMedian = left[low] + (left[count / 2] - left[low]) / 2;
        const double rightMedian = rightSamples[low] + (rightSamples[count / 2] - rightSamples[low]) / 2;
        // 批次操作数及正整数纳秒已经验证，中位速率严格为正且转换百分比不会溢出。
        const double change = (rightMedian / leftMedian - 1) * 100;
        const bool cycle = entry->first == "erase_insert" || entry->first == "history_churn" ||
            entry->first == "erase_insert_bulk/keys=128/threads=1";
        report << entry->first << ',' << iterations << ',' << count << ',' << left.front() << ',' << leftMedian << ',' << left.back() << ',' <<
            rightSamples.front() << ',' << rightMedian << ',' << rightSamples.back() << ',' << change << ',' << (steady ? 1 : 0) << ',' <<
            (cycle ? "cycles_per_second" : "calls_per_second") << ',' << rightUnits << '\n';
    }
    if (!report.good())
    {
        return 3;
    }
    const std::string csv = report.str();
#ifdef _WIN32
    if (csv.size() > MAXDWORD)
    {
        return 3;
    }
    HANDLE file = CreateFileA(argv[0], GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
    {
        return 3;
    }
    DWORD written = 0;
    const bool complete = GetFileType(file) == FILE_TYPE_DISK &&
        WriteFile(file, csv.data(), static_cast<DWORD>(csv.size()), &written, nullptr) != 0 &&
        written == csv.size();
    return CloseHandle(file) && complete ? 0 : 3;
#else
    const int file = ::open(argv[0], O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (file < 0)
    {
        return 3;
    }
    struct stat info;
    const ssize_t written = ::fstat(file, &info) == 0 && S_ISREG(info.st_mode) ? ::write(file, csv.data(), csv.size()) : -1;
    return ::close(file) == 0 && written >= 0 && static_cast<size_t>(written) == csv.size() ? 0 : 3;
#endif
}

#ifndef LOCK_FREE_MAP_BENCHMARK_STD_MUTEX
/** 使用可重入的借用回调模拟一个持续持有旧值的读者，测量同键覆盖延迟
@param [in,out] report 保存本轮成功操作数、计时分辨率不足数、P99 和最大值
@param [in] round 零为预热，其他为测量轮次
@param [in] nearFull 为真时在旧值受保护后仅留一个可周转槽
@return 借用稳定、全部覆盖成功、最后维护无旧版本残留且报告可写时为真
*/
static bool MeasureHeldValue(std::ostream& report, int round, bool nearFull)
{
    LockFreeMapConfig config;
    const size_t keys = nearFull ? 4094 : 1;
    config.values.initialCapacity = nearFull ? 4096 : 65536;
    config.values.maximumCapacity = static_cast<int64_t>(config.values.initialCapacity);
    config.nodes.initialCapacity = keys;
    config.maintenanceInterval = 1;
    LockFreeMap<int, int> map(false);
    if (map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK || !map.set(1, 0))
    {
        return false;
    }
    for (int key = 2; key <= static_cast<int>(keys); ++key)
    {
        if (!map.insert(key, key))
        {
            return false;
        }
    }
    std::vector<uint64_t> latency(4096);
    size_t completed = 0;
    /** 跨越所有覆盖保留首个值，计时外检查原始借用
    @param [in] held 直到回调退出仍应保持初始内容的值
    */
    const LockFreeMapStatus status = map.lockFreeMapVisit(1, [&](const int& held)
    {
        for (size_t i = 0; i < latency.size(); ++i)
        {
            const uint64_t begin = LockFreeMapBenchmarkClock::nanoseconds();
            const LockFreeMapStatus written = map.lockFreeMapSet(1, static_cast<int>(i + 1));
            const uint64_t end = LockFreeMapBenchmarkClock::nanoseconds();
            if (!begin || end < begin || written != LOCK_FREE_MAP_COMMITTED || held != 0)
            {
                return;
            }
            latency[i] = end - begin;
            ++completed;
        }
    });
    size_t released = 0;
    if (status != LOCK_FREE_MAP_OK || completed != latency.size() || map.size() != keys ||
        map.value(1, -1) != static_cast<int>(completed) || map.retainedValueCount() != keys + 1 ||
        map.lockFreeMapMaintain(1, released) != LOCK_FREE_MAP_OK || released || map.retainedValueCount() != keys)
    {
        return false;
    }
    for (int key = 2; key <= static_cast<int>(keys); ++key)
    {
        if (map.value(key, -1) != key)
        {
            return false;
        }
    }
    std::sort(latency.begin(), latency.end());
    const size_t zeros = static_cast<size_t>(std::count(latency.begin(), latency.end(), UINT64_C(0)));
    report << (nearFull ? "near_full_write," : "held_write,") << round << ',' << completed << ',' << zeros << ',';
    if (zeros)
    {
        report << "NA";
    }
    else
    {
        report << latency[latency.size() * 99 / 100];
    }
    report << ',' << latency.back() << '\n';
    return report.good();
}

/** 独立测量清空后确有旧对象的维护，另计达到空闲条件后的整块归还
@param [in,out] report 专用报告，不进入普通吞吐比较
@return 内容、释放或计时异常时返回非零
*/
static int MeasureReclaim(std::ostream& report)
{
    WriteBenchmarkTarget(report, "lock_free_map");
    report << "sample,round,retained_nodes,retained_values,node_capacity,value_capacity,reclaim_ns,"
        "release_ns,released_slots,read_samples,read_zero,read_p95_ns,read_p99_ns,cross_count,cross_max_ns,read_buffer_full\n";
    const int count = 4096;
    typedef LockFreeMapBenchmarkClock Clock;
    for (int round = 0; round <= 9; ++round)
    {
        LockFreeMapConfig config;
        config.nodes.initialCapacity = config.values.initialCapacity = 0;
        /** 一次增长整批所需槽数
        @note 未命名参数是增长上下文
        @return 固定新增本批槽数
        */
        config.nodes.grow = config.values.grow = [](const LockFreeMapGrowContext&) -> size_t
        {
            return 4096;
        };
        bool shrink = false;
        /** 首次维护只回收对象，第二阶段才允许整块归还
        @note 未命名参数是缩容上下文
        @return 本次允许的缩容槽数和空闲毫秒数
        */
        config.nodes.shrink = config.values.shrink = [&shrink](const LockFreeMapShrinkContext&)
        {
            return shrink ? LockFreeMapShrinkDecision(4096, 1) : LockFreeMapShrinkDecision();
        };
        LockFreeMap<int, int> map(false);
        if (map.lockFreeMapConfigure(config) != LOCK_FREE_MAP_OK)
        {
            return 1;
        }
        for (int key = 0; key < count; ++key)
        {
            if (!map.insert(key, key + 1))
            {
                return 1;
            }
        }
        if (map.size() != count)
        {
            return 1;
        }
        map.clear();
        const LockFreeMapStats before = map.lockFreeMapStats();
        if (!map.empty() || before.nodes.retained != count || before.values.retained != count ||
            before.nodes.capacity != count || before.values.capacity != count)
        {
            return 1;
        }
        size_t released = 0;
        std::vector<uint64_t> samples;
        bool full = false;
        size_t crossing = 0;
        uint64_t longest = 0;
#ifndef LOCK_FREE_MAP_BENCHMARK_SINGLE
        // 仅统计完整落在回收时间段内的空表查询。若调度无交集，保留缺样事实。
        std::vector<std::pair<uint64_t, uint64_t>> spans(65536);
        size_t used = 0;
        std::atomic<bool> ready(false), stop(false);
        bool valid = true;
        const uint64_t startup = Clock::nanoseconds();
        const size_t threadErrors = LockFreeMapTestThread::m_errors.load();
        /** 同一实例上采样空表查询，时间戳在汇合后按维护区间筛选
        */
        LockFreeMapTestThread reader([&]()
        {
            while (!stop.load() && used < spans.size())
            {
                int value = -1;
                LockFreeMapToken token;
                const uint64_t first = Clock::nanoseconds();
                const LockFreeMapStatus status = map.lockFreeMapGet(1, value, token);
                const uint64_t last = Clock::nanoseconds();
                if (!first || last < first || status != LOCK_FREE_MAP_NOT_FOUND)
                {
                    valid = false;
                    break;
                }
                spans[used++] = std::make_pair(first, last);
                if (used == 1)
                {
                    ready.store(true);
                }
            }
        });
        while (!ready.load())
        {
            const uint64_t now = Clock::nanoseconds();
            if (!startup || now < startup || now - startup > UINT64_C(5000000000))
            {
                stop.store(true);
                reader.join();
                return 1;
            }
            std::this_thread::yield();
        }
#endif
        const uint64_t begin = Clock::nanoseconds();
        const LockFreeMapStatus status = map.lockFreeMapMaintain(65536, released);
        const uint64_t end = Clock::nanoseconds();
#ifndef LOCK_FREE_MAP_BENCHMARK_SINGLE
        stop.store(true);
        if (!reader.join() || !valid || threadErrors != LockFreeMapTestThread::m_errors.load())
        {
            return 1;
        }
        full = used == spans.size();
        for (size_t index = 0; index < used; ++index)
        {
            if (spans[index].first >= begin && spans[index].second <= end)
            {
                samples.push_back(spans[index].second - spans[index].first);
            }
            else if (spans[index].first < end && spans[index].second > begin)
            {
                ++crossing;
                longest = (std::max)(longest, spans[index].second - spans[index].first);
            }
        }
#endif
        const LockFreeMapStats reclaimed = map.lockFreeMapStats();
        if (!begin || end <= begin || status != LOCK_FREE_MAP_OK || released ||
            reclaimed.nodes.retained || reclaimed.values.retained || reclaimed.activeOperations ||
            reclaimed.nodes.capacity != count || reclaimed.values.capacity != count)
        {
            return 1;
        }
        // 块连续空闲时间从首次维护观察到空闲之后起算，等待不计入维护耗时。
        shrink = true;
        uint64_t close = end;
        for (unsigned spin = 0; close - end < 4000000; ++spin)
        {
            if (spin == 10000000)
            {
                return 1;
            }
            std::this_thread::yield();
            const uint64_t now = Clock::nanoseconds();
            if (now < close)
            {
                return 1;
            }
            close = now;
        }
        size_t closed = 0;
        const LockFreeMapStatus closing = map.lockFreeMapMaintain(65536, closed);
        const LockFreeMapStatus freeing = map.lockFreeMapMaintain(65536, released);
        const uint64_t finish = Clock::nanoseconds();
        const LockFreeMapStats after = map.lockFreeMapStats();
        if (finish <= close || closing != LOCK_FREE_MAP_OK || freeing != LOCK_FREE_MAP_OK ||
            closed != 0 || released != 2 * count || after.nodes.capacity || after.values.capacity ||
            after.nodes.bytes || after.values.bytes || after.indexBytes || after.activeOperations)
        {
            return 1;
        }
        std::sort(samples.begin(), samples.end());
        const size_t zeros = static_cast<size_t>(std::count(samples.begin(), samples.end(), UINT64_C(0)));
        report << (round ? "measurement" : "warmup") << ',' << round << ',' << before.nodes.retained << ','
            << before.values.retained << ',' << before.nodes.capacity << ',' << before.values.capacity << ','
            << end - begin << ',' << finish - close << ',' << released << ',' << samples.size() << ',' << zeros;
        if (samples.size() < 100 || zeros)
        {
            report << ",NA,NA";
        }
        else
        {
            report << ',' << samples[samples.size() * 95 / 100] << ','
                << samples[samples.size() * 99 / 100];
        }
        report << ',' << crossing << ',' << longest << ',' << (full ? 1 : 0) << '\n';
        if (!MeasureHeldValue(report, round, false) || !MeasureHeldValue(report, round, true))
        {
            return report ? 1 : 3;
        }
    }
    return report ? 0 : 3;
}
#endif

/** 选择基准、进展诊断或报告比较入口，捕获全部异常
@param [in] argc 参数数量
@param [in] argv 模式、报告路径及负载参数，具体格式见主测试头文件
@return 零表示完成，1表示校验或异常失败，2表示参数错误，3表示报告失败
*/
int main(int argc, char** argv)
{
    try
    {
        // 第一个参数之后只允许文件路径，必须在打开任何正式或预热报告前拒绝多余开关。
        for (int index = 2; index < argc; ++index)
        {
            if (std::string(argv[index]).find("--") == 0)
            {
                return 2;
            }
        }
#ifndef LOCK_FREE_MAP_BENCHMARK_STD_MUTEX
        if (argc > 1 && std::string(argv[1]) == "--reclaim")
        {
            if (argc != 3)
            {
                return 2;
            }
            if (*argv[2] == 0)
            {
                return 3;
            }
            LockFreeMapBenchmarkReport file(argv[2]);
            std::ostream report(file.start());
            if (!report)
            {
                return 3;
            }
            const int result = MeasureReclaim(report);
            report << "failures=" << (result ? 1 : 0) << '\n';
            return !file.close() || report.fail() ? 3 : result;
        }
#endif
        if (argc > 1 && std::string(argv[1]) == "--compare")
        {
            return LockFreeMapBenchmark::compare(argc - 2, argv + 2);
        }
#ifdef LOCK_FREE_MAP_BENCHMARK_PROGRESS
        if (argc > 1 && std::string(argv[1]) == "--query-churn")
        {
            if (argc != 3)
            {
                return 2;
            }
            if (*argv[2] == 0)
            {
                return 3;
            }
            LockFreeMapBenchmarkReport file(argv[2]);
            std::ostream report(file.start());
            if (!report)
            {
                return 3;
            }
            WriteBenchmarkTarget(report, "lock_free_map");
            const unsigned changes = LockFreeMapProgressTest::queryChurn(report);
            return !file.close() || report.fail() ? 3 : (changes == 0 || changes > 4) ? 1 : 0;
        }
        const bool progressPinned = argc > 1 && std::string(argv[1]) == "--progress-pinned";
        const bool progressSteady = progressPinned || (argc > 1 && std::string(argv[1]) == "--progress-steady");
        if (progressSteady || (argc > 1 && std::string(argv[1]) == "--progress"))
        {
            if (argc != 3)
            {
                return 2;
            }
            if (*argv[2] == 0)
            {
                return 3;
            }
            LockFreeMapBenchmark::m_pinWorkers = progressPinned;
            if (!LockFreeMapBenchmark::initializePlacement())
            {
                return 2;
            }
            LockFreeMapBenchmarkReport file(argv[2]);
            if (progressSteady)
            {
                if (!file.valid())
                {
                    return 3;
                }
                // 每种负载先完整执行一轮并校验内容，预热数据单独保留，不混入正式吞吐
                LockFreeMapBenchmarkReport warmupFile((std::string(argv[2]) + ".warmup.csv").c_str());
                std::ostream warmup(warmupFile.start(&file));
                if (!warmup)
                {
                    return 3;
                }
                WriteBenchmarkTarget(warmup, "lock_free_map");
                warmup << "sample=warmup\nprogress_duration_ms=2000\n";
                const int warmupResult = LockFreeMapProgressTest::run(warmup, 2000);
                if (!warmupFile.close() || warmup.fail())
                {
                    return 3;
                }
                if (warmupResult != 0)
                {
                    return 1;
                }
            }
            std::ostream report(file.start());
            if (!report)
            {
                return 3;
            }
            WriteBenchmarkTarget(report, "lock_free_map");
            report << "sample=measurement\nprogress_duration_ms=2000\n";
            report << "progress_warmup," << (progressSteady ? "complete" : "none") << '\n';
            const int result = LockFreeMapProgressTest::run(report, 2000);
            return !file.close() || report.fail() ? 3 : result == 0 ? 0 : 1;
        }
#endif
        const bool diagnostic = argc > 1 && std::string(argv[1]) == "--erase-diagnose";
        const bool extended = argc > 1 && std::string(argv[1]) == "--extended";
        const bool pinned = argc > 1 && std::string(argv[1]) == "--pinned";
        const bool steady = pinned || (argc > 1 && std::string(argv[1]) == "--steady");
        if (((extended || diagnostic || steady) && argc != 3) || (!extended && !diagnostic && !steady && argc > 2))
        {
            return 2;
        }
        if (argc == 2 && std::string(argv[1]).find("--") == 0)
        {
            return 2;
        }
        const char* path = extended || diagnostic || steady ? argv[2] : argc == 2 ? argv[1] : "LockFreeMapBenchmark-result.csv";
        if (*path == 0)
        {
            return 3;
        }
        LockFreeMapBenchmark::m_iterations = extended || diagnostic || steady ? 4000000 : 200000;
        LockFreeMapBenchmark::m_steady = steady;
        LockFreeMapBenchmark::m_pinWorkers = pinned;
        if (!LockFreeMapBenchmark::initializePlacement())
        {
            return 2;
        }
        LockFreeMapBenchmarkReport file(path);
        if (steady)
        {
            if (!file.valid())
            {
                return 3;
            }
            // 预热仍执行全部内容检查，失败立即退出，不剔除慢样本或失败样本
            LockFreeMapBenchmarkReport warmupFile((std::string(path) + ".warmup.csv").c_str());
            std::ostream warmup(warmupFile.start(&file));
            if (!warmup)
            {
                return 3;
            }
            warmup << "sample=warmup\n";
            const int result = LockFreeMapBenchmark::run(warmup);
            if (!warmupFile.close() || warmup.fail())
            {
                return 3;
            }
            if (result != 0)
            {
                return 1;
            }
        }
        std::ostream report(file.start());
        if (!report)
        {
            return 3;
        }
        report << (diagnostic ? "sample=diagnostic\n" : "sample=measurement\n");
        const int result = diagnostic ? LockFreeMapBenchmark::diagnoseErase(report) : LockFreeMapBenchmark::run(report);
        return !file.close() || report.fail() ? 3 : result == 0 ? 0 : 1;
    }
    catch (...)
    {
        return 1;
    }
}