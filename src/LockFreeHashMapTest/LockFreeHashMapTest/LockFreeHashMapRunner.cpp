#include "LockFreeHashMapRunner.h"
#include <algorithm>
#include "LockFreeHashMapTestThread.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <sstream>
#include <thread>
#if defined(_WIN32)
#define NOMINMAX
#include <Windows.h>
#include <DbgHelp.h>
#pragma comment(lib, "dbghelp.lib")
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

bool LockFreeHashMapRunner::parseMask(const char* text, uintptr_t& mask)
{
    if (!text || !*text)
    {
        return false;
    }
    uintptr_t value = 0;
    for (; *text; ++text)
    {
        if (*text < '0' || *text > '9' || value > ((std::numeric_limits<uintptr_t>::max)() - (*text - '0')) / 10)
        {
            return false;
        }
        value = value * 10 + (*text - '0');
    }
    mask = value;
    return true;
}

bool LockFreeHashMapRunner::number(const char* text, int maximum, int& value)
{
    if (text == nullptr || *text == 0 || maximum < 1)
    {
        return false;
    }
    int parsed = 0;
    for (const char* next = text; *next != 0; ++next)
    {
        if (*next < '0' || *next > '9' || parsed > (maximum - (*next - '0')) / 10)
        {
            return false;
        }
        parsed = parsed * 10 + (*next - '0');
        if (parsed > maximum)
        {
            return false;
        }
    }
    if (parsed == 0)
    {
        return false;
    }
    value = parsed;
    return true;
}

/** 严格校验非零检查数及零失败的汇总，拒绝多余或重复字段
@param [in] line 完整汇总行
@param [in] marker RESULT或MODULE_RESULT前缀
@return 完整且通过为true
*/
static bool ValidSummary(const std::string& line, const std::string& marker)
{
    std::istringstream fields(line);
    std::string prefix, checks, failures, tail;
    int count = 0;
    return (fields >> prefix >> checks >> failures) && !(fields >> tail) && prefix == marker &&
        checks.compare(0, 7, "checks=") == 0 &&
        LockFreeHashMapRunner::number(checks.c_str() + 7, (std::numeric_limits<int>::max)(), count) && failures == "failed=0";
}

/** 核对每组冒烟记录的桶数、顺序、分位数和内存字段
@param [in] line 单行输出
@param [in] index 已通过的组数
@return 当前组完整且数据自洽时为真
*/
static bool ValidSmoke(const std::string& line, size_t index)
{
    const char* buckets[] = { "buckets=1024", "buckets=8", "buckets=1" };
    const char* keys[] = { "p50_us=", "p95_us=", "p99_us=", "capacity=", "retained=", "bytes=", "system_allocations=" };
    std::istringstream input(line);
    std::string field;
    if (index >= 3 || !(input >> field) || field != "SMOKE" || !(input >> field) || field != buckets[index] ||
        !(input >> field) || field != "pairs=10000")
    {
        return false;
    }
    double values[3] = {};
    uint64_t counts[4] = {};
    for (size_t i = 0; i < 7; ++i)
    {
        const size_t prefix = std::strlen(keys[i]);
        if (!(input >> field) || field.compare(0, prefix, keys[i]) != 0 ||
            (i >= 3 && field.find_first_not_of("0123456789", prefix) != std::string::npos))
        {
            return false;
        }
        std::istringstream number(field.substr(prefix));
        if (i >= 3)
        {
            if (!(number >> counts[i - 3]) || !number.eof() ||
                (i < 6 && counts[i - 3] > (std::numeric_limits<size_t>::max)()))
            {
                return false;
            }
            continue;
        }
        if (!(number >> values[i]) || !number.eof() || !(values[i] >= 0 && values[i] <= (std::numeric_limits<double>::max)()))
        {
            return false;
        }
    }
    return !(input >> field) && values[0] <= values[1] && values[1] <= values[2] &&
        counts[0] >= counts[1] && counts[1] >= 64 && counts[2] > 0 && counts[3] > 0;
}

/** 校验非负耗时的完整数字字段，不能仅凭字段名接受空值或无穷大
@param [in] value 已剥离名称的秒或毫秒数字段
@param [out] maximum 可选的同组最大值，仅在字段合法时更新
@return 数值完整、非负且有限时为真
*/
static bool ValidDuration(const std::string& value, double* maximum = nullptr)
{
    std::istringstream input(value);
    double parsed = 0;
    if (!(input >> parsed) || !input.eof() || !(parsed >= 0 && parsed <= (std::numeric_limits<double>::max)()))
    {
        return false;
    }
    if (maximum != nullptr)
    {
        *maximum = (std::max)(*maximum, parsed);
    }
    return true;
}

/** 核对当前平台的资源记录，缺列、重复列和残缺数值均不能充当通过证据
@param [in] line 主用例资源输出行
@return 字段完整且分配净变化为零时返回 true
*/
static bool ValidResources(const std::string& line)
{
#if defined(_WIN32)
    const char* names[] = { "handles_before=", "handles_after=", "threads_before=", "threads_after=", "peak_working_set=" };
    std::istringstream fields(line);
    std::string field;
    if (!(fields >> field) || field != "RESOURCES")
    {
        return false;
    }
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
    {
        uintptr_t count = 0;
        size_t length = std::strlen(names[i]);
        if (!(fields >> field) || field.compare(0, length, names[i]) != 0 ||
            field.find_first_not_of("0123456789", length) != std::string::npos ||
            !LockFreeHashMapRunner::parseMask(field.c_str() + length, count) || count == 0 ||
            (i < 4 && count > (std::numeric_limits<unsigned long>::max)()))
        {
            return false;
        }
    }
    return (fields >> field) && field.compare(0, 12, "cpu_seconds=") == 0 && ValidDuration(field.substr(12)) &&
        (fields >> field) && field == "allocation_delta=0" && !(fields >> field);
#else
    return line == "RESOURCES process_metrics=NOT_MEASURED allocation_delta=0";
#endif
}

bool LockFreeHashMapRunner::verifyCase(std::istream& input, int id)
{
    std::string line;
    int stage = 0;
    size_t smoke = 0, stress = 0;
    bool shared = false;
    while (std::getline(input, line))
    {
        if (line.find('\0') != std::string::npos)
        {
            return false;
        }
        if (line.compare(0, 8, "NOT_RUN ") == 0 || line.compare(0, 5, "FAIL ") == 0 ||
            line.compare(0, 11, "UNEXPECTED ") == 0 || line.compare(0, 14, "MODULE_RESULT ") == 0)
        {
            return false;
        }
        if (line.compare(0, 6, "BEGIN ") == 0)
        {
            if (stage != 0 || line != "BEGIN id=" + std::to_string(id))
            {
                return false;
            }
            stage = 1;
        }
        else if (line.find("SHARED_STRESS") == 0)
        {
            if (id != 10 || stage != 1 || shared ||
                line != "SHARED_STRESS workers=4 operations=80000 errors=0 all_expired=1")
            {
                return false;
            }
            shared = true;
        }
        else if (line.find("STRESS_DATA") == 0 || line.find("STRESS_MAINTENANCE") == 0 || line.find("STRESS ") == 0)
        {
            if (id != 8 || stage != 1 || stress >= 8)
            {
                return false;
            }
            if (stress < 6)
            {
                if (line != "STRESS_DATA thread=" + std::to_string(stress) +
                    " missing=0 wrong=0 erase_failed=0 refused_changed=0 completed=10000")
                {
                    return false;
                }
            }
            else if (stress == 6)
            {
                if (line != "STRESS_MAINTENANCE budget=0 range=0 status=0")
                {
                    return false;
                }
            }
            else
            {
                const std::string prefix = "STRESS operations=60000 threads=6 collision=all capacity=";
                std::istringstream fields(line.substr((std::min)(line.size(), prefix.size())));
                std::string capacity, retained, bytes, retries, extra;
                uintptr_t slots = 0, total = 0;
                if (line.find(prefix) != 0 || !(fields >> capacity >> retained >> bytes >> retries) || fields >> extra ||
                    !parseMask(capacity.c_str(), slots) || slots < 512 || slots > 2048 || retained != "retained=0" ||
                    bytes.find("bytes=") != 0 || !parseMask(bytes.c_str() + 6, total) || !total || retries != "cas_retries=NOT_MEASURED")
                {
                    return false;
                }
            }
            ++stress;
        }
        else if (line.compare(0, 6, "SMOKE ") == 0)
        {
            if (id != 9 || stage != 1 || !ValidSmoke(line, smoke))
            {
                return false;
            }
            ++smoke;
        }
        else if (line.compare(0, 10, "RESOURCES ") == 0)
        {
            if (stage != 1)
            {
                return false;
            }
            if (!ValidResources(line))
            {
                return false;
            }
            stage = 2;
        }
        else if (line.compare(0, 4, "END ") == 0)
        {
            if (stage != 2 || line != "END id=" + std::to_string(id) + " result=PASS")
            {
                return false;
            }
            stage = 3;
        }
        else if (line.compare(0, 7, "RESULT ") == 0)
        {
            if (stage != 3 || !ValidSummary(line, "RESULT"))
            {
                return false;
            }
            stage = 4;
        }
    }
    return input.eof() && stage == 4 && (id != 8 || stress == 8) && (id != 9 || smoke == 3) && (id != 10 || shared);
}

/** 按执行顺序核对两条延迟负例和全部公平性组合，防止缺行或重复顶替
@param [in] line 单条进度汇总
@param [in] index 从零开始的汇总序号
@param [in] modes 处理器模式数量
@return 身份、窗口、失败数及最终判定均相符时为真
*/
static bool ValidProgress(const std::string& line, size_t index, size_t modes)
{
    const char* api[] = { "set_hot", "insert", "erase", "take", "find", "clear", "set_collision", "get" };
    const size_t slot = index < 2 ? 0 : index - 2;
    const bool loaded = slot >= 8 * modes;
    std::ostringstream prefix;
    prefix << "PROGRESS api=" << api[slot % 8] << " cpu=" << ((slot / 8) % modes ? "one" : "all")
        << " loaded=" << loaded << " injected_delay=" << (index < 2 ? index + 1 : 0)
        << " workers=" << (loaded ? 12 : 6) << " window_ms=1200 window_completed=";
    const std::string head = prefix.str();
    if (index >= 2 + 16 * modes || line.find(head) != 0)
    {
        return false;
    }
    std::istringstream fields(line.substr(head.size()));
    std::string total, minimum, maximum, ratio, call, gap, failures, passed, extra;
    if (!(fields >> total >> minimum >> maximum >> ratio >> call >> gap >> failures >> passed) ||
        fields >> extra || minimum.find("min=") != 0 || maximum.find("max=") != 0 ||
        ratio.find("min_max=") != 0 || call.find("max_call_ms=") != 0 || gap.find("max_gap_ms=") != 0)
    {
        return false;
    }
    uintptr_t low = 0, high = 0, completed = 0;
    if (failures != "failures=0" || passed != "passed=1" ||
        !LockFreeHashMapRunner::parseMask(total.c_str(), completed) ||
        !LockFreeHashMapRunner::parseMask(minimum.c_str() + 4, low) ||
        !LockFreeHashMapRunner::parseMask(maximum.c_str() + 4, high) ||
        completed < high || high < low || high == 0 || (index < 2 ? low != 0 : low == 0))
    {
        return false;
    }
    // 最大值和最小值各至少出现一次。使用除法验证总量上下界，避免乘法溢出。
    const uintptr_t others = loaded ? 11 : 5;
    const uintptr_t rest = completed - low;
    const uintptr_t lower = index < 2 ? others - 1 : 0;
    std::ostringstream expected;
    expected << "min_max=" << std::setprecision(9) << double(low) / double(high);
    return completed - high >= lower && (completed - high) / others >= low &&
        (rest == 0 || (rest - 1) / others < high) && ratio == expected.str() &&
        ValidDuration(call.substr(12)) && ValidDuration(gap.substr(11));
}

/** 把逐线程记录与已验证的进展汇总对照，供给线程只参与自身正确性核验
@param [in] summary 已验证的场景汇总
@param [in] rows 同一场景的线程证据，按线程下标排列
@param [in] scenario 场景序号，最初两个故意延迟零号线程
@return 每条线程身份、成功数、失败数及总体计数相符时为 true
*/
static bool ValidWorkers(const std::string& summary, const std::vector<std::string>& rows, size_t scenario)
{
    const size_t workers = summary.find(" loaded=1 ") == std::string::npos ? 6 : 12;
    const size_t role = scenario < 2 ? 0 : (scenario - 2) % 8;
    const size_t count = workers + (role >= 1 && role <= 3 ? 1 : 0);
    if (rows.size() != count)
    {
        return false;
    }
    uintptr_t total = 0, minimum = (std::numeric_limits<uintptr_t>::max)(), maximum = 0;
    double longest[2] = {};
    const size_t group = summary.find(" loaded=");
    for (size_t i = 0; i < count; ++i)
    {
        const std::string prefix = "THREAD" + summary.substr(8, group - 8) + " id=" + std::to_string(i) +
            summary.substr(group, summary.find(" workers=") - group) + " background=" + (i == workers ? "1 " : "0 ");
        if (rows[i].find(prefix) != 0)
        {
            return false;
        }
        std::istringstream fields(rows[i].substr(prefix.size()));
        const char* names[] = { "entered=", "calls=", "completed=", "window_completed=", "start_delay_ms=",
            "first_success_ms=", "cpu_cycles=", "logical_miss=", "failures=", "max_call_ms=", "max_gap_ms=", "cpu_ms=", "priority=" };
        uintptr_t values[4] = {};
        uintptr_t misses = 0;
        const bool injected = scenario < 2 && i == 0;
        double times[2] = {};
        std::string field;
        for (size_t j = 0; j < sizeof(names) / sizeof(names[0]); ++j)
        {
            if (!(fields >> field) || field.find(names[j]) != 0 || field.size() == std::strlen(names[j]) ||
                (j < 4 && !LockFreeHashMapRunner::parseMask(field.c_str() + std::strlen(names[j]), values[j])) ||
                (j == 7 && !LockFreeHashMapRunner::parseMask(field.c_str() + std::strlen(names[j]), misses)) ||
                (j == 8 && field != "failures=0"))
            {
                return false;
            }
            if (j >= 4 && j <= 5)
            {
                std::istringstream elapsed(field.substr(std::strlen(names[j])));
                if (!(elapsed >> times[j - 4]) || !elapsed.eof() || !(times[j - 4] >= -1 && times[j - 4] < 1e100))
                {
                    return false;
                }
            }
            if (j == 6)
            {
                // 计数器可超过 32 位。只接受无符号十进制。
                const std::string cycles = field.substr(std::strlen(names[j]));
                std::istringstream input(cycles);
                uint64_t value = 0;
                if (cycles.find_first_not_of("0123456789") != std::string::npos || !(input >> value) || !input.eof())
                {
                    return false;
                }
            }
            if ((j == 9 && values[1] == 0 && field != "max_call_ms=0") ||
                (j >= 9 && j <= 11 && !(j == 11 && field == "cpu_ms=-1") &&
                !ValidDuration(field.substr(std::strlen(names[j])), i < workers && j <= 10 ? &longest[j - 9] : nullptr)) || (j == 12 && field != "priority=0"))
            {
                return false;
            }
        }
        // 首次独占调用不计入共享窗口。负例分别延迟入场和首次完成。
        if (times[0] < 0 || (injected && scenario == 0 ? (times[0] < 1200 || times[1] != -1) :
            (times[1] < times[0] || (injected ? times[1] < 1200 : times[1] > 1200))) ||
            (count > workers && i < workers && values[2] == values[3]))
        {
            return false;
        }
        if (fields >> field || values[0] != values[1] || values[1] < values[2] || values[2] < values[3] ||
            values[1] - values[2] != misses || (values[3] == 0) != injected ||
            (injected && (values[1] != scenario || values[2] != scenario)))
        {
            return false;
        }
        if (i < workers)
        {
            if (values[3] > (std::numeric_limits<uintptr_t>::max)() - total)
            {
                return false;
            }
            total += values[3];
            minimum = (std::min)(minimum, values[3]);
            maximum = (std::max)(maximum, values[3]);
        }
    }
    // 逐线程与汇总使用相同输出精度。只对受测工作者计算最大值，排除供给线程。
    const size_t call = summary.find(" max_call_ms=");
    const size_t gap = summary.find(" max_gap_ms=");
    if (call == std::string::npos || gap == std::string::npos)
    {
        return false;
    }
    std::istringstream calls(summary.substr(call + 13)), gaps(summary.substr(gap + 12));
    double maxCall = 0, maxGap = 0;
    return (calls >> maxCall) && (gaps >> maxGap) && maxCall == longest[0] && maxGap == longest[1] &&
        summary.find(" window_completed=" + std::to_string(total) + " min=" + std::to_string(minimum) +
        " max=" + std::to_string(maximum) + " ") != std::string::npos;
}

bool LockFreeHashMapRunner::verifyModule(std::istream& input, const std::string& mode)
{
    std::string line;
    size_t summaries = 0, poolDeltas = 0, rewriteDeltas = 0;
    const bool threaded = mode == "epoch" || mode == "pool" || mode == "rewrite";
    bool completedThreads = false;
    std::vector<std::string> workerRows;
    size_t scenarios = 0, rejected = 0;
    bool keySkipped = false, stringSkipped = false;
#if defined(_WIN32)
    const size_t modes = 2;
#else
    const size_t modes = 1;
#endif
    const size_t expectedScenarios = 2 + 16 * modes;
    while (std::getline(input, line))
    {
        if (line.find('\0') != std::string::npos)
        {
            return false;
        }
        if (line.find("NOT_RUN ") == 0)
        {
            const bool key = line == "NOT_RUN subcase=key_allocation_failure reason=shared_storage";
            const bool value = line == "NOT_RUN subcase=string_assignment_failure reason=shared_storage";
            if (mode != "rewrite" || summaries != 1 || completedThreads || (!key && !value) ||
                (key ? keySkipped || stringSkipped : stringSkipped))
            {
                return false;
            }
            keySkipped = keySkipped || key;
            stringSkipped = stringSkipped || value;
            continue;
        }
        if (line.find("THREADS_COMPLETE") == 0)
        {
            const std::string expected = mode == "rewrite" && summaries == 0 ? "pool" : mode;
            if (!threaded || completedThreads || line != "THREADS_COMPLETE id=" + expected)
            {
                return false;
            }
            completedThreads = true;
            continue;
        }
        // 模块自己的失败记录独立于汇总，不能被后续成功行覆盖。
        if (line.find("EPOCH_FAILURE ") == 0 || line.find("POOL_FAILURE ") == 0 || line.find("REWRITE_FAILURE ") == 0 ||
            line.find("REWRITE_EXCEPTION ") == 0 || line.find("ALIGNMENT_FAILURE ") == 0 || line.find("STD_CHECK_FAILED ") == 0 ||
            line.find("BEGIN id=") == 0 || line.find("RESULT ") == 0 ||
            line.find("FAIL ") == 0 || line.find("UNEXPECTED ") == 0 || line.find("END id=") == 0 ||
            line.find("RESOURCES ") == 0 || (line.find("PROGRESS ") == 0 && line.find(" passed=0") != std::string::npos))
        {
            return false;
        }
        if (line.find("THREAD ") == 0)
        {
            if (mode != "progress" || summaries || workerRows.size() >= 13)
            {
                return false;
            }
            workerRows.push_back(line);
        }
        else if (line.find("PROGRESS ") == 0)
        {
            if (mode != "progress" || summaries || (scenarios < 2 && scenarios != rejected) ||
                (scenarios >= 2 && rejected != 2) || !ValidProgress(line, scenarios, modes) ||
                !ValidWorkers(line, workerRows, scenarios))
            {
                return false;
            }
            workerRows.clear();
            ++scenarios;
        }
        else if (line.find("FIXTURE_SELFTEST ") == 0)
        {
            if (mode != "progress" || rejected >= 2 || scenarios != rejected + 1 ||
                line != "FIXTURE_SELFTEST delay=" + std::to_string(scenarios) + " rejected=1")
            {
                return false;
            }
            ++rejected;
        }
        else if (line.compare(0, 14, "MODULE_RESULT ") == 0)
        {
            if (threaded != completedThreads)
            {
                return false;
            }
            completedThreads = false;
            if (mode == "progress" && (scenarios != expectedScenarios || rejected != 2 ||
                line != "MODULE_RESULT id=progress checks=" + std::to_string(expectedScenarios) + " failed=0"))
            {
                return false;
            }
            const std::string expected = mode == "rewrite" && summaries == 0 ? "pool" : mode;
            const std::string prefix = "MODULE_RESULT id=" + expected + " ";
            if (line.compare(0, prefix.size(), prefix) != 0 || !ValidSummary("MODULE_RESULT " + line.substr(prefix.size()), "MODULE_RESULT"))
            {
                return false;
            }
            ++summaries;
        }
        else if (line.find("POOL_ALLOCATION_DELTA") == 0)
        {
            if (!completedThreads || summaries != 0 || line != "POOL_ALLOCATION_DELTA 0" || ++poolDeltas != 1)
            {
                return false;
            }
        }
        else if (line.find("REWRITE_ALLOCATION_DELTA") == 0)
        {
            if (!completedThreads || summaries != 1 || line != "REWRITE_ALLOCATION_DELTA 0" || ++rewriteDeltas != 1)
            {
                return false;
            }
        }
    }
    bool pool = mode == "pool" || mode == "rewrite";
    bool rewrite = mode == "rewrite";
    return (pool || mode == "epoch" || mode == "progress" || mode == "std-checks") &&
        input.eof() && workerRows.empty() && !completedThreads && summaries == (rewrite ? 2u : 1u) &&
        poolDeltas == (pool ? 1u : 0u) && rewriteDeltas == (rewrite ? 1u : 0u);
}

LockFreeHashMapRunResult LockFreeHashMapRunner::run(const std::string& executable,
    const std::string& argument, const std::string& log, unsigned timeoutSeconds, uintptr_t affinityMask, unsigned secondArgument,
    bool aboveNormal)
{
    LockFreeHashMapRunResult result = { -1, 0 };
#if !defined(_WIN32)
    if (affinityMask != 0 || aboveNormal)
    {
        return result;
    }
#endif
    if (executable.empty() || executable.find('"') != std::string::npos ||
        timeoutSeconds == 0 || timeoutSeconds > 3600)
    {
        return result;
    }
    int validated = 0;
    if ((!argument.empty() && !number(argument.c_str(), 64999, validated)) ||
        secondArgument > 256 || (secondArgument != 0 && argument.empty()))
    {
        return result;
    }
    // 数字第二参数单独校验并分配，不能放开第一参数的空白和任意命令文本限制
    std::string second = secondArgument == 0 ? std::string() : std::to_string(secondArgument);
#if defined(_WIN32)
    ULONGLONG begin = GetTickCount64();
    // 先完成可能抛出的命令缓冲分配，再取得需要显式释放的系统句柄
    std::string command = "\"" + executable + "\"" + (argument.empty() ? "" : " " + argument) +
        (second.empty() ? "" : " " + second);
    std::vector<char> buffer(command.begin(), command.end());
    buffer.push_back(0);
    SECURITY_ATTRIBUTES security = { sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE };
    HANDLE output = CreateFileA(log.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &security,
        CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (output == INVALID_HANDLE_VALUE)
    {
        return result;
    }
    HANDLE input = CreateFileA("NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    STARTUPINFOA startup = {};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = output;
    startup.hStdError = output;
    startup.hStdInput = input;
    PROCESS_INFORMATION child = {};
    bool suspended = affinityMask != 0 || aboveNormal;
    if (input != INVALID_HANDLE_VALUE && CreateProcessA(executable.c_str(), &buffer[0], nullptr,
        nullptr, TRUE, CREATE_NO_WINDOW | (suspended ? CREATE_SUSPENDED : 0) |
        (aboveNormal ? ABOVE_NORMAL_PRIORITY_CLASS : 0), nullptr, nullptr, &startup, &child))
    {
        bool admitted = true;
        if (affinityMask != 0)
        {
            // 在用户代码运行前统一 CPU 集合；设置或复核失败不能退回无约束计时
            DWORD_PTR actual = 0;
            DWORD_PTR system = 0;
            admitted = SetProcessAffinityMask(child.hProcess, affinityMask) != FALSE &&
                GetProcessAffinityMask(child.hProcess, &actual, &system) != FALSE && actual == affinityMask;
        }
        if (aboveNormal)
        {
            DWORD actual = GetPriorityClass(child.hProcess);
            admitted = admitted && actual == ABOVE_NORMAL_PRIORITY_CLASS;
            std::fprintf(stdout, "CHILD_PRIORITY requested=AboveNormal actual=%lu verified=%d\n", actual, admitted != false);
        }
        if (suspended)
        {
            admitted = admitted && ResumeThread(child.hThread) == 1;
        }
        DWORD waited = admitted ? WaitForSingleObject(child.hProcess, timeoutSeconds * 1000UL) : WAIT_FAILED;
        if (waited == WAIT_TIMEOUT || waited == WAIT_FAILED)
        {
            if (waited == WAIT_TIMEOUT)
            {
                try
                {
                    // 普通控制器也保留超时现场，不必依靠调试器改变正常调度后才能复现。
                    std::string dumpPath = log + "-timeout.dmp";
                    HANDLE dump = CreateFileA(dumpPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                        CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
                    if (dump != INVALID_HANDLE_VALUE)
                    {
                        BOOL saved = MiniDumpWriteDump(child.hProcess, child.dwProcessId, dump,
                            static_cast<MINIDUMP_TYPE>(MiniDumpNormal | MiniDumpWithThreadInfo), nullptr, nullptr, nullptr);
                        DWORD error = saved ? 0 : GetLastError();
                        CloseHandle(dump);
                        std::fprintf(stdout, "TIMEOUT_DUMP saved=%d error=%lu path=%s\n", saved != FALSE, error, dumpPath.c_str());
                    }
                    else
                    {
                        std::fprintf(stdout, "TIMEOUT_DUMP open_error=%lu\n", GetLastError());
                    }
                }
                catch (...)
                {
                    std::fprintf(stdout, "TIMEOUT_DUMP allocation_failed\n");
                }
            }
            // 持有创建时取得的进程句柄，不按可复用 PID 终止其他进程
            if (TerminateProcess(child.hProcess, 124))
            {
                WaitForSingleObject(child.hProcess, 5000);
            }
            result.m_code = waited == WAIT_TIMEOUT ? -2 : -1;
        }
        else if (waited == WAIT_OBJECT_0)
        {
            DWORD code = 0;
            if (GetExitCodeProcess(child.hProcess, &code))
            {
                result.m_code = static_cast<int>(code);
            }
        }
        CloseHandle(child.hThread);
        CloseHandle(child.hProcess);
    }
    if (input != INVALID_HANDLE_VALUE)
    {
        CloseHandle(input);
    }
    if (!FlushFileBuffers(output))
    {
        result.m_code = -1;
    }
    CloseHandle(output);
#else
    std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
    int output = open(log.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (output < 0)
    {
        return result;
    }
    // 标准描述符可能已被宿主关闭；先复制到3以上，后续关闭原始输出不能关闭子进程stdout。
    if (output <= STDERR_FILENO)
    {
        int duplicate = fcntl(output, F_DUPFD, STDERR_FILENO + 1);
        close(output);
        output = duplicate;
        if (output < 0)
        {
            return result;
        }
    }
    posix_spawn_file_actions_t actions;
    int initialized = posix_spawn_file_actions_init(&actions);
    int configured = initialized;
    if (configured == 0)
    {
        configured = posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    }
    if (configured == 0)
    {
        configured = posix_spawn_file_actions_adddup2(&actions, output, STDOUT_FILENO);
    }
    if (configured == 0)
    {
        configured = posix_spawn_file_actions_adddup2(&actions, output, STDERR_FILENO);
    }
    if (configured == 0)
    {
        configured = posix_spawn_file_actions_addclose(&actions, output);
    }
    char* arguments[] = { const_cast<char*>(executable.c_str()),
        argument.empty() ? nullptr : const_cast<char*>(argument.c_str()),
        second.empty() ? nullptr : const_cast<char*>(second.c_str()), nullptr };
    pid_t child = 0;
    if (configured == 0 && posix_spawn(&child, executable.c_str(), &actions, nullptr, arguments, environ) == 0)
    {
        for (;;)
        {
            int status = 0;
            pid_t waited = waitpid(child, &status, WNOHANG);
            if (waited == child)
            {
                result.m_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
                break;
            }
            if (waited < 0 && errno != EINTR)
            {
                break;
            }
            if (std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count() >= timeoutSeconds)
            {
                // 未回收子进程的 PID 尚不可复用，只清理本次创建的子进程
                kill(child, SIGKILL);
                while (waitpid(child, &status, 0) < 0 && errno == EINTR)
                {

                }
                result.m_code = -2;
                break;
            }
            usleep(10000);
        }
    }
    if (initialized == 0)
    {
        posix_spawn_file_actions_destroy(&actions);
    }
    int flushed = fsync(output);
    int closed = close(output);
    if (flushed != 0 || closed != 0)
    {
        result.m_code = -1;
    }
#endif
#if defined(_WIN32)
    result.m_seconds = double(GetTickCount64() - begin) / 1000;
#else
    result.m_seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
#endif
    return result;
}

bool LockFreeHashMapRunner::cases(const std::string& executable, const std::string& prefix,
    const std::vector<int>& ids, int repeats)
{
    if (ids.empty() || repeats < 1 || repeats > 100)
    {
        return false;
    }
    for (size_t i = 0; i < ids.size(); ++i)
    {
        if (ids[i] < 1 || ids[i] > 11)
        {
            return false;
        }
    }
    std::ofstream report;
    if (!openReport(prefix + "-cases.csv", report))
    {
        return false;
    }
    report << "id,repeat,exit_code,verified,seconds,log\n";
    bool passed = true;
    for (int repeat = 1; repeat <= repeats; ++repeat)
    {
        for (size_t i = 0; i < ids.size(); ++i)
        {
            std::ostringstream name;
            name << prefix << "-id" << ids[i] << "-r" << repeat << ".log";
            std::ostringstream argument;
            argument << ids[i];
            LockFreeHashMapRunResult result = run(executable, argument.str(), name.str(), 120);
            bool verified = false;
            if (result.m_code == 0)
            {
                std::ifstream log(name.str().c_str());
                verified = verifyCase(log, ids[i]);
            }
            report << ids[i] << ',' << repeat << ',' << result.m_code << ',' << verified << ',' << result.m_seconds << ',' << csvPath(name.str()) << '\n';
            report.flush();
            passed = result.m_code == 0 && verified && bool(report) && passed;
            std::cout << "CASE id=" << ids[i] << " repeat=" << repeat << " exit=" << result.m_code << std::endl;
        }
    }
    report.close();
    return passed && bool(report);
}

bool LockFreeHashMapRunner::workloads(const std::string& executable,
    const std::string& prefix, int scale, int rounds, uintptr_t affinityMask)
{
    if (executable.empty() || scale < 1 || scale > 20 || rounds < 1 || rounds > 9)
    {
        return false;
    }
    const char* workloads[12] = { "read", "cold_after_hot_updates", "mixed_95read", "mixed_50read", "collision_95read",
        "zero_hash_read", "zero_hash_mixed", "cold_after_hot_updates_uncached", "zero_hash_read_uncached", "owned_95read", "owned_50read", "owned_zero_hash" };
    const int iterations[12] = { 200000, 20000, 100000, 100000, 20000, 100000, 20000, 20000, 100000, 100000, 100000, 20000 };
    const int threads[12] = { 1, 1, 4, 4, 4, 1, 4, 1, 1, 4, 4, 4 };
    const int buckets[12] = { 1024, 1, 1024, 1024, 1, 1, 1, 1, 1, 1024, 1024, 1 };
    const int writeEvery[12] = { 0, 0, 20, 2, 20, 0, 20, 0, 0, 20, 2, 20 };
    std::ofstream report;
    if (!openReport(prefix + "-runs.csv", report))
    {
        return false;
    }
    report << "version,round,exit_code,seconds,affinity_mask,log\n";
    std::map<std::string, std::vector<double>> measurements;
    bool passed = true;
    for (int round = 0; round < rounds; ++round)
    {
        std::ostringstream name;
        name << prefix << '-' << "current" << "-r" << round + 1 << ".log";
        std::ostringstream argument;
        argument << scale;
        LockFreeHashMapRunResult result = run(executable, argument.str(), name.str(), 300, affinityMask);
        report << "current" << ',' << round + 1 << ',' << result.m_code << ',' << result.m_seconds << ',' << affinityMask << ',' << csvPath(name.str()) << '\n';
        report.flush();
        passed = result.m_code == 0 && bool(report) && passed;
        std::cout << "COMPARE version=" << "current" << " round=" << round + 1 << " exit=" << result.m_code << std::endl;
        if (result.m_code != 0)
        {
            continue;
        }
        std::ifstream input(name.str().c_str());
        std::string line;
        size_t count = 0;
        std::map<std::string, bool> seen;
        while (std::getline(input, line))
        {
            if (line.compare(0, 9, "WORKLOAD ") != 0)
            {
                continue;
            }
            std::istringstream fields(line);
            std::string field;
            std::string workload;
            double rate = 0;
            bool valid = true;
            std::map<std::string, double> numbers;
            uintptr_t retained = 0;
            uintptr_t afterClear = 0;
            fields >> field;
            while (fields >> field)
            {
                size_t separator = field.find('=');
                if (separator == std::string::npos)
                {
                    valid = false;
                    break;
                }
                const std::string name = field.substr(0, separator);
                const std::string value = field.substr(separator + 1);
                if (name == "name")
                {
                    if (!workload.empty() || value.empty())
                    {
                        valid = false;
                        break;
                    }
                    workload = value;
                    continue;
                }
                const bool integer = name != "ops_per_second" && name != "p50_us" && name != "p95_us" && name != "p99_us";
                uintptr_t countValue = 0;
                if (field.find('\0') != std::string::npos || (integer && !parseMask(value.c_str(), countValue)) ||
                    numbers.count(name))
                {
                    valid = false;
                    break;
                }
                if (integer)
                {
                    if (name == "retained_units")
                    {
                        retained = countValue;
                    }
                    else if (name == "after_clear_units")
                    {
                        afterClear = countValue;
                    }
                    numbers[name] = static_cast<double>(countValue);
                    continue;
                }
                double parsed = 0;
                char tail = 0;
                std::istringstream number(value);
                if (!(number >> parsed) || (number >> tail) || !(parsed >= 0 && parsed < 1e100))
                {
                    valid = false;
                    break;
                }
                numbers[name] = parsed;
            }
            size_t index = 0;
            while (index < 12 && workload != workloads[index])
            {
                ++index;
            }
            const char* required[] = { "threads", "buckets", "iterations", "write_every", "hot_history", "cache_entries", "ops_per_second",
                "p50_us", "p95_us", "p99_us", "retained_units", "after_clear_units", "errors" };
            for (size_t i = 0; i < sizeof(required) / sizeof(required[0]); ++i)
            {
                valid = numbers.count(required[i]) != 0 && valid;
            }
            rate = numbers["ops_per_second"];
            if (index == 12 || !valid || seen[workload] || rate <= 0 || numbers["errors"] != 0 ||
                retained < static_cast<uintptr_t>(threads[index] * 64) || afterClear != retained ||
                numbers["threads"] != threads[index] || numbers["buckets"] != buckets[index] ||
                numbers["iterations"] != iterations[index] * scale || numbers["write_every"] != writeEvery[index] ||
                numbers["hot_history"] != (index == 1 || index == 7 ? 10000 : 0) ||
                numbers["cache_entries"] != (index < 7 ? 4096 : 0) ||
                numbers["p50_us"] > numbers["p95_us"] || numbers["p95_us"] > numbers["p99_us"])
            {
                passed = false;
                continue;
            }
            seen[workload] = true;
            measurements[workload].push_back(rate);
            ++count;
        }
        passed = input.eof() && count == 12 && passed;
    }
    report.close();
    if (!report || !passed)
    {
        return false;
    }
    std::ofstream summary;
    if (!openReport(prefix + "-comparison.csv", summary))
    {
        return false;
    }
    summary << "workload,current_ops_s\n";
    for (auto item = measurements.begin(); item != measurements.end(); ++item)
    {
        std::vector<double>& values = item->second;
        if (values.size() != static_cast<size_t>(rounds))
        {
            return false;
        }
        std::sort(values.begin(), values.end());
        summary << std::setprecision(12) << item->first << ',' <<
            (values[(values.size() - 1) / 2] + values[values.size() / 2]) / 2 << '\n';
    }
    summary.close();
    return bool(summary);
}

/** 解析控制器命令并捕获分配等设施异常
@param [in] argc 参数数量
@param [in] argv cases 程序 前缀 重复次数 [编号列表]，或 workloads 程序 前缀 倍率 轮数
@return 0 全部通过，1 测试失败，2 输入错误，3 设施异常
*/
#if !defined(LOCKFREEHASHMAP_RUNNER_NO_MAIN)
int main(int argc, char** argv)
{
    try
    {
        // 控制器自检子进程，不运行 map，不注入主动崩溃
        int fixture = 0;
        int second = 0;
        if (argc == 3 && LockFreeHashMapRunner::number(argv[1], 3, fixture) &&
            LockFreeHashMapRunner::number(argv[2], 256, second))
        {
            std::cout << "FIXTURE first=" << fixture << " second=" << second << std::endl;
            return fixture == 1 && second == 256 ? 0 : 7;
        }
        if (argc == 2 && LockFreeHashMapRunner::number(argv[1], 4, fixture))
        {
            if (fixture == 4)
            {
#if defined(_WIN32)
                DWORD actual = GetPriorityClass(GetCurrentProcess());
                std::cout << "FIXTURE priority_class=" << actual << std::endl;
                return actual == ABOVE_NORMAL_PRIORITY_CLASS ? 0 : 7;
#else
                return 7;
#endif
            }
            if (fixture == 3)
            {
#if defined(_WIN32)
                Sleep(3000);
#else
                sleep(3);
#endif
            }
            std::cout << "FIXTURE completed=" << fixture << std::endl;
            return fixture == 2 ? 7 : 0;
        }
        if (argc == 3 && std::strcmp(argv[1], "selftest") == 0)
        {
            std::string prefix(argv[2]);
            LockFreeHashMapRunResult success = LockFreeHashMapRunner::run(argv[0], "1", prefix + "-success.log", 5);
            LockFreeHashMapRunResult failure = LockFreeHashMapRunner::run(argv[0], "2", prefix + "-failure.log", 5);
            LockFreeHashMapRunResult timeout = LockFreeHashMapRunner::run(argv[0], "3", prefix + "-timeout.log", 1);
            LockFreeHashMapRunResult duplicate = LockFreeHashMapRunner::run(argv[0], "1", prefix + "-success.log", 5);
            LockFreeHashMapRunResult paired = LockFreeHashMapRunner::run(argv[0], "1", prefix + "-paired.log", 5, 0, 256);
            LockFreeHashMapRunResult badSecond = LockFreeHashMapRunner::run(argv[0], "1", prefix + "-bad-second.log", 5, 0, 257);
            LockFreeHashMapRunResult missingFirst = LockFreeHashMapRunner::run(argv[0], "", prefix + "-missing-first.log", 5, 0, 1);
            std::ofstream evidence;
            bool evidenceChecked = LockFreeHashMapRunner::openReport(prefix + "-exclusive.txt", evidence);
            evidence << "preserved";
            evidence.close();
            evidenceChecked = evidenceChecked && bool(evidence);
            std::ofstream duplicateReport;
            evidenceChecked = !LockFreeHashMapRunner::openReport(prefix + "-exclusive.txt", duplicateReport) && evidenceChecked;
            std::ifstream savedEvidence((prefix + "-exclusive.txt").c_str());
            std::string savedText;
            savedEvidence >> savedText;
            evidenceChecked = bool(savedEvidence) && savedText == "preserved" && evidenceChecked;
            int parsed = 99;
            int failuresBefore = LockFreeHashMapTestThread::failures();
            {
                // 无参数线程故意抛整数，包装器记录失败后正常退出
                LockFreeHashMapTestThread failing([]()
                {
                    throw 7;
                });
            }
            std::atomic<int> completed(0);
            try
            {
                // 无参数线程写独立原子计数，模拟所有者在后续创建步骤遇到异常
                LockFreeHashMapTestThread active([&]()
                {
                    completed.fetch_add(1);
                });
                throw 7;
            }
            catch (int)
            {

            }
            std::vector<int> fakeIds(1, 1);
            bool rejectedIncomplete = !LockFreeHashMapRunner::cases(argv[0], prefix + "-incomplete", fakeIds, 1);
#if defined(_WIN32)
            const std::string resources = "RESOURCES handles_before=3 handles_after=3 threads_before=1 threads_after=1 peak_working_set=4096 cpu_seconds=0 allocation_delta=0\n";
#else
            const std::string resources = "RESOURCES process_metrics=NOT_MEASURED allocation_delta=0\n";
#endif
            const std::string validCase = "BEGIN id=1\n" + resources + "END id=1 result=PASS\nRESULT checks=1 failed=0\n";
            std::istringstream missingStress("BEGIN id=8\n" + resources + "END id=8 result=PASS\nRESULT checks=1 failed=0\n");
            std::istringstream missingShared("BEGIN id=10\n" + resources + "END id=10 result=PASS\nRESULT checks=1 failed=0\n");
            std::istringstream completeCase(validCase);
            bool parserChecked = !LockFreeHashMapRunner::verifyCase(missingShared, 10) &&
                !LockFreeHashMapRunner::verifyCase(missingStress, 8) && LockFreeHashMapRunner::verifyCase(completeCase, 1) &&
                !ValidResources("RESOURCES allocation_delta=0") &&
                !ValidResources("RESOURCES handles_before=1 handles_after=1 threads_before=1 threads_after=1 peak_working_set=1 cpu_seconds=nan allocation_delta=0");
            uintptr_t slotCount = 0;
            parserChecked = parserChecked && !LockFreeHashMapRunner::parseMask("0.5", slotCount) &&
                LockFreeHashMapRunner::parseMask("0", slotCount) && slotCount == 0;
            const std::string fields = " pairs=10000 p50_us=0 p95_us=1 p99_us=2 capacity=128 retained=64 bytes=8192 system_allocations=2\n";
            const std::string rows = "SMOKE buckets=1024" + fields + "SMOKE buckets=8" + fields + "SMOKE buckets=1" + fields;
            const auto validSmoke = [&](const std::string& body) -> bool
            {
                std::istringstream log("BEGIN id=9\n" + body + resources + "END id=9 result=PASS\nRESULT checks=1 failed=0\n");
                return LockFreeHashMapRunner::verifyCase(log, 9);
            };
            std::string reversed(rows);
            reversed.replace(reversed.find("p95_us=1"), 8, "p95_us=3");
            std::string overflow(rows);
            overflow.replace(overflow.find("bytes=8192"), 10, "bytes=18446744073709551616");
            std::string rounded(rows);
            rounded.replace(rounded.find("capacity=128 retained=64"), std::strlen("capacity=128 retained=64"),
                "capacity=9007199254740992 retained=9007199254740993");
            parserChecked = parserChecked && !validSmoke(overflow) && !validSmoke(rounded) && validSmoke(rows) && !validSmoke("") && !validSmoke(rows + rows) && !validSmoke(reversed);
            const std::string invalidCases[] = { validCase + "NOT_RUN id=1 reason=single_thread_host\n",
                validCase + "NOT_RUN subcase=retry_threads reason=single_thread_host\n",
                validCase + "FAIL business check\n", validCase + "UNEXPECTED exception\n", validCase + "MODULE_RESULT id=epoch checks=2 failed=0\n",
                validCase + "END id=1 result=FAIL\n", validCase + "RESULT checks=1 failed=1\n",
                validCase + "RESULT checks=1 failed=0\n", "BEGIN id=1\nEND id=1 result=PASS\nRESULT checks=1 failed=0\n",
                "BEGIN id=1\nRESOURCES allocation_delta=0 allocation_delta=1\nEND id=1 result=PASS\nRESULT checks=1 failed=0\n",
                "BEGIN id=1\n" + resources + "END id=1 result=PASS\nRESULT checks=0 failed=0\n" };
            for (size_t i = 0; i < sizeof(invalidCases) / sizeof(invalidCases[0]); ++i)
            {
                std::istringstream invalid(invalidCases[i]);
                parserChecked = !LockFreeHashMapRunner::verifyCase(invalid, 1) && parserChecked;
            }
            std::istringstream wrongIdentity(validCase);
            std::istringstream wrongModule("MODULE_RESULT id=std-checks checks=1 failed=0\n");
            const std::string poolMarker = "THREADS_COMPLETE id=pool\n";
            const std::string poolEnd = "POOL_ALLOCATION_DELTA 0\nMODULE_RESULT id=pool checks=1 failed=0\n";
            const std::string rewriteMarker = "THREADS_COMPLETE id=rewrite\n";
            const std::string rewriteEnd = "REWRITE_ALLOCATION_DELTA 0\nMODULE_RESULT id=rewrite checks=2 failed=0\n";
            const std::string skippedKey = "NOT_RUN subcase=key_allocation_failure reason=shared_storage\n";
            const std::string skippedValue = "NOT_RUN subcase=string_assignment_failure reason=shared_storage\n";
            const auto skipOrder = [&](const std::string& skipped) -> bool
            {
                std::istringstream log(poolMarker + poolEnd + skipped + rewriteMarker + rewriteEnd);
                return LockFreeHashMapRunner::verifyModule(log, "rewrite");
            };
            std::istringstream lateSkip(poolMarker + poolEnd + rewriteMarker + skippedValue + rewriteEnd);
            std::istringstream trailingSkip(poolMarker + poolEnd + rewriteMarker + rewriteEnd + skippedKey);
            std::istringstream misplacedSkip(skippedKey + poolMarker + poolEnd + rewriteMarker + rewriteEnd);
            std::istringstream completeModule(poolMarker + poolEnd + rewriteMarker + rewriteEnd);
            std::istringstream missingThreads(poolMarker + poolEnd + rewriteEnd);
            std::istringstream duplicateThreads(poolMarker + poolMarker + poolEnd);
            std::istringstream wrongThreads(rewriteMarker + poolEnd);
            std::istringstream truncatedDelta(poolMarker + poolEnd + "POOL_ALLOCATION_DELTA\n");
            std::istringstream earlyDelta("POOL_ALLOCATION_DELTA 0\n" + poolMarker + "MODULE_RESULT id=pool checks=1 failed=0\n");
            std::istringstream lateDelta(poolMarker + "MODULE_RESULT id=pool checks=1 failed=0\nPOOL_ALLOCATION_DELTA 0\n");
            std::istringstream missingSummary(poolMarker + poolEnd + "REWRITE_ALLOCATION_DELTA 0\n");
            std::istringstream missingDelta(poolMarker + poolEnd + rewriteMarker + "MODULE_RESULT id=rewrite checks=2 failed=0\n");
            std::istringstream contradictedModule("MODULE_RESULT id=pool checks=1 failed=1\nMODULE_RESULT id=rewrite checks=2 failed=0\n");
            std::istringstream failedPayload(poolMarker + "POOL_FAILURE missing payload\nPOOL_ALLOCATION_DELTA 0\nMODULE_RESULT id=pool checks=1 failed=0\n");
            std::istringstream mixedSuite("THREADS_COMPLETE id=epoch\nMODULE_RESULT id=epoch checks=2 failed=0\nRESULT checks=2 failed=0\n");
            std::istringstream emptyModule("THREADS_COMPLETE id=epoch\nMODULE_RESULT id=epoch checks=0 failed=0\n");
            parserChecked = !LockFreeHashMapRunner::verifyCase(wrongIdentity, 2) &&
                LockFreeHashMapRunner::verifyModule(completeModule, "rewrite") &&
                skipOrder(skippedKey) && skipOrder(skippedValue) && skipOrder(skippedKey + skippedValue) &&
                !skipOrder(skippedValue + skippedKey) && !skipOrder(skippedKey + skippedKey) && !skipOrder(skippedValue + skippedValue) &&
                !LockFreeHashMapRunner::verifyModule(misplacedSkip, "rewrite") && !LockFreeHashMapRunner::verifyModule(lateSkip, "rewrite") &&
                !LockFreeHashMapRunner::verifyModule(trailingSkip, "rewrite") &&
                !LockFreeHashMapRunner::verifyModule(missingThreads, "rewrite") &&
                !LockFreeHashMapRunner::verifyModule(duplicateThreads, "pool") &&
                !LockFreeHashMapRunner::verifyModule(wrongThreads, "pool") && !LockFreeHashMapRunner::verifyModule(truncatedDelta, "pool") &&
                !LockFreeHashMapRunner::verifyModule(earlyDelta, "pool") && !LockFreeHashMapRunner::verifyModule(lateDelta, "pool") &&
                !LockFreeHashMapRunner::verifyModule(missingSummary, "rewrite") && !LockFreeHashMapRunner::verifyModule(missingDelta, "rewrite") && !LockFreeHashMapRunner::verifyModule(contradictedModule, "rewrite") &&
                !LockFreeHashMapRunner::verifyModule(failedPayload, "pool") && !LockFreeHashMapRunner::verifyModule(mixedSuite, "epoch") &&
                !LockFreeHashMapRunner::verifyModule(emptyModule, "epoch") && !LockFreeHashMapRunner::verifyModule(wrongModule, "progress") && parserChecked;
            std::istringstream truncated("MODULE_RESULT id=progress checks=1 failed=0\n");
            std::istringstream notRejected("FIXTURE_SELFTEST delay=1 rejected=0\nMODULE_RESULT id=progress checks=34 failed=0\n");
            const std::string negative = "PROGRESS api=set_hot cpu=all loaded=0 injected_delay=1 workers=6 window_ms=1200 window_completed=20 min=0 max=5 min_max=0 max_call_ms=2 max_gap_ms=3 failures=0 passed=1";
            parserChecked = parserChecked && !LockFreeHashMapRunner::verifyModule(truncated, "progress") &&
                !LockFreeHashMapRunner::verifyModule(notRejected, "progress") &&
                ValidProgress(negative, 0, 1) && !ValidWorkers(negative, std::vector<std::string>(), 0) && !ValidProgress(negative, 1, 1) &&
                !ValidProgress(std::string(negative).replace(negative.find("20 min"), 2, "1"), 0, 1) &&
                !ValidProgress(std::string(negative).replace(negative.find("max_call_ms=2"), 13, "max_call_ms=?"), 0, 1) &&
                !ValidProgress(std::string(negative).replace(negative.find("min_max=0"), 9, "min_max=1"), 0, 1);
            std::vector<std::string> records;
            for (size_t i = 0; i < 6; ++i)
            {
                const std::string counters = i == 0 ?
                    "entered=0 calls=0 completed=0 window_completed=0 start_delay_ms=1300 first_success_ms=-1" :
                    (i == 1 ? "entered=5 calls=5 completed=5 window_completed=5 start_delay_ms=0 first_success_ms=1" :
                    "entered=4 calls=4 completed=4 window_completed=4 start_delay_ms=0 first_success_ms=1");
                records.push_back("THREAD api=set_hot cpu=all id=" + std::to_string(i) + " loaded=0 injected_delay=1 background=0 " +
                    counters + " cpu_cycles=0 logical_miss=0 failures=0 max_call_ms=" + (i ? "2" : "0") +
                    " max_gap_ms=1200 cpu_ms=0 priority=0");
            }
            const std::string consistent = std::string(negative).replace(negative.find("20 min"), 2, "21");
            const std::string matching = std::string(consistent).replace(consistent.find("max_gap_ms=3"), 12, "max_gap_ms=1200");
            parserChecked = parserChecked && ValidWorkers(matching, records, 0) && !ValidWorkers(consistent, records, 0) &&
                !ValidWorkers(std::string(matching).replace(matching.find("max_call_ms=2"), 13, "max_call_ms=1"), records, 0);
            records[0].replace(records[0].find("max_call_ms=0"), 13, "max_call_ms=2");
            parserChecked = parserChecked && !ValidWorkers(matching, records, 0);
            bool affinityChecked = true;
            bool dumpChecked = true;
            bool priorityChecked = true;
#if defined(_WIN32)
            LockFreeHashMapRunResult prioritized = LockFreeHashMapRunner::run(argv[0], "4", prefix + "-priority.log", 5, 0, 0, true);
            priorityChecked = prioritized.m_code == 0;
            std::ifstream timeoutDump((prefix + "-timeout.log-timeout.dmp").c_str(), std::ios::binary);
            MINIDUMP_HEADER dumpHeader = {};
            timeoutDump.read(reinterpret_cast<char*>(&dumpHeader), sizeof(dumpHeader));
            dumpChecked = bool(timeoutDump) && dumpHeader.Signature == MINIDUMP_SIGNATURE && dumpHeader.NumberOfStreams != 0;
            DWORD_PTR available = 0;
            DWORD_PTR system = 0;
            affinityChecked = GetProcessAffinityMask(GetCurrentProcess(), &available, &system) != FALSE;
            DWORD_PTR selected = available & (~available + 1);
            affinityChecked = affinityChecked && selected != 0;
            if (affinityChecked)
            {
                LockFreeHashMapRunResult pinned = LockFreeHashMapRunner::run(argv[0], "1", prefix + "-affinity.log", 5, selected);
                affinityChecked = pinned.m_code == 0;
            }
#endif
            bool valid = success.m_code == 0 && failure.m_code == 7 && timeout.m_code == -2 && duplicate.m_code == -1 &&
                paired.m_code == 0 && badSecond.m_code == -1 && missingFirst.m_code == -1 &&
                LockFreeHashMapTestThread::failures() == failuresBefore + 1 && completed.load() == 1 && rejectedIncomplete && parserChecked && evidenceChecked && affinityChecked && dumpChecked && priorityChecked &&
                !LockFreeHashMapRunner::number("1x", 10, parsed) && !LockFreeHashMapRunner::number("", 10, parsed) &&
                !LockFreeHashMapRunner::number("99999999999999999999999", 10, parsed) && parsed == 99;
            std::ofstream report;
            if (!LockFreeHashMapRunner::openReport(prefix + "-selftest.txt", report))
            {
                return 1;
            }
            report << "success=" << success.m_code << " failure=" << failure.m_code << " timeout=" << timeout.m_code
                << " duplicate_log=" << duplicate.m_code << " parser=" << valid
                << " incomplete_rejected=" << rejectedIncomplete << " unwind_joined=" << completed.load()
                << " affinity_checked=" << affinityChecked << " timeout_dump_checked=" << dumpChecked << " priority_checked=" << priorityChecked <<
                " second_argument_checked=" << (paired.m_code == 0 && badSecond.m_code == -1 && missingFirst.m_code == -1) << '\n';
            report.close();
            std::cout << "RUNNER_SELFTEST passed=" << (valid && bool(report)) << std::endl;
            return valid && bool(report) && std::cout.flush().good() ? 0 : 1;
        }
        if (argc == 6 && std::strcmp(argv[1], "module") == 0)
        {
            const std::string mode(argv[5]);
            if (mode != "epoch" && mode != "pool" && mode != "rewrite" && mode != "progress" && mode != "std-checks")
            {
                return 2;
            }
            int repeats = 0;
            if (!LockFreeHashMapRunner::number(argv[4], 100, repeats))
            {
                return 2;
            }
            bool passed = true;
            for (int i = 1; i <= repeats; ++i)
            {
                std::ostringstream path;
                path << argv[3] << "-module-r" << i << ".log";
                LockFreeHashMapRunResult result = LockFreeHashMapRunner::run(argv[2], "", path.str(), 120);
                bool verified = false;
                if (result.m_code == 0)
                {
                    std::ifstream report(path.str().c_str());
                    verified = LockFreeHashMapRunner::verifyModule(report, argv[5]);
                }
                passed = passed && result.m_code == 0 && verified;
                std::cout << "MODULE repeat=" << i << " exit=" << result.m_code << " verified=" << verified << std::endl;
            }
            return passed && std::cout.flush().good() ? 0 : 1;
        }
        if ((argc == 5 || argc == 6) && std::strcmp(argv[1], "cases") == 0)
        {
            int repeats = 0;
            if (!LockFreeHashMapRunner::number(argv[4], 100, repeats))
            {
                return 2;
            }
            std::vector<int> ids;
            std::istringstream selection(argc == 6 ? argv[5] : "1,3,4,6,9,2,5,7,8,10,11");
            std::string part;
            while (std::getline(selection, part, ','))
            {
                int id = 0;
                const size_t dash = part.find('-');
                if (part.empty() || part[0] == '0' || (dash != std::string::npos && dash + 1 < part.size() && part[dash + 1] == '0') ||
                    !LockFreeHashMapRunner::number(part.substr(0, dash).c_str(), 11, id))
                {
                    return 2;
                }
                int last = id;
                if (dash != std::string::npos &&
                    (!LockFreeHashMapRunner::number(part.substr(dash + 1).c_str(), 11, last) || last < id))
                {
                    return 2;
                }
                for (; id <= last; ++id)
                {
                    ids.push_back(id);
                }
            }
            if (ids.empty() || (argc == 6 && (argv[5][0] == 0 || argv[5][std::strlen(argv[5]) - 1] == ',')))
            {
                return 2;
            }
            if (argc == 6)
            {
                std::sort(ids.begin(), ids.end());
                ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
            }
            return LockFreeHashMapRunner::cases(argv[2], argv[3], ids, repeats) && std::cout.flush().good() ? 0 : 1;
        }
        if ((argc == 6 || argc == 7) && std::strcmp(argv[1], "workloads") == 0)
        {
            int scale = 0;
            int rounds = 0;
            uintptr_t affinity = 0;
            if (!LockFreeHashMapRunner::number(argv[4], 20, scale) || !LockFreeHashMapRunner::number(argv[5], 9, rounds) ||
                (argc == 7 && !LockFreeHashMapRunner::parseMask(argv[6], affinity)))
            {
                return 2;
            }
            return LockFreeHashMapRunner::workloads(argv[2], argv[3], scale, rounds, affinity) && std::cout.flush().good() ? 0 : 1;
        }
        std::cerr << "module EXE PREFIX REPEATS MODE | cases EXE PREFIX REPEATS [IDS] | workloads EXE PREFIX SCALE ROUNDS [CPU_MASK]" << std::endl;
        return 2;
    }
    catch (const std::exception& error)
    {
        std::cerr << "RUNNER exception=" << error.what() << std::endl;
    }
    catch (...)
    {
        std::cerr << "RUNNER unexpected exception" << std::endl;
    }
    return 3;
}
#endif