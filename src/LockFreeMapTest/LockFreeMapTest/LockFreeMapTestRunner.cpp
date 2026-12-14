#include "LockFreeMapTestRunner.h"
#include "LockFreeMapBenchmarkClock.h"
#include "LockFreeMapTestCopyKey.h"
#include "PlatformTest/PlatformTestAPI.h"
#include "LockFreeMapTest.h"
#include "LockFreeMap/LockFreeMapClock.h"
#include "LockFreeMapStatusTest.h"
#include "LockFreeMapRetryTests.h"
#include "LockFreeMapSearchTest.h"
#ifndef LOCK_FREE_MAP_TEST_SINGLE
#include "LockFreeMapTests.h"
#include "LockFreeMapArrivalTest.h"
#endif
#include <algorithm>
#include <atomic>
#include <cerrno>
#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#ifdef __APPLE__
#include <TargetConditionals.h>
#endif
#include <cstdio>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <map>
#include <memory>
#include <set>
#if defined(_MSC_VER) && !defined(LOCK_FREE_MAP_TEST_SINGLE)
#include <sstream>
#endif
#include <string>
#include <vector>

#ifdef _MSC_VER
// VS2013 也将报告里的中文固定文本写为 UTF-8
#pragma execution_character_set("utf-8")
#endif

FILE* LockFreeMapTestReport::m_file = nullptr;
// 专用宿主每次只运行一个批次，控制线程只写停止请求。
static std::atomic<bool> g_mapStopRequested(false);

void LockFreeMapTestRunner::requestStop()
{
    g_mapStopRequested.store(true);
}

const char* LockFreeMapTestRunner::outcome(int code, bool timedOut, bool complete)
{
    if (timedOut)
    {
        return "TIMEOUT";
    }
    switch (code)
    {
    case 0:
        return complete ? "PASS" : "INCOMPLETE";
    case 1:
        return "FAIL";
    case 2:
        return "BAD_ARGUMENTS";
    case 3:
        return "IO_ERROR";
    case 4:
        return complete ? "CANCELLED" : "INCOMPLETE";
    default:
        return "ABNORMAL_EXIT";
    }
}

/** 校验外层部署宿主提供的追溯字段，禁止分隔符和换行混入报告
@param [in] value 非空指针，指向批号或十六进制摘要
@param [in] digest 为真时只接受六十四个十六进制字符
@return 字段格式符合约定时为真，摘要与产物的对应关系由宿主验证
*/
static bool ValidBatchField(const char* value, bool digest)
{
    const char* allowed = digest ? "0123456789ABCDEFabcdef" :
        "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_-";
    const size_t count = std::strspn(value, allowed);
    return count > 0 && count <= 64 && (!digest || count == 64) && value[count] == 0;
}

/** 按参数原始字节的十六进制记录路径，避免本地路径编码或分隔符干扰报告
@param [in,out] report 已打开的输出流
@param [in] name 固定的报告字段名
@param [in] path 已验证的零结尾参数
@return 所有字节及行尾都写入成功时为真
*/
static bool WriteBatchPath(FILE* report, const char* name, const char* path)
{
    if (std::fprintf(report, "%s,", name) < 0)
    {
        return false;
    }
    for (; *path; ++path)
    {
        if (std::fprintf(report, "%02X", static_cast<unsigned>(static_cast<unsigned char>(*path))) < 0)
        {
            return false;
        }
    }
    return std::fputc('\n', report) != EOF;
}

/** 确定被测程序编译目标，不从运行机器或目录名推断
@return 目标系统及处理器族，位宽另报
*/
static const char* BatchPlatform()
{
#if defined(__EMSCRIPTEN__)
    return "wasm";
#elif defined(_WIN32)
#if defined(_M_ARM) || defined(_M_ARM64) || defined(__arm__) || defined(__aarch64__)
    return "windows-arm";
#else
    return "windows-x86";
#endif
#elif defined(__ANDROID__)
#if defined(__arm__) || defined(__aarch64__)
    return "android-arm";
#else
    return "android-x86";
#endif
#elif defined(__APPLE__)
#if TARGET_OS_SIMULATOR
#if defined(__aarch64__) || defined(__arm64__)
    return "ios-simulator-arm";
#else
    return "ios-simulator-x86";
#endif
#elif TARGET_OS_IPHONE
    return "ios";
#else
#if defined(__aarch64__) || defined(__arm64__)
    return "macos-arm";
#else
    return "macos-x86";
#endif
#endif
#elif defined(__arm__) || defined(__aarch64__)
    return "linux-arm";
#else
    return "linux-x86";
#endif
}

/** 核对取消标记的文件类型和身份，目录、管道和不可读目标均为控制错误
@param [in] path 宿主指定的可读普通文件，未启用时为空指针
@param [in] report 已打开的报告，首次核对前不截断；自检时可为空
@return 缺失为零，报告别名为二，文件错误为三，存在有效标记为四
*/
static int CheckCancelFile(const char* path, FILE* report)
{
    if (!path)
    {
        return 0;
    }
#ifdef _WIN32
    const DWORD attributes = GetFileAttributesA(path);
    if (attributes == INVALID_FILE_ATTRIBUTES)
    {
        const DWORD error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? 0 : 3;
    }
    if ((attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_DEVICE)) != 0)
    {
        return 3;
    }
    HANDLE marker = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (marker == INVALID_HANDLE_VALUE)
    {
        return 3;
    }
    BY_HANDLE_FILE_INFORMATION control, output;
    const bool regular = GetFileType(marker) == FILE_TYPE_DISK && GetFileInformationByHandle(marker, &control);
    if (!CloseHandle(marker) || !regular)
    {
        return 3;
    }
    if (report)
    {
        const int descriptor = _fileno(report);
        if (descriptor < 0)
        {
            return 3;
        }
        HANDLE handle = reinterpret_cast<HANDLE>(_get_osfhandle(descriptor));
        if (GetFileType(handle) == FILE_TYPE_DISK)
        {
            if (!GetFileInformationByHandle(handle, &output))
            {
                return 3;
            }
            if (control.dwVolumeSerialNumber == output.dwVolumeSerialNumber &&
                control.nFileIndexHigh == output.nFileIndexHigh && control.nFileIndexLow == output.nFileIndexLow)
            {
                return 2;
            }
        }
    }
#else
    // 仅查询状态和读取权限，不打开控制文件，避免等待管道的另一端。
    struct stat control, output;
    if (::stat(path, &control) != 0)
    {
        return errno == ENOENT ? 0 : 3;
    }
    if (!S_ISREG(control.st_mode) || ::access(path, R_OK) != 0)
    {
        return 3;
    }
#ifdef __EMSCRIPTEN__
    // NODERAWFS 的标准输出路径为空，其 fstat 按空路径查询。标准输出的重定向由宿主负责。
    if (report == stdout)
    {
        return 4;
    }
#endif
    if (report)
    {
        if (::fstat(::fileno(report), &output) != 0)
        {
            return 3;
        }
        if (control.st_dev == output.st_dev && control.st_ino == output.st_ino)
        {
            return 2;
        }
    }
#endif
    return 4;
}

/** 在用例边界核对文件及进程内取消请求
@param [in] path 可选停止标记
@param [in] report 已打开的报告流
@return 继续为零，路径改变或读取错误为三，协作停止为四
*/
static int CheckBatchStop(const char* path, FILE* report)
{
    const int status = CheckCancelFile(path, report);
    if (status != 0)
    {
        return status == 2 ? 3 : status;
    }
    return g_mapStopRequested.load() ? 4 : 0;
}

/** 打开普通文件报告，启用取消标记时先比对文件身份再截断同一描述符
@param [in] path 报告路径，单个减号代表标准输出
@param [in] cancelFile 可选停止标记
@param [out] report 成功时交给批次使用的报告流，失败时为空
@return 零表示可开始报告，二表示别名冲突，三表示文件错误
*/
static int OpenReport(const char* path, const char* cancelFile, FILE*& report)
{
    const bool console = std::strcmp(path, "-") == 0;
    report = nullptr;
    FILE* stream = stdout;
    if (!console)
    {
#ifdef _WIN32
        const DWORD flags = GetFileAttributesA(path);
        if (flags != INVALID_FILE_ATTRIBUTES && (flags & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_DEVICE)) != 0)
#else
        struct stat info;
        if (::stat(path, &info) == 0 ? !S_ISREG(info.st_mode) : errno != ENOENT)
#endif
        {
            return 3;
        }
#ifdef _WIN32
        stream = std::fopen(path, cancelFile ? "ab" : "wb");
#else
        // Node 在 Windows 上不能截断仅允许追加的句柄。需核对标记时先取得普通写权限，
        // 不预先截断，fdopen 沿用已打开的描述符，确认文件不同后再清空报告。
        const int fd = ::open(path, O_WRONLY | O_CREAT | (cancelFile ? 0 : O_TRUNC), 0666);
        if (fd < 0)
        {
            return 3;
        }
        stream = ::fdopen(fd, "wb");
        if (stream == nullptr)
        {
            ::close(fd);
        }
#endif
    }
    if (stream == nullptr)
    {
        return 3;
    }
#ifdef _WIN32
    // NUL 等保留名可能绕过路径属性检查且写入成功，必须复核实际打开的句柄。
    const int descriptor = _fileno(stream);
    if (descriptor < 0 || (!console && GetFileType(reinterpret_cast<HANDLE>(_get_osfhandle(descriptor))) != FILE_TYPE_DISK))
    {
        if (!console)
        {
            std::fclose(stream);
        }
        return 3;
    }
#endif
    int result = CheckCancelFile(cancelFile, stream);
    if (result == 0 || result == 4)
    {
        if (!console && cancelFile)
        {
#ifdef _WIN32
            result = _chsize_s(descriptor, 0) == 0 ? 0 : 3;
#else
            result = ::ftruncate(::fileno(stream), 0) == 0 ? 0 : 3;
#endif
        }
        if (result != 3)
        {
            report = stream;
            return 0;
        }
    }
    if (!console && std::fclose(stream) != 0)
    {
        return 3;
    }
    return result;
}

bool LockFreeMapTestWithin(uint64_t start, uint64_t duration)
{
    const uint64_t now = LockFreeMapClock::milliseconds();
    return start != 0 && now >= start && now - start < duration;
}

bool LockFreeMapTestRunner::selection(const char* text, std::set<unsigned>& ids)
{
    while (*text != 0)
    {
        unsigned first = 0, last = 0;
        if (!PlatformTest::caseNumber(text, LOCK_FREE_MAP_TEST_OWNER_REUSE, first))
        {
            return false;
        }
        last = first;
        if (*text == '-')
        {
            ++text;
            if (!PlatformTest::caseNumber(text, LOCK_FREE_MAP_TEST_OWNER_REUSE, last) || last < first)
            {
                return false;
            }
        }
        for (unsigned id = first; id <= last; ++id)
        {
            ids.insert(id);
        }
        if (*text == 0)
        {
            break;
        }
        if (*text++ != ',' || *text == 0)
        {
            return false;
        }
    }
    return !ids.empty();
}

int LockFreeMapTestRunner::run(int argc, char** argv)
{
    return dispatch(argc, argv, false);
}

int LockFreeMapTestRunner::dispatch(int argc, char** argv, bool parseOnly)
{
    // 设备测试宿主可直接传入参数，必须在首次读取参数或创建报告之前校验。
    if (argc < 1 || argv == nullptr)
    {
        return 2;
    }
    for (int index = 0; index < argc; ++index)
    {
        if (argv[index] == nullptr)
        {
            return 2;
        }
    }
    typedef std::map<unsigned, LockFreeMapTestEntry> CaseMap;
    const std::initializer_list<CaseMap::value_type> entries = {
        /** 把有序参考检查的错误数转换为注册表布尔结果
        @return 错误数为零时true
        */
        { LOCK_FREE_MAP_TEST_BASIC, { "有序参考随机对照", "与有序参考表逐项相符", false, []() { return LockFreeMapBasic() == 0; } } },
#ifndef LOCK_FREE_MAP_TEST_SINGLE
        { LOCK_FREE_MAP_TEST_TOKENS, { "版本凭据和地址复用", "过期凭据不能提交", false, &LockFreeMapTests::tokens } },
        { LOCK_FREE_MAP_TEST_EXCEPTIONS, { "比较和复制异常", "异常不改原数据", false, &LockFreeMapTests::exceptions } },
        { LOCK_FREE_MAP_TEST_SAME_KEY, { "同键插入唯一胜者", "同键插入只成功一次", false, &LockFreeMapTests::sameKey } },
        { LOCK_FREE_MAP_TEST_PAUSED_READER, { "暂停读者与满容量", "旧读者存活且满池可恢复", false, &LockFreeMapTests::pausedReader } },
        { LOCK_FREE_MAP_TEST_MAXIMUM, { "最高优先级竞争", "仅当前末项凭据可提取", false, &LockFreeMapTests::maximumRace } },
        { LOCK_FREE_MAP_TEST_CLEAR, { "清空和写入竞争", "旧根不得复活", false, &LockFreeMapTests::clearRace } },
        { LOCK_FREE_MAP_TEST_FULL, { "双池满容量释放", "满池拒绝且释放后恢复", false, &LockFreeMapTests::fullPools } },
        { LOCK_FREE_MAP_TEST_SHRINK, { "动态缩容与再增长", "空闲块释放后可再增长", false, &LockFreeMapTests::shrinking } },
        { LOCK_FREE_MAP_TEST_STRESS, { "混合并发压力", "汇合后有序且资源平衡", true, &LockFreeMapTests::stress } },
        { LOCK_FREE_MAP_TEST_OWNERSHIP, { "借用所有权与顺序", "借用期间目标存活", false, &LockFreeMapTests::ownership } },
        { LOCK_FREE_MAP_TEST_ALLOCATIONS, { "逐申请点故障注入", "申请故障逐点回滚", false, &LockFreeMapTests::allocations } },
        { LOCK_FREE_MAP_TEST_LIMITS, { "参数重入版本上限", "非法配置拒绝且版本不回绕", false, &LockFreeMapTests::limits } },
        { LOCK_FREE_MAP_TEST_POOL_CONCURRENCY, { "并发池额度", "并发预留不超额且槽独占", true, &LockFreeMapTests::poolConcurrency } },
        { LOCK_FREE_MAP_TEST_PAUSED_RECLAIMER, { "暂停回收时推进", "暂停回收者不阻止其他调用", false, &LockFreeMapTests::pausedReclaimer } },
        { LOCK_FREE_MAP_TEST_HISTORY_BOUND, { "历史版本有界", "旧版本保留量有界", true, &LockFreeMapTests::historyBound } },
        /** 把池模块检查的错误数转换为注册表布尔结果
        @return 错误数为零时true
        */
        { LOCK_FREE_MAP_TEST_POOL, { "池模块独立检查", "保护期间不释放且预检可恢复", false, []() { return LockFreeMapPoolModule() == 0; } } },
        /** 把公开接口五十二项检查的错误数转换为注册表布尔结果
        @return 错误数为零时true
        */
        { LOCK_FREE_MAP_TEST_HISTORICAL, { "公开接口五十二项检查", "五十二项明细均通过", true, []() { return LockFreeMapHistorical() == 0; } } },
        { LOCK_FREE_MAP_TEST_PAUSED_GROWTH, { "暂停申请与预留额度", "在途预留可见且可退还", false, &LockFreeMapTests::pausedGrowth } },
        { LOCK_FREE_MAP_TEST_RETIRED_VERSION, { "旧版本退役竞争", "旧版本不误删新值", false, &LockFreeMapTests::retiredVersionRace } },
        { LOCK_FREE_MAP_TEST_HELPING, { "描述符帮助和清空", "帮助不复活清空前的索引", false, &LockFreeMapTests::descriptorHelping } },
        { LOCK_FREE_MAP_TEST_FAST_UPDATES, { "无申请更新和条件累加", "条件累加不丢成功更新", true, &LockFreeMapTests::fastUpdates } },
        /** 把四库共存检查的错误数转换为注册表布尔结果
        @return 错误数为零时true
        */
        { LOCK_FREE_MAP_TEST_HEADERS, { "四库公开头共存", "四库共存且相互独立", false, []() { return LockFreeMapHeaders() == 0; } } },
        { LOCK_FREE_MAP_TEST_DIRECT_KEY, { "直接构造键及回滚", "键复制次数和回滚符合约定", false, &LockFreeMapTests::directKeyConstruction } },
        { LOCK_FREE_MAP_TEST_SMALL_BUDGET, { "小预算回收与暂停读者", "小预算维护最终释放旧槽", false, &LockFreeMapTests::smallBudget } },
        { LOCK_FREE_MAP_TEST_SHARED_INDEX, { "索引引用转交与暂停发布者", "转交引用后旧视图有效", false, &LockFreeMapTests::sharedIndex } },
        { LOCK_FREE_MAP_TEST_SLOT_CACHE, { "空槽转交与释放后重建", "转取空槽不占第二条记录", false, &LockFreeMapTests::slotCache } },
        { LOCK_FREE_MAP_TEST_DETACHED_DESTRUCTION, { "独占析构暂停与槽复用", "析构完成前不得复用槽", false, &LockFreeMapTests::detachedDestruction } },
        /** 把竞争协议检查的错误数转换为注册表布尔结果
        @return 错误数为零时true
        */
        { LOCK_FREE_MAP_TEST_CONTENTION, { "竞争让步及暂停请求者", "竞争者暂停不妨碍其他提交", false, []() { return LockFreeMapContentionProtocol() == 0; } } },
        /** 把逐线程进展检查的错误数转换为注册表布尔结果
        @return 错误数为零时true
        */
        { LOCK_FREE_MAP_TEST_PROGRESS, { "生产消费逐线程进展", "逐线程进展及收支守恒", true, []() { return LockFreeMapConcurrentProgress() == 0; } } },
        /** 把查询交错检查的错误数转换为注册表布尔结果
        @return 错误数为零时true
        */
        { LOCK_FREE_MAP_TEST_QUERY_PROGRESS, { "精确查询与结构修改交错", "查询结果正确且变化次数有界", false, []() { return LockFreeMapQueryProgress() == 0; } } },
        { LOCK_FREE_MAP_TEST_OWNER_REUSE, { "保护记录饱和与并发复用", "记录饱和拒绝且归还后可复用", true, &LockFreeMapOwnerReuseTest } },
        { LOCK_FREE_MAP_TEST_LATE_ARRIVAL, { "后来线程逐窗口推进", "后来工作者在采样窗内推进", true, &LockFreeMapArrivalTest::run } },
#endif
        { LOCK_FREE_MAP_TEST_RETRY_OPTIONS, { "容量与竞争独立重试", "竞争和容量开关独立生效", false, &LockFreeMapRetryTest } },
        { LOCK_FREE_MAP_TEST_GROWTH_NOTIFICATION, { "扩容通知合同", "扩容通知与实际新增容量一致", false, &LockFreeMapGrowthTest } },
        { LOCK_FREE_MAP_TEST_CONFIG, { "初始化参数设置", "配置与实测运行行为一致", false, &LockFreeMapConfigurationTest } },
        { LOCK_FREE_MAP_TEST_SEARCH, { "查询边界和自定义顺序", "边界位置符合比较器顺序", false, &LockFreeMapSearchTest } },
        /** 把统一接口样例的错误数转换为注册表布尔结果
        @return 错误数为零时true
        */
        { LOCK_FREE_MAP_TEST_EXAMPLES, { "七端统一接口样例", "全部公开示例满足状态和输出约定", false, []() { return LockFreeMapCompileExamples() == 0; } } },
        /** 执行状态合同检查并记录其结果
        @return 检查返回零且报告写入成功时true
        */
        { LOCK_FREE_MAP_TEST_STATUS_CONTRACT, { "普通接口重试与资源错误", "普通接口区分竞争和资源不足", false, []()
        {
            const int result = LockFreeMapStatusContract();
            return std::fprintf(LockFreeMapTestReport::m_file, "status_contract,result,%d\n", result) > 0 && result == 0;
        } } },
        /** 把平台能力检查的错误数转换为注册表布尔结果
        @return 错误数为零时true
        */
        { LOCK_FREE_MAP_TEST_PLATFORM, { "原子对齐及低内存", "原子无锁且对齐和失败状态正确", false, []() { return LockFreeMapPlatform() == 0; } } },
        { LOCK_FREE_MAP_TEST_ARGUMENTS, { "参数与报告错误退出码", "非法命令拒绝且终态分类正确", false, &LockFreeMapTestRunner::arguments } }
    };
    CaseMap cases(entries.begin(), entries.end());
    // map 会合并重复键；先核对原始条数，再检查本目标应有的编号。
    if (cases.size() != entries.size())
    {
        return 1;
    }
#ifdef LOCK_FREE_MAP_TEST_SINGLE
    const unsigned required[] = { LOCK_FREE_MAP_TEST_BASIC, LOCK_FREE_MAP_TEST_EXAMPLES, LOCK_FREE_MAP_TEST_PLATFORM,
        LOCK_FREE_MAP_TEST_ARGUMENTS, LOCK_FREE_MAP_TEST_STATUS_CONTRACT, LOCK_FREE_MAP_TEST_RETRY_OPTIONS,
        LOCK_FREE_MAP_TEST_GROWTH_NOTIFICATION, LOCK_FREE_MAP_TEST_SEARCH, LOCK_FREE_MAP_TEST_CONFIG };
    if (cases.size() != sizeof(required) / sizeof(required[0]))
    {
        return 1;
    }
    for (size_t index = 0; index < cases.size(); ++index)
    {
        if (cases.find(required[index]) == cases.end())
        {
            return 1;
        }
    }
#else
    if (cases.size() != LOCK_FREE_MAP_TEST_OWNER_REUSE)
    {
        return 1;
    }
#endif
    for (auto item = cases.begin(); item != cases.end(); ++item)
    {
        if (item->first < 1 || item->first > LOCK_FREE_MAP_TEST_OWNER_REUSE || item->second.m_run == nullptr ||
            item->second.m_name == nullptr || item->second.m_name[0] == 0 ||
            item->second.m_expected == nullptr || item->second.m_expected[0] == 0)
        {
            return 1;
        }
    }
#ifndef LOCK_FREE_MAP_TEST_SINGLE
    // 独立进程自查使用真实线程异常进入累计计数；第一项失败不应污染下一项。
    const bool accounting = argc > 1 && std::strcmp(argv[1], "--check-accounting") == 0;
    if (accounting)
    {
        cases.clear();
        /** 启动受控异常线程以检查框架失败计数
        @return 线程回收成功时true，线程异常由框架独立计为失败
        */
        cases.insert(std::make_pair(1U, LockFreeMapTestEntry{ "预期线程异常", "预期失败", false, []() -> bool
        {
            /** 故意抛出线程异常，验证入口捕获并累计失败
            */
            LockFreeMapTestThread worker([]() { throw std::runtime_error("controlled worker failure"); });
            return worker.join();
        } }));
        /** 给故障自检提供随后正常用例，确认失败状态被正确隔离
        @return 始终返回true
        */
        cases.insert(std::make_pair(2U, LockFreeMapTestEntry{ "随后正常用例", "预期成功", false, []() -> bool { return true; } }));
        // 第三项在执行边界实际持有一个载荷至第四项结束，验证资源增量的故障归属。
        cases.insert(std::make_pair(3U, LockFreeMapTestEntry{ "载荷未归还", "预期失败", false, cases.find(2)->second.m_run }));
        cases.insert(std::make_pair(4U, LockFreeMapTestEntry{ "故障后独立正常用例", "预期成功", false, cases.find(2)->second.m_run }));
    }
#else
    const bool accounting = false;
#endif
    std::set<unsigned> selected;
    const char* mode = "--all";
#if defined(__EMSCRIPTEN__) || defined(__ANDROID__) || defined(__APPLE__)
    const char* reportPath = "-";
#else
    const char* reportPath = "LockFreeMapTest-result.csv";
#endif
    const char* batch = nullptr;
    const char* source = "UNVERIFIED";
    const char* artifact = "UNVERIFIED";
    const char* cancelFile = nullptr;
    unsigned repeats = 1;
    bool modeSet = false, repeatSet = false, reportSet = false;
    for (int index = 1; index < argc; ++index)
    {
        const char* arg = argv[index];
        if (index == 1 && accounting)
        {
            continue;
        }
        if (batch == nullptr && std::strcmp(arg, "--batch") == 0 && argc - index >= 4)
        {
            batch = argv[++index];
            source = argv[++index];
            artifact = argv[++index];
            if (!ValidBatchField(batch, false) || std::strncmp(batch, "--", 2) == 0 ||
                !ValidBatchField(source, true) || !ValidBatchField(artifact, true))
            {
                return 2;
            }
        }
        else if (cancelFile == nullptr && std::strcmp(arg, "--cancel-file") == 0 && index + 1 < argc)
        {
            cancelFile = argv[++index];
            if (*cancelFile == 0 || std::strncmp(cancelFile, "--", 2) == 0)
            {
                return 2;
            }
        }
        else if (!reportSet && std::strcmp(arg, "--report") == 0 && index + 1 < argc)
        {
            reportSet = true;
            reportPath = argv[++index];
            if (std::strncmp(reportPath, "--", 2) == 0)
            {
                return 2;
            }
        }
        else if (!repeatSet && std::strcmp(arg, "--repeat") == 0 && index + 1 < argc)
        {
            const char* value = argv[++index];
            repeatSet = true;
            if (!PlatformTest::caseNumber(value, 50, repeats) || *value != 0)
            {
                return 2;
            }
        }
        else if (!accounting && !modeSet && (std::strcmp(arg, "--all") == 0 || std::strcmp(arg, "--instant") == 0 ||
            std::strcmp(arg, "--stress") == 0 || std::strcmp(arg, "--ids") == 0 || std::strcmp(arg, "--cases") == 0))
        {
            mode = std::strcmp(arg, "--cases") == 0 ? "--ids" : arg;
            modeSet = true;
            if (std::strcmp(mode, "--ids") == 0 && (index + 1 == argc || !selection(argv[++index], selected)))
            {
                return 2;
            }
        }
        else
        {
            return 2;
        }
    }
#ifdef LOCK_FREE_MAP_TEST_FIXED_HEAP
    if (!modeSet)
    {
        mode = "--ids";
        if (!selection("24,35,40", selected))
        {
            return 2;
        }
    }
#endif
    if (std::strcmp(mode, "--ids") != 0)
    {
        for (auto entry = cases.begin(); entry != cases.end(); ++entry)
        {
            if (std::strcmp(mode, "--all") == 0 ||
                (entry->second.m_stress == (std::strcmp(mode, "--stress") == 0)))
            {
                selected.insert(entry->first);
            }
        }
    }
    if (selected.empty())
    {
        return 2;
    }
    for (auto id = selected.begin(); id != selected.end(); ++id)
    {
        if (cases.find(*id) == cases.end())
        {
            return 2;
        }
    }
    if (cancelFile && std::strcmp(cancelFile, reportPath) == 0)
    {
        return 2;
    }
    if (parseOnly)
    {
        return 0;
    }
    // 预先排好执行顺序，打开报告及启用资源跟踪后不再为此分配内存。
    std::vector<unsigned> order(selected.begin(), selected.end());
    if (std::strcmp(mode, "--all") == 0)
    {
        /** 让瞬时用例排在压力用例之前，同组保留编号顺序
        @param [in] id 已验证存在的测试编号
        @return 瞬时用例返回true
        */
        std::stable_partition(order.begin(), order.end(), [&cases](unsigned id)
        {
            return !cases.find(id)->second.m_stress;
        });
    }

    // 不把空文件名交给 MSVC 的无效参数处理器
    if (*reportPath == 0)
    {
        return 3;
    }
#if defined(_MSC_VER) && !defined(LOCK_FREE_MAP_TEST_SINGLE)
    // VS 运行库首次格式化数字时会建立进程级区域设置缓存。仅初始化报告设施，不调用被测库。
    // 离开作用域后再取资源基线，仍逐轮检查从首个用例开始的全部分配。
    {
        std::ostringstream format;
        format << 1u << ',' << 2ULL;
        if (format.str() != "1,2")
        {
            return 3;
        }
    }
#endif
    const bool console = std::strcmp(reportPath, "-") == 0;
    FILE* report = nullptr;
    const int openResult = OpenReport(reportPath, cancelFile, report);
    if (openResult != 0)
    {
        return openResult;
    }
    // 报告负例只允许在此之前失败。宿主若意外接受目录路径，禁止覆盖外层报告或进入用例。
    if (LockFreeMapTestReport::m_file != nullptr)
    {
        if (!console)
        {
            std::fclose(report);
        }
        return 1;
    }
    g_mapStopRequested.store(false);
    LockFreeMapTestReport::m_file = report;
    // 打开报告后，用例之外不再执行需要申请内存的容器操作
    bool written = std::fprintf(report, "repeat,id,name,result\n") > 0;
#ifdef NDEBUG
    const char* build = "release";
#else
    const char* build = "debug";
#endif
#ifdef LOCK_FREE_MAP_TEST_SINGLE
    const char* threads = "single";
#else
    const char* threads = "concurrent";
#endif
    const uint64_t batchStart = LockFreeMapBenchmarkClock::nanoseconds();
    written = std::fprintf(report, "batch,%s,%s,%s,%s,%u,%s,%s,%s,%u\n",
        batch ? batch : "UNVERIFIED", source, artifact, BatchPlatform(), static_cast<unsigned>(8 * sizeof(void*)),
        build, threads, accounting ? "--check-accounting" : mode, repeats) > 0 && written;
    written = WriteBatchPath(report, "program_hex", argv[0]) && written;
    written = WriteBatchPath(report, "report_hex", reportPath) && written;
    for (auto item = cases.begin(); item != cases.end(); ++item)
    {
        const LockFreeMapTestEntry& entry = item->second;
        written = std::fprintf(report, "case_plan,%u,%s,%s,%s,%s\n", item->first, entry.m_name,
            entry.m_stress ? "stress" : "instant", entry.m_expected,
            selected.count(item->first) ? "SELECTED" : "NOT_SELECTED") > 0 && written;
    }
    written = std::fflush(report) == 0 && std::ferror(report) == 0 && written;
    unsigned failures = 0, completed = 0, passedTotal = 0;
    int stopped = 0;
#ifndef LOCK_FREE_MAP_TEST_SINGLE
    // 首轮也必须归还本轮申请，不能把首次泄漏算入基准。
    const int64_t warmOutstanding = LockFreeMapTestFaults::m_outstanding.load();
    size_t warmThreads = 0, warmHandles = 0;
    const bool baseline = LockFreeMapTests::resources(warmThreads, warmHandles) && LockFreeMapTestValue::m_live.load() == 0;
    if (!baseline)
    {
        ++failures;
    }
    LockFreeMapTestFaults::m_failAfter.store(-1);
    const int previousFaultMode = LockFreeMapTestFaults::m_enabled.exchange(1);
#endif
    for (unsigned repeat = 0; repeat < repeats; ++repeat)
    {
        unsigned stress = 0, passedCount = 0, total = 0;
#ifndef LOCK_FREE_MAP_TEST_SINGLE
        std::unique_ptr<LockFreeMapTestValue> held;
#endif
        for (auto id = order.begin(); id != order.end(); ++id)
        {
            const LockFreeMapTestEntry& entry = cases.find(*id)->second;
            if (stopped == 0)
            {
                stopped = written ? CheckBatchStop(cancelFile, report) : 3;
            }
            if (stopped == 0)
            {
                written = std::fprintf(report, "case_start,%u,%u,%s\n", repeat + 1, *id,
                    entry.m_stress ? "stress" : "instant") > 0;
                written = std::fflush(report) == 0 && std::ferror(report) == 0 && written;
                if (!written)
                {
                    // 开始记录无法持久化时不执行该项，后续项目也不得启动。
                    stopped = 3;
                }
            }
            if (stopped != 0)
            {
                written = std::fprintf(report, "case_not_run,%u,%u,NOT_RUN,%s\n", repeat + 1, *id,
                    stopped == 4 ? "CANCELLED" : "IO_ERROR") > 0 && written;
                continue;
            }
            ++total;
            stress += entry.m_stress ? 1U : 0U;
            const uint64_t begin = LockFreeMapBenchmarkClock::nanoseconds();
            bool passed = false;
#ifndef LOCK_FREE_MAP_TEST_SINGLE
            const int liveBefore = LockFreeMapTestValue::m_live.load();
            const size_t errorsBefore = LockFreeMapTestThread::m_errors.load();
            const size_t timeoutsBefore = LockFreeMapTestValue::m_timeouts.load();
#endif
            try
            {
#ifndef LOCK_FREE_MAP_TEST_SINGLE
                if (accounting && *id == 3)
                {
                    held.reset(new (std::nothrow) LockFreeMapTestValue(1));
                }
#endif
                passed = entry.m_run();
            }
            catch (const std::exception& error)
            {
                std::fprintf(LockFreeMapTestReport::m_file, "case=%u exception=%s\n", *id, error.what());
            }
            catch (...)
            {
                std::fprintf(LockFreeMapTestReport::m_file, "case=%u unexpected exception\n", *id);
            }
#ifndef LOCK_FREE_MAP_TEST_SINGLE
            LockFreeMapTestFaults::m_failAfter.store(-1);
            LockFreeMapTestFaults::m_pauseAllocation.store(-1);
            LockFreeMapTestValue::m_throwCopy.store(0);
            LockFreeMapTestValue::m_throwAssignment.store(0);
            LockFreeMapTestValue::m_pauseCopyValue.store(-1);
            LockFreeMapTestValue::m_pauseDestructorValue.store(-1);
            LockFreeMapTestLess::m_throw.store(0);
            LockFreeMapTestLess::m_throwConstructor.store(0);
            // 批次仍保留累计失败；单项只归属本项新增错误，避免一个故障污染后续结果。
            passed = passed && LockFreeMapTestValue::m_live.load() == liveBefore &&
                LockFreeMapTestThread::m_errors.load() == errorsBefore && LockFreeMapTestValue::m_timeouts.load() == timeoutsBefore;
#endif
            LockFreeMapTestCopyKey::m_failOnCopy = 0;
            const uint64_t end = LockFreeMapBenchmarkClock::nanoseconds();
            const bool timed = begin != 0 && end >= begin;
            passed = passed && timed;
            written = std::fprintf(report, "case_elapsed_ns,%u,%u,%llu\n", repeat + 1, *id,
                static_cast<unsigned long long>(timed ? end - begin : 0)) > 0 && written;
            passedCount += passed ? 1U : 0U;
            failures += passed ? 0 : 1;
            written = (std::fprintf(report, "%u,%u,%s,%s\n", repeat + 1, *id, entry.m_name, passed ? "PASS" : "FAIL") > 0) && written;
            // 每项落盘，异常终止时仍可确定最后完成的用例；不影响独立吞吐基准
            written = std::fflush(report) == 0 && std::ferror(report) == 0 && written;
        }
        completed += total;
        passedTotal += passedCount;
        written = std::fprintf(report, "case_summary,%u,instant=%u,stress=%u,passed=%u,failed=%u\n",
            repeat + 1, total - stress, stress, passedCount, total - passedCount) > 0 && written;
#ifndef LOCK_FREE_MAP_TEST_SINGLE
        held.reset();
        const int64_t outstanding = LockFreeMapTestFaults::m_outstanding.load();
        // 负数代表分配与释放没有成对进入跟踪器，首轮也不能当作合法基线
        const bool balanced = outstanding >= 0 && outstanding == warmOutstanding && LockFreeMapTestValue::m_live.load() == 0;
        failures += balanced ? 0 : 1;
        size_t threads = 0, handles = 0;
        bool observed = LockFreeMapTests::resources(threads, handles);
#ifdef _WIN32
        const uint64_t resourceStart = LockFreeMapClock::milliseconds();
        while (observed && (handles > warmHandles || threads > warmThreads) && LockFreeMapTestWithin(resourceStart, 1000))
        {
            Sleep(1);
            observed = LockFreeMapTests::resources(threads, handles) && LockFreeMapTestWithin(resourceStart, 1000);
        }
#endif
        const bool resourcesOk = baseline && observed && handles <= warmHandles && threads <= warmThreads;
        failures += resourcesOk ? 0 : 1;

#ifdef _WIN32
        written = (std::fprintf(report, "resource_counts,%u,%lld,%llu,%llu\n", repeat + 1, static_cast<long long>(outstanding), static_cast<unsigned long long>(handles), static_cast<unsigned long long>(threads)) > 0) && written;
#else
        written = (std::fprintf(report, "resource_counts,%u,%lld,NOT_MEASURED,NOT_MEASURED\n", repeat + 1, static_cast<long long>(outstanding)) > 0) && written;
#endif
        written = (std::fprintf(report, "%u,0,resources,%s\n", repeat + 1,
            resourcesOk && balanced ? "PASS" : "FAIL") > 0) && written;
#endif
    }
#ifndef LOCK_FREE_MAP_TEST_SINGLE
    LockFreeMapTestFaults::m_enabled.store(previousFaultMode);
#endif
    // 最后一项执行中也可能收到停止请求，保留该项实际结果并据此确定批次终态。
    if (stopped == 0)
    {
        stopped = CheckBatchStop(cancelFile, report);
    }
    const uint64_t batchEnd = LockFreeMapBenchmarkClock::nanoseconds();
    const bool timed = batchStart != 0 && batchEnd >= batchStart;
    failures += timed ? 0 : 1;
    const unsigned planned = static_cast<unsigned>(order.size()) * repeats;
    written = std::fflush(report) == 0 && std::ferror(report) == 0 && written;
    const int result = !written || stopped == 3 ? 3 : failures ? 1 : stopped;
    written = std::fprintf(report, "batch_summary,%s,planned=%u,passed=%u,failed=%u,not_run=%u,elapsed_ns=%llu\n",
        outcome(result, false, true), planned, passedTotal, completed - passedTotal, planned - completed,
        static_cast<unsigned long long>(timed ? batchEnd - batchStart : 0)) > 0 && written;
    written = (std::fprintf(report, "failures,%u\n", failures) > 0) && written;
    written = std::ferror(report) == 0 && written;
    written = (console ? std::fflush(report) : std::fclose(report)) == 0 && written;
    LockFreeMapTestReport::m_file = nullptr;

    return !written ? 3 : result;
}

bool LockFreeMapTestRunner::arguments()
{
    if (std::strcmp(outcome(0, false, true), "PASS") || std::strcmp(outcome(1, false, true), "FAIL") ||
        std::strcmp(outcome(2, false, false), "BAD_ARGUMENTS") || std::strcmp(outcome(3, false, false), "IO_ERROR") ||
        std::strcmp(outcome(4, false, true), "CANCELLED") || std::strcmp(outcome(4, false, false), "INCOMPLETE") ||
        std::strcmp(outcome(0, true, true), "TIMEOUT") || std::strcmp(outcome(139, false, false), "ABNORMAL_EXIT") ||
        std::strcmp(outcome(0, false, false), "INCOMPLETE"))
    {
        return false;
    }
    const std::string hash(64, 'a');
    const std::vector<std::vector<std::string>> invalid = {
        { "test", "--batch", "name", hash }, { "test", "--batch", "bad,name", hash, hash },
        { "test", "--batch", "ok", hash, hash + "f" }, { "test", "--batch", "ok", std::string(64, 'g'), hash },
        { "test", "--batch", "ok", hash, hash, "--batch", "b", hash, hash },
        { "test", "--cancel-file", "" }, { "test", "--cancel-file", "same", "--report", "same" },
        { "test", "--cancel-file", "f", "--cancel-file", "g" },
        { "test", "--ids", "" }, { "test", "--ids", "0" }, { "test", "--ids", "1x" },
        { "test", "--ids", "3-2" }, { "test", "--ids", "1," }, { "test", "--ids", "1--2" },
        { "test", "--ids", "999" }, { "test", "--ids", "1-99999999999999999999" },
        { "test", "--ids", "-1" }, { "test", "--all", "--instant" },
        { "test", "--repeat", "0" }, { "test", "--repeat", "51" }, { "test", "--repeat", "1junk" },
        { "test", "--check-accounting", "--ids", "2", "--report", "-" },
        { "test", "--cases", "42" }, { "test", "--cases", "01" }, { "test", "--report", "--all" },
        { "test", "--repeat", "1", "--repeat", "1" }, { "test", "--report", "-", "--report", "-" },
        { "test", "--unknown" }, { "test", "--report" }, { "test", "--ids" }
    };
    for (size_t index = 0; index < invalid.size(); ++index)
    {
        std::vector<char*> parameters;
        for (size_t field = 0; field < invalid[index].size(); ++field)
        {
            // 被测入口只读参数，字符串的存储在整次调用内保持有效
            parameters.push_back(const_cast<char*>(invalid[index][field].c_str()));
        }
        if (dispatch(static_cast<int>(parameters.size()), parameters.data(), true) != 2)
        {
            return false;
        }
    }
    char program[] = "test", ids[] = "--ids", first[] = "1", report[] = "--report", empty[] = "";
    char* missing[] = { program, nullptr };
    if (dispatch(0, missing, true) != 2 || dispatch(1, nullptr, true) != 2 || dispatch(2, missing, true) != 2)
    {
        return false;
    }
    char* parameters[] = { program, ids, first, report, empty };
    if (dispatch(5, parameters, true) != 0 || run(5, parameters) != 3)
    {
        return false;
    }
#ifdef _WIN32
    char device[] = "NUL";
    parameters[4] = device;
    if (run(5, parameters) != 3)
    {
        return false;
    }
#endif
    char directory[] = "/";
    parameters[4] = directory;
    return CheckCancelFile(directory, nullptr) == 3 && run(5, parameters) == 3;
}