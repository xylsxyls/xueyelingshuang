#include "SemaphoreTest.h"
#include "SemaphorePolicyTests.h"
#include "SemaphoreTestProcess.h"
#include "SemaphoreTests.h"
#include "PlatformTest/PlatformTestAPI.h"
#if defined(_WIN32) && defined(PROCESS_WORK_PORTABLE_NOTIFY)
#include "SemaphoreTestProcessMemory.h"
#elif !defined(_WIN32)
#include "SemaphoreProcessMemory.h"
#endif
#ifdef _WIN32
#include "SemaphorePerformance.h"
#endif
#include <algorithm>
#include <cctype>
#include <limits>
#include <locale>
#include <map>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <chrono>
#include <thread>
#include <utility>
#include <fstream>
#include <sstream>
#include <stdexcept>

// 编号、场景、预期和分类只在此表维护，所有运行模式共用
static const SemaphoreTestCase kCases[] = {{SemaphoreTestCount, L"积存计数与重置", L"发布和消费数量完全一致", false, L"原生公开接口"},
    {SemaphoreTestDeadline, L"固定超时预算", L"固定预算超时，白盒另验证无关提示不重置预算", false, L"原生公开接口"},
    {SemaphoreTestOverflow, L"64位计数上限", L"满载探测不提交，普通发布等空位", false, L"原生白盒"},
    {SemaphoreTestContention, L"多生产多消费", L"无丢失重复且正常退出", true, L"原生公开接口"},
    {SemaphoreTestVisibility, L"发布获取可见性", L"普通数据在成功等待后可见", false, L"原生公开接口"},
    {SemaphoreTestEvent, L"非积存事件", L"事件不留给未来等待者", false, L"原生公开接口"},
    {SemaphoreTestMixed, L"计数与事件混合", L"事件不增加或消费许可", false, L"原生公开接口"},
    {SemaphoreTestRegistration, L"登记睡眠边界", L"受控交错不丢通知", false, L"原生白盒"},
    {SemaphoreTestBroadcast, L"广播快照集合", L"后登记者不消费旧广播", false, L"原生白盒"},
    {SemaphoreTestGrowth, L"池增长策略", L"阈值及最大容量正确", false, L"原生白盒"},
    {SemaphoreTestAllocation, L"批次申请回滚", L"部分申请失败不泄漏预算", false, L"原生白盒"},
    {SemaphoreTestShrink, L"动态缩容", L"遵守空闲期限和初始下限", false, L"原生白盒"},
    {SemaphoreTestRetirement, L"暂停读者回收保护", L"借用期间不复用记录", false, L"原生白盒"},
    {SemaphoreTestPoolStress, L"事件池并发压力", L"容量守恒且记录安全回收", true, L"原生公开接口"},
    {SemaphoreTestSystemFault, L"系统故障与提交状态", L"提交后错误不能伪报未提交", false, L"原生白盒"},
    {SemaphoreTestName, L"命名通知边界", L"不存在对象不被打开创建", false, L"原生命名后端"},
    {SemaphoreTestIpc, L"真实跨进程通知", L"双方握手计数及退出成功", false, L"桌面双进程或移动双宿主"},
    {SemaphoreTestExit, L"无限等待退出唤醒", L"退出通知后线程全部回收", false, L"原生公开接口"},
    {SemaphoreTestResource, L"资源回落及空闲CPU", L"空闲不忙转，Windows句柄和白盒堆分配各自回到基线", true, L"原生"},
    {SemaphoreTestEventReuse, L"事件记录复用", L"旧广播不命中新代记录", false, L"原生白盒"},
    {SemaphoreTestHeap, L"实际堆申请故障", L"惰性初始化失败允许恢复", false, L"原生白盒"},
    {SemaphoreTestObjectType, L"同名错误资源类型", L"不接受同名错误内核对象", false, L"Windows 原生，排除两种命名替身"},
    {SemaphoreTestQueue, L"四库头与真实队列消费", L"8000项提交和消费集合一致", true, L"启用 Queue 集成"},
    {SemaphoreTestWasmMain, L"Wasm主线程能力", L"不支持阻塞和命名IPC明确失败", false, L"Wasm普通或pthread模块的主线程"},
    {SemaphoreTestWasmWorker, L"Wasm工作线程等待", L"主循环通知和工作线程超时正确", false, L"Wasm pthread模块"},
    {SemaphoreTestReservation, L"并发扩容预算", L"预留与已分配合计不超限", false, L"原生白盒"},
    {SemaphoreTestPausedWaiter, L"暂停等待者不私占许可", L"其他消费者仍能取得许可", false, L"原生白盒"},
    {SemaphoreTestPolicy, L"跨库边界策略副本", L"副本存活并正确报告回调异常", false, L"原生真实静态/DLL消费者优先"},
    {SemaphoreTestNameCompatibility, L"命名规则与平台边界", L"合法名称可连接并完成通知", false, L"原生命名后端"},
    {SemaphoreTestPartialClose, L"部分关闭故障", L"剩余资源可重试关闭", false, L"Windows 移动映射白盒"},
    {SemaphoreTestPerformance, L"公共接口综合性能", L"工作量正确并记录全量指标", true, L"Windows Release 消费者或 Wasm Release"},
    {SemaphoreTestLazyPool, L"首次事件池并发创建", L"候选只有一次发布且失败不泄漏", false, L"原生白盒"},
    {SemaphoreTestNativeIpc, L"直接原生IPC对照", L"直接系统调用计数守恒", true, L"Windows Release NativeControl 对照"},
    {SemaphoreTestNativeCombined, L"原生组合调用诊断", L"组合原生往返计数守恒", true, L"Windows Release NativeControl 对照"},
    {SemaphoreTestIpcCombined, L"IPC组合接口边界", L"独立报告发送和消费状态", false, L"原生命名后端"},
    {SemaphoreTestIpcExchange, L"双进程组合往返", L"200次组合往返逐轮核对提交及两端余量", false, L"桌面双进程或移动双宿主"},
    {SemaphoreTestCombinedFault, L"组合操作各阶段故障", L"未知结果不能被当作可重发", false, L"原生白盒"},
    {SemaphoreTestLocalCombined, L"本地组合准备状态", L"四种准备组合及总预算正确", false, L"原生公开接口"},
    {SemaphoreTestPreparedEvent, L"预备之后事件兼容", L"原有事件用途保持", false, L"原生公开接口"},
    {SemaphoreTestLocalFault, L"本地组合提交资源边界", L"64位溢出及句柄回收正确", false, L"原生白盒"},
    {SemaphoreTestCombinedContention, L"并发组合计数", L"2000个许可无丢失重复", true, L"原生公开接口"},
    {SemaphoreTestHandoffPerformance, L"冷唤醒和IPC往返性能", L"保留有序样本及逐轮分位数", true, L"Windows Release 消费者"},
    {SemaphoreTestWasmCombined, L"Wasm组合等待", L"工作线程组合等待及主循环通知正确", false, L"Wasm pthread模块"},
    {SemaphoreTestHarness, L"测试选择及失败判定自检", L"拒绝非法空选择且捕获失败退出", false, L"桌面批次，完整校验需子进程"},
    {SemaphoreTestBenchmarkSmoke, L"公开接口性能烟测", L"计数和往返烟测通过", true, L"Windows Release 消费者"},
    {SemaphoreTestPublicationReservation, L"发布前容量预留", L"批次接入可用链前竞争者可重试", false, L"原生白盒"},
    {SemaphoreTestAlignment, L"真实栈对象对齐", L"不同栈帧及线程中的计数对象满足8字节对齐", false, L"Windows 栈对齐"},
    {SemaphoreTestEventPerformance, L"事件后端性能诊断", L"相同代次工作量记录默认及预备后端延迟", true, L"Windows Release 消费者"},
    {SemaphoreTestCountPerformance, L"计数与生命周期性能", L"独立复测完整计数工作量及资源回落", true, L"Windows Release 消费者"},
    {SemaphoreTestIpcPerformance, L"命名通知往返性能", L"独立进程完成规定往返次数且两端无余量", true, L"Windows Release 消费者"},
    {SemaphoreTestEventAddressLifetime, L"事件地址借用生命期", L"暂停提示期间禁止复用，完成后不积存旧事件", false, L"原生白盒且支持地址等待"},
    {SemaphoreTestRetirementBudget, L"退役回收总预算", L"大批记录每轮至多回收64条且最终完整回落", false, L"原生白盒"},
    {SemaphoreTestRetirementBorrow, L"退役栈借用保护", L"暂停读者及并发重新入栈不丢记录、不提前复用", false, L"原生白盒"},
    {SemaphoreTestNameOwner, L"撤名所有权与新旧代隔离", L"打开者不能撤名，旧引用不影响同名新对象", false, L"POSIX 显式撤名或名称替身"},
    {SemaphoreTestPoolPerformance, L"事件记录完整循环性能", L"固定容量不增长，登记通知回收计数守恒", true, L"Windows Release 静态 PoolPerformance 专项"},
    {SemaphoreTestMarkedFinish, L"退出标记与帮助摘除", L"暂停时旧记录不可复用，前驱退出后重扫，静止后全部归还", false, L"原生白盒"},
    {SemaphoreTestMobileFileType, L"移动映射错误文件类型", L"FIFO打开及时失败且不删除外部文件", false, L"移动共享计数目录"},
    {SemaphoreTestEventFairness, L"事件等待进展", L"后登记者不能反复越过较早等待者", false, L"原生白盒"},
    {SemaphoreTestCountHandoff, L"计数直接交付", L"暂停接收者保有已交付许可且后续消费者可继续", false, L"原生白盒"},
    {SemaphoreTestFairnessStress, L"持续竞争逐线程进展", L"记录每线程完成量和最长无进展时间且许可守恒", true, L"原生公开接口"},
    {SemaphoreTestLargeCount, L"大计数表示与资源边界", L"64位计数完整且失败不提交", false, L"原生白盒"},
    {SemaphoreTestFairnessBoundary, L"公平等待取消及策略异常", L"超时竞争无丢失、策略和容量错误可见、记录回落", false, L"原生白盒"},
    {SemaphoreTestWasmAdmission, L"Wasm内部登记及计数表示", L"Wasm32/64等待顺序与大计数切换正确", false, L"Wasm 内部用例"},
    {SemaphoreTestRetryOptions, L"重试开关及容量退避", L"并发许可守恒，可设上限的后端核对满载，白盒验证4096次退避阈值", true, L"原生，命名满载需可设上限"},
    {SemaphoreTestConfiguration, L"实例构造前配置", L"默认、配置应用、维护预算、越界预检及实例隔离", false, L"原生，实际片段需白盒"},
    {SemaphoreTestLongSlice, L"本地长等待片段", L"配置超长片段，计数与事件均按总预算超时", false, L"原生本地阻塞"},
    {SemaphoreTestEmptyProbe, L"零预算组合探测", L"源发布一次，空目标超时且不创建池", false, L"原生公开接口"},
    {SemaphoreTestSendDeadline, L"组合发送竞争总期限", L"发送竞争耗尽预算后不发布也不消费", false, L"原生白盒"}};

/** 将中文元数据转换为UTF8，不依赖进程区域设置
@param [in] source 宽字符文本
@return UTF8文本
*/
static std::string Utf8(const wchar_t* source)
{
    std::string output;
    for (size_t i = 0; source[i] != 0; ++i)
    {
        const uint32_t value = static_cast<uint32_t>(source[i]);
        if (value < 0x80)
        {
            output += static_cast<char>(value);
        }
        else if (value < 0x800)
        {
            output += static_cast<char>(0xc0 | (value >> 6));
            output += static_cast<char>(0x80 | (value & 63));
        }
        else
        {
            output += static_cast<char>(0xe0 | (value >> 12));
            output += static_cast<char>(0x80 | ((value >> 6) & 63));
            output += static_cast<char>(0x80 | (value & 63));
        }
    }
    return output;
}

/** 选择专用入口，其余编号由 SemaphoreTests 的功能分组提供实现
@param [in] id 稳定编号
@return 该编号对应的执行入口
*/
static SemaphoreTestEntry EntryFor(int32_t id)
{
    switch (id)
    {
    case SemaphoreTestHarness:
    {
        return SemaphoreTestEntry::Harness;
    }
    case SemaphoreTestQueue:
    {
        return SemaphoreTestEntry::Queue;
    }
    case SemaphoreTestPolicy:
    {
        return SemaphoreTestEntry::Policy;
    }
    case SemaphoreTestWasmMain:
    case SemaphoreTestWasmWorker:
    case SemaphoreTestWasmCombined:
    case SemaphoreTestWasmAdmission:
    {
        return SemaphoreTestEntry::Wasm;
    }
    case SemaphoreTestNativeIpc:
    case SemaphoreTestNativeCombined:
    {
        return SemaphoreTestEntry::Control;
    }
    case SemaphoreTestBenchmarkSmoke:
    {
        return SemaphoreTestEntry::Smoke;
    }
    case SemaphoreTestPerformance:
    case SemaphoreTestHandoffPerformance:
    case SemaphoreTestAlignment:
    case SemaphoreTestEventPerformance:
    case SemaphoreTestCountPerformance:
    case SemaphoreTestIpcPerformance:
    case SemaphoreTestPoolPerformance:
    {
        return SemaphoreTestEntry::Performance;
    }
    default:
    {
        return SemaphoreTestEntry::Functional;
    }
    }
}

/** 检查元数据含有中文且可以按本文件的 BMP 编码规则写成单行
@param [in] value 待校验的宽字符文本
@return 是否含汉字且没有控制字符、代理码或替换字符
*/
static bool ChineseMetadata(const wchar_t* value)
{
    bool found = false;
    for (size_t i = 0; value != nullptr && value[i] != 0; ++i)
    {
        const uint32_t code = static_cast<uint32_t>(value[i]);
        if (code < 32 || (code >= 127 && code <= 159) || (code >= 0xd800 && code <= 0xdfff) ||
            code == 0x2028 || code == 0x2029 || code >= 0xfffd)
        {
            return false;
        }
        found = found || (code >= 0x4e00 && code <= 0x9fff);
    }
    return found;
}

/** 计算原生批次计划轮数，独立申请统计不参与五进程计时
@param [in] id 稳定编号
@return 完整执行时的进程轮数
*/
static int32_t PlannedRounds(int32_t id)
{
#ifdef SEMAPHORE_PERF_ALLOCATION
    (void)id;
    return 1;
#else
    return id == 55 || id == 66 || id == 72 || id == 73 ||
        id == 74 || id == 79 || id == 57 || id == 58 ? 5 : 1;
#endif
}

/** 列表和批次启动前复用目录，显示适用条件与保护上限，不把时限当成实测耗时
@param [in] item 已通过启动检查的用例
*/
static void PreviewCase(const SemaphoreTestCase& item)
{
    std::printf("PLAN id=%d %s type=%s rounds=%d timeout_ms=%d requires=%s expected=%s\n",
        item.m_id, Utf8(item.m_name).c_str(), item.m_stress ? "stress" : "instant", PlannedRounds(item.m_id),
        item.m_stress ? 180000 : 90000, Utf8(item.m_requirement).c_str(), Utf8(item.m_expected).c_str());
}

/** 查找稳定用例，拒绝未知编号
@param [in] id 稳定编号
@return 元数据或空
*/
static const SemaphoreTestCase* FindCase(int32_t id)
{
    // 入口已核对元数据连续性，表中第一个位置对应最小编号。
    return id < SemaphoreTestCount || id > SemaphoreTestSendDeadline ? nullptr : &kCases[id - SemaphoreTestCount];
}

/** 生成十进制参数
@param [in] value 用例编号、故障夹具编号或退出码，可为负数
@return 十进制文本
*/
static std::string Number(int32_t value)
{
    char buffer[32];
    std::sprintf(buffer, "%d", value);
    return buffer;
}

/** 转义CSV文本字段，保留逗号和引号
@param [in] value 一个完整字段
@return 带引号且内部引号成对的CSV字段
*/
static std::string CsvField(const std::string& value)
{
    std::string field(1, '"');
    for (size_t i = 0; i < value.size(); ++i)
    {
        if (value[i] == '"')
        {
            field += '"';
        }
        field += value[i];
    }
    field += '"';
    return field;
}

/** 创建新报告，已有报告拒绝覆盖，读写异常向主入口传播
@param [in,out] file 报告流
@param [in] path 本批文件名
*/
static void OpenReport(std::ofstream& file, const std::string& path)
{
    if (!SemaphoreTestProcess::reserveReport(path))
    {
        throw std::runtime_error("Cannot exclusively create report; use a new writable output directory");
    }
    file.exceptions(std::ios::failbit | std::ios::badbit);
    file.open(path.c_str(), std::ios::binary);
}

bool SemaphoreTest::select(const std::string& text, std::vector<int32_t>& selected)
{
    bool requested[SemaphoreTestSendDeadline - SemaphoreTestCount + 1] = {};
    const char* cursor = text.c_str();
    while (*cursor != 0)
    {
        unsigned first = 0;
        if (!PlatformTest::caseNumber(cursor, SemaphoreTestSendDeadline, first))
        {
            return false;
        }
        unsigned last = first;
        if (*cursor == '-')
        {
            ++cursor;
            if (!PlatformTest::caseNumber(cursor, SemaphoreTestSendDeadline, last) || last < first)
            {
                return false;
            }
        }
        if (first < SemaphoreTestCount || last > SemaphoreTestSendDeadline)
        {
            return false;
        }
        for (unsigned value = first; value <= last; ++value)
        {
            requested[value - SemaphoreTestCount] = true;
        }
        if (*cursor != 0 && (*cursor++ != ',' || *cursor == 0))
        {
            return false;
        }
    }
    if (text.empty() || cursor != text.c_str() + text.size())
    {
        return false;
    }
    std::vector<int32_t> result;
    for (int32_t id = SemaphoreTestCount; id <= SemaphoreTestSendDeadline; ++id)
    {
        if (requested[id - SemaphoreTestCount])
        {
            result.push_back(id);
        }
    }
    selected.swap(result);
    return true;
}

#if defined(SEMAPHORE_SHARED_COUNTER) && !defined(_WIN32)
/** 仅命名测试入口使用宿主准备的共享目录
@return 宿主配置合法且本进程接受该目录时返回真
*/
static bool SetTestProcessDirectory()
{
    const char* directory = std::getenv("SEMAPHORE_TEST_DIRECTORY");
    return directory != nullptr && Semaphore::setProcessDirectory(directory);
}
#endif

int32_t SemaphoreTest::execute(int32_t id, bool combined)
{
#if defined(SEMAPHORE_SHARED_COUNTER) && !defined(_WIN32)
    // 纯本地用例和列表不依赖共享目录。只有创建、打开或检查命名资源才要求宿主给出目录。
    if (id == 40 || id == 53 || id == 59 || id == 78 || id == 81 || id == 88
#ifndef SEMAPHORE_TEST_EXTERNAL_LAUNCH
        || id == 41 || id == 60
#endif
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        || id == 61 || id == 89
#endif
        )
    {
        if (id == 53)
        {
            // 用例独占进程。先验证漏配目录不会封死配置，再由下面的正常流程设置目录并建连。
            Semaphore missing;
            const SemaphoreResult result = missing.openProcessResult("MissingDirectory");
            if (result.status != SEMAPHORE_SYSTEM_ERROR || result.committed || result.nativeError != EINVAL ||
                Semaphore::setProcessDirectory(""))
            {
                return 1;
            }
        }
        if (!SetTestProcessDirectory())
        {
            std::fprintf(stderr, "Set SEMAPHORE_TEST_DIRECTORY to an owned existing absolute directory\n");
            return 2;
        }
    }
#endif
#ifdef SEMAPHORE_TEST_NATIVE_CONTROL
    if (id != 57 && id != 58)
    {
        return 77;
    }
#elif defined(SEMAPHORE_PERF_ALLOCATION)
    if (id != 55)
    {
        return 77;
    }
#endif
    const SemaphoreTestEntry entry = EntryFor(id);
    if (entry == SemaphoreTestEntry::Harness)
    {
#ifdef _WIN32
        // 一个过早的接收不能被同轮其他七人的正常时刻遮蔽。
        std::vector<double> observations(8, 105);
        observations[3] = 100;
        if (SemaphorePerformance::eventDelay(observations, 100) != 5)
        {
            return 1;
        }
        const double infinity = std::numeric_limits<double>::infinity();
        const double missing = std::numeric_limits<double>::quiet_NaN();
        const double invalidTimes[] = {99, infinity, -infinity, missing};
        for (size_t i = 0; i < sizeof(invalidTimes) / sizeof(invalidTimes[0]); ++i)
        {
            observations[3] = invalidTimes[i];
            if (!(SemaphorePerformance::eventDelay(observations, 100) < 0))
            {
                return 1;
            }
        }
        observations[3] = 100;
        if (!(SemaphorePerformance::eventDelay(observations, -infinity) < 0) ||
            !(SemaphorePerformance::eventDelay(observations, missing) < 0) ||
            !(SemaphorePerformance::eventDelay(std::vector<double>(), 100) < 0))
        {
            return 1;
        }
#endif
        char executable[] = "SemaphoreTest";
        char* broken[] = {executable, nullptr};
        char cases[] = "--cases";
        char number[] = "25";
        char output[] = "--output";
        char path[] = "bad\npath";
        char* multiline[] = {executable, cases, number, output, path};
        char combinedOption[] = "--combined";
        char* absentDirectory[] = {executable, cases, number, output, combinedOption};
        if (ChineseMetadata(nullptr) || ChineseMetadata(L"") || ChineseMetadata(L"abc") ||
            ChineseMetadata(L"中文\n") || !ChineseMetadata(L"接口 25") ||
            SemaphoreTests::handler(24) != nullptr || SemaphoreTests::handler(93) != nullptr ||
            run(0, nullptr) != 2 || run(2, broken) != 2 || run(5, multiline) != 2 || run(5, absentDirectory) != 2)
        {
            return 1;
        }
        std::vector<int32_t> selected;
        const char* invalid[] = {"", ",", "25,", "25x", "26-25", "0", "24", "999", "999999999999999", "25--26", "025", "25-026"};
        for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i)
        {
            if (select(invalid[i], selected))
            {
                return 1;
            }
        }
        bool nulRejected = false;
        try
        {
            const std::vector<std::string> arguments(1, std::string("x\0y", 3));
            SemaphoreTestProcess::run(SemaphoreTestProcess::executable(), arguments, "", 1);
        }
        catch (const std::invalid_argument&)
        {
            nulRejected = true;
        }
        const int32_t expected[] = {25, 28, 30, 31, 32, 33};
        if (!select("33,25,28,30-33,25", selected) || selected.size() != sizeof(expected) / sizeof(expected[0]) ||
            !std::equal(selected.begin(), selected.end(), expected) ||
            !nulRejected || !checkSamples())
        {
            return 1;
        }
#ifdef SEMAPHORE_TEST_EXTERNAL_LAUNCH
        std::printf("PARTIAL parser checks passed, subprocess fixtures require desktop batch execution\n");
        return 77;
#else
        std::printf("SCOPE id=68 in-process only, full result requires batch cases.csv and harness-checks.log\n");
        return 0;
#endif
    }
#ifdef _WIN32
#if defined(SEMAPHORE_TEST_INSTRUMENTATION) || defined(_DEBUG)
    // 计时只接受未插桩的发布版，对齐和漏通知反例仍独立执行。
    if (id == 55 || id == 57 || id == 58 || id == 66 || id == 69 || (id >= 72 && id <= 74) || id == 79)
    {
        return 77;
    }
#endif
    if (entry == SemaphoreTestEntry::Control)
    {
#ifdef SEMAPHORE_TEST_NATIVE_CONTROL
        return SemaphorePerformance::run(id, id == SemaphoreTestNativeCombined);
#else
        return 77;
#endif
    }
    if (entry == SemaphoreTestEntry::Performance)
    {
        return SemaphorePerformance::run(id, combined);
    }
    if (entry == SemaphoreTestEntry::Smoke)
    {
        return SemaphoreBench();
    }
#endif
    if (entry == SemaphoreTestEntry::Queue)
    {
#ifdef SEMAPHORE_TEST_QUEUE
        return SemaphoreQueueTests();
#else
        return 77;
#endif
    }
    if (entry == SemaphoreTestEntry::Policy)
    {
        return SemaphorePolicyTests();
    }
    // Wasm 及未编入本平台的专用入口明确报告未执行。
    return entry == SemaphoreTestEntry::Functional && SemaphoreTests::runCase(id) ? 0 : 77;
}

/** 解析本程序输出的非负十进制，拒绝多余前导零、残缺小数、指数和溢出
@param [in] first 数字起点，所在字符串须以零结束
@param [out] end 成功时指向首个分隔符
@return 有限非负值，非法数字抛出异常交给外层拒绝本轮
*/
static double ReadDecimal(const char* first, const char*& end)
{
    const size_t whole = std::strspn(first, "0123456789");
    end = first + whole;
    if (whole == 0 || (whole > 1 && *first == '0'))
    {
        throw std::runtime_error("Invalid decimal");
    }
    if (*end == '.')
    {
        ++end;
        const size_t fraction = std::strspn(end, "0123456789");
        if (fraction == 0)
        {
            throw std::runtime_error("Invalid decimal");
        }
        end += fraction;
        // 时延原始样本固定三位小数。至多15位有效数字，缩放后的整数小于2^53。
        if (fraction == 3 && whole <= 12)
        {
            uint64_t scaled = 0;
            for (const char* digit = first; digit != end; ++digit)
            {
                if (*digit != '.')
                {
                    scaled = scaled * 10 + (*digit - '0');
                }
            }
            return static_cast<double>(scaled) / 1000.0;
        }
    }
    // 独立读取，不受移动端宿主小数点设置影响，也不修改全局区域设置
    std::istringstream number(std::string(first, end));
    number.imbue(std::locale::classic());
    double value = 0;
    if (!(number >> value) || !number.eof() || !std::isfinite(value) ||
        (value == 0 && std::strspn(first, "0.") < static_cast<size_t>(end - first)))
    {
        throw std::runtime_error("Invalid decimal");
    }
    return value;
}

/** 读取原始样本行，验证数值及分隔符，拒绝无穷、NaN和截断数据
@param [in] line 有序原始样本行
@param [in] name 指标名称
@param [out] values 原始样本
@return 本行是否匹配指标，匹配但格式错误时抛异常
*/
static bool ReadSamples(const std::string& line, const char* name, std::vector<double>& values)
{
    const std::string prefix = std::string("SAMPLES ") + name + " [";
    if (line.compare(0, prefix.size(), prefix) != 0)
    {
        return false;
    }
    if (!values.empty())
    {
        throw std::runtime_error("Duplicate sample series");
    }
    const char* cursor = line.c_str() + prefix.size();
    for (;;)
    {
        const char* next = nullptr;
        const double value = ReadDecimal(cursor, next);
        // 生成端统一输出三位小数。限制整数部分，保证乘一千后的数值能用 double 精确表示。
        if (next - cursor < 5 || next - cursor > 16 || next[-4] != '.')
        {
            throw std::runtime_error("Invalid fixed-point sample");
        }
        values.push_back(value);
        if (*next == ']' && next + 1 == line.data() + line.size())
        {
            return true;
        }
        if (*next != ',')
        {
            throw std::runtime_error("Truncated sample series");
        }
        cursor = next + 1;
    }
}

/** 读取已按顺序核对字段名的数值，要求恰好读至本字段末尾
@param [in] line 本程序生成的单行指标
@param [in] offset 字段值的首字符位置
@param [in] delimiter 字段后逗号或右花括号的位置
@return 有限非负数，字段为空、截断或有多余字符时抛出异常
*/
static double ReadMetricNumber(const std::string& line, size_t offset, size_t delimiter)
{
    if (offset >= delimiter || delimiter >= line.size() || (line[delimiter] != ',' && line[delimiter] != '}'))
    {
        throw std::runtime_error("Invalid metric field bounds");
    }
    const char* end = nullptr;
    const double value = ReadDecimal(line.c_str() + offset, end);
    if (end != line.c_str() + delimiter)
    {
        throw std::runtime_error("Invalid metric field");
    }
    return value;
}

/** 严格匹配生成端的小数位数，拒绝超出有效精度的伪造样本
@param [in] value 单个字段的完整文本
@param [in] digits 期望的小数位数，百分比为六位，其余为三位
@return 是否为非负、最多十五位数字的定点小数
*/
static bool FixedPoint(const std::string& value, size_t digits = 3)
{
    const size_t dot = value.find('.');
    return dot != std::string::npos && dot > 0 && value.size() <= 16 && value.size() - dot == digits + 1 &&
        value.find_first_not_of("0123456789") == dot &&
        value.find_first_not_of("0123456789", dot + 1) == std::string::npos;
}

/** 按样本数和耗时反推吞吐量，允许报告中三位小数的取整误差
@param [in] permits 实际许可数量
@param [in] rate 每秒许可数
@param [in] elapsed 批次耗时，单位毫秒
@return 三项均为正值且反算出的许可数吻合时返回真
*/
static bool RateMatches(uint32_t permits, double rate, double elapsed)
{
    const double half = 0.0005;
    const double total = 1000.0 * permits;
    return permits > 0 && elapsed >= 0.001 && rate >= 0.001 &&
        (rate - half) * (elapsed - half) <= total && (rate + half) * (elapsed + half) >= total;
}

/** 说明测试进程的构建条件，不能用文件名推断是否插桩
@return 与本次编译选项对应的固定说明
*/
static const char* TestConfiguration()
{
    // 测试配置由本编译单元的构建宏确定。
    static const char s_configuration[] =
#if defined(SEMAPHORE_TEST_CONFIG)
        SEMAPHORE_TEST_CONFIG
#elif defined(_DEBUG)
        "Debug"
#elif defined(NDEBUG)
        "Release"
#else
        "default"
#endif
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
        " unit"
#else
        " consumer"
#endif
#ifdef SEMAPHORE_TEST_LEGACY_WAKE
        " legacy"
#elif defined(SEMAPHORE_TEST_POSIX_NAME)
        " posixname"
#elif defined(SEMAPHORE_SHARED_COUNTER)
        " shared-counter"
#else
        " native"
#endif
#ifdef SEMAPHORE_TEST_NATIVE_CONTROL
        " system-control"
#ifdef SEMAPHORE_TEST_NATIVE_NT
        " nt"
#endif
#elif defined(SEMAPHORE_PERF_ALLOCATION)
        " allocation"
#endif
#ifdef SEMAPHORE_TEST_POOL_PERFORMANCE
        " pool-performance"
#endif
#ifdef SEMAPHORE_TEST_QUEUE
        " queue"
#endif
        ;
    return s_configuration;
}

/** 给跳过项保留适用条件，供单项日志及批次报告共同使用
@param [in] id 已确认不适用的用例编号
@return 对应环境或用例要求
*/
static const char* NotRunReason(int32_t id)
{
#if defined(SEMAPHORE_TEST_NATIVE_CONTROL) || defined(SEMAPHORE_PERF_ALLOCATION)
    (void)id;
#if defined(_DEBUG)
    return "requires Release consumer";
#elif defined(SEMAPHORE_TEST_NATIVE_CONTROL)
    return "system control only runs 57 and 58";
#else
    return "allocation only runs 55";
#endif
#else
    if (id == 48 || id == 49 || id == 67 || id == 87)
    {
        return "requires Wasm module";
    }
    if (id == 47)
    {
        return "requires queue fixture";
    }
    if (id == 55 || id == 57 || id == 58 || id == 66 || id == 69 || (id >= 72 && id <= 74) || id == 79)
    {
#if !defined(_WIN32)
        return "requires Windows performance host";
#elif defined(SEMAPHORE_TEST_INSTRUMENTATION) || defined(_DEBUG)
        return "requires non-instrumented Release consumer";
#else
        return id == 79 ? "requires pool performance fixture" : "requires native control fixture";
#endif
    }
    if (id == 75)
    {
        return "requires instrumented address wait backend";
    }
    if (id == 78)
    {
        return "requires POSIX name ownership semantics";
    }
    if (id == 41 || id == 60)
    {
#ifdef SEMAPHORE_TEST_POSIX_NAME
        return "in-process name fixture cannot share IPC across processes";
#else
        return "requires automatic IPC peer launch or external session";
#endif
    }
    if (id == 46)
    {
        return "requires Windows native named objects without the portable or POSIX fixture";
    }
    if (id == 54)
    {
        return "requires instrumented Windows portable mapping fixture";
    }
    if (id == 68)
    {
        return "requires desktop subprocess fixtures for full harness validation";
    }
    if (id == 71)
    {
        return "requires Windows stack layout checks";
    }
    if (id == 81)
    {
        return "requires a non-Windows mobile shared counter and writable shared directory";
    }
    // 其余可选路径仅在测试生成的原生白盒副本里提供。
    return "requires native SemaphoreTest instrumentation";
#endif
}

/** 单项和批次按相同格式核对实际跳过的编号、构建和适用条件
@param [in] id 未运行项编号
@return 完整的跳过说明行
*/
static std::string NotRunDetail(int32_t id)
{
    return "NOT_RUN_DETAIL id=" + Number(id) + " build=" + TestConfiguration() + " reason=" + NotRunReason(id);
}

/** 二进制读取日志，显式处理换行，防止 Windows 文本模式在控制字符 0x1A 提前结束
@param [in,out] input 子进程证据流
@param [out] line 去除换行符的原始内容
@return 读取一行时为真，缺行尾换行、内嵌文件结束控制字符或孤立回车会设置流错误
*/
static bool ReadEvidenceLine(std::istream& input, std::string& line)
{
    if (!std::getline(input, line))
    {
        return false;
    }
    if (input.eof())
    {
        input.setstate(std::ios::badbit);
        return false;
    }
    if (!line.empty() && line.back() == '\r')
    {
        line.pop_back();
    }
    if (line.find_first_of("\x1a\r") != std::string::npos)
    {
        input.setstate(std::ios::badbit);
        return false;
    }
    return true;
}

/** 成功或跳过的子进程及性能日志不能混有失败诊断
@param [in] line 日志原行
@param [in] start 首个非空白字符的位置
@return 保留标记被截断、测试失败、样本无效或工作线程报错时为真
*/
static bool FailureDiagnostic(const std::string& line, size_t start)
{
    // 保留词在行尾或首个空白前被截断时，也不能当作一般诊断放行。
    const size_t stop = line.find_first_of(" \t\r\v\f", start);
    const size_t size = (stop == std::string::npos ? line.size() : stop) - start;
    const char* tokens[] = {"PASS", "FAIL", "NOT_RUN", "INVALID", "WORKER:", "PEER:", "IDENTITY_BEGIN", "IDENTITY_END",
        "SAMPLES", "METRIC", "ENV", "SMOKE", "[BENCH]", "RESOURCE_CHECK"};
    for (size_t i = 0; i < sizeof(tokens) / sizeof(tokens[0]); ++i)
    {
        if (size != 0 && size < std::strlen(tokens[i]) && line.compare(start, size, tokens[i], size) == 0)
        {
            return true;
        }
    }
    // 与 PASS 同前缀的普通单词（如 PASSIVE）不是结果。带 id= 的畸形行仍须拒绝。
    if (line.compare(start, 4, "PASS") == 0)
    {
        if (size == 4 || !std::isalpha(static_cast<unsigned char>(line[start + 4])) || line.find('=', start + 4) < stop)
        {
            return true;
        }
        for (size_t field = line.find_first_not_of(" \t\r\v\f", stop); field != std::string::npos;
            field = line.find_first_not_of(" \t\r\v\f", line.find_first_of(" \t\r\v\f", field)))
        {
            if (line.compare(field, 3, "id=") == 0 || line.compare(field, 5, "exit=") == 0)
            {
                return true;
            }
        }
        return false;
    }
    return line.compare(start, 4, "FAIL") == 0 || line.compare(start, 7, "INVALID") == 0 ||
        line.compare(start, 7, "WORKER:") == 0 || line.compare(start, 5, "PEER:") == 0;
}

/** 校验子进程确实执行了指定用例，并在同一份库上完整结束。
@param [in] input 子进程独占日志或内存夹具
@param [in] id 请求用例编号
@param [in] code 进程退出码，0通过，77未运行
@param [in] identity 期望的库摘要及路径
@return 首行、结束标记和末行身份均匹配返回true
*/
static bool CompletedCase(std::istream& input, int32_t id, int32_t code, const std::string& identity)
{
    const std::string begin = "IDENTITY_BEGIN " + identity;
    const std::string end = "IDENTITY_END " + identity;
    std::string line;
    if ((code != 0 && code != 77) || !ReadEvidenceLine(input, line) || line != begin)
    {
        return false;
    }
    const std::string result = (code == 0 ? "PASS id=" : "NOT_RUN id=") + Number(id) + " exit=" + Number(code);
    // POSIX 独立对端继承父进程日志，Windows 独立对端通过命令行摘要核验。
#ifdef _WIN32
    const bool expectPeer = false;
#else
    const bool expectPeer = (id == 41 || id == 60) && code == 0;
#endif
    bool peerStarted = false, peerEnded = false, detail = false;
    while (ReadEvidenceLine(input, line))
    {
        if (line == result)
        {
            return peerStarted == expectPeer && peerEnded == expectPeer && detail == (code == 77) &&
                ReadEvidenceLine(input, line) && line == end &&
                !ReadEvidenceLine(input, line) && input.eof() && !input.bad();
        }
        if (line.compare(0, 14, "NOT_RUN_DETAIL") == 0)
        {
            if (code != 77 || detail || line != NotRunDetail(id))
            {
                return false;
            }
            detail = true;
        }
        else if (line == begin && !peerStarted && expectPeer)
        {
            peerStarted = true;
        }
        else if (line == end && peerStarted && !peerEnded)
        {
            peerEnded = true;
        }
        else
        {
            // 所有辅助输出使用独立前缀。残缺、重复或矛盾的状态行都不应被当作一般日志。
            const size_t start = line.find_first_not_of(" \t\r\v\f");
            if (line.find('\0') != std::string::npos || (start != std::string::npos &&
                (FailureDiagnostic(line, start) ||
                 line.compare(start, 7, "NOT_RUN") == 0 || line.compare(start, 9, "IDENTITY_") == 0)))
            {
                return false;
            }
        }
    }
    return false;
}

bool SemaphoreTest::checkSamples()
{
    // 真实超时另由子进程覆盖，这里固定观察时刻，覆盖恰好到期和父进程长时间停调。
    if (SemaphoreTestProcess::pollDelay(true, 0.125) != 0 || SemaphoreTestProcess::pollDelay(true, 0) >= 0 ||
        SemaphoreTestProcess::pollDelay(true, -5000) >= 0 || SemaphoreTestProcess::pollDelay(false, -1) >= 0 ||
        SemaphoreTestProcess::pollDelay(false, 0.125) != 125000 || SemaphoreTestProcess::pollDelay(false, 50) != 10000000)
    {
        return false;
    }
    if (!FixedPoint("400.000") || !FixedPoint("0.000001", 6) || FixedPoint("0.0000010", 6) ||
        FixedPoint("0.0001") || FixedPoint("7.01") || FixedPoint("1.2e3") ||
        RateMatches(4000000, 1e15, 0.0001) ||
        !RateMatches(4000000, 10000000, 400) || RateMatches(4000000, 10000000, 401) ||
        !RateMatches(4000000, 10000012, 400) || RateMatches(4000000, 10000020, 400) ||
        !RateMatches(4000000, 9999988, 400) || RateMatches(4000000, 9999980, 400) ||
        RateMatches(4000000, 0, 400) || RateMatches(4000000, 10000000, 0))
    {
        return false;
    }
    if (CsvField("a,\"b\"\nc") != "\"a,\"\"b\"\"\nc\"")
    {
        return false;
    }
    const char* fragments[] = {"PAS", "PASS:", "PASSid=68", "FAILED id=68",
        "PASSIVE mode id=68 exit=1", "PASSIVE mode\texit=1", "FAI", "NOT_RU", "IDENTITY", " IDENTITY_B", "PAS id=68", "INVA",
        "METRI", "SAMPLE invalid", "EN", "[BENC", "SMOK", "RESOURCE_C", "detail\rFAIL id=68", "aux\rNOT_RUN id=68"};
    for (size_t i = 0; i < sizeof(fragments) / sizeof(fragments[0]); ++i)
    {
        std::istringstream fragment(std::string("IDENTITY_BEGIN unit\n") + fragments[i] + "\nPASS id=68 exit=0\nIDENTITY_END unit\n");
        if (CompletedCase(fragment, 68, 0, "unit"))
        {
            return false;
        }
    }
    const std::string complete = "IDENTITY_BEGIN unit\nPASS id=68 exit=0\nIDENTITY_END unit\n";
    std::istringstream ordinary("IDENTITY_BEGIN unit\nPASSIVE mode\nPASS id=68 exit=0\nIDENTITY_END unit\n");
    if (!CompletedCase(ordinary, 68, 0, "unit"))
    {
        return false;
    }
    std::istringstream valid(complete), wrongId(complete), wrongIdentity(complete), wrongExit(complete);
    std::istringstream missingNewline("IDENTITY_BEGIN unit\nPASS id=68 exit=0\nIDENTITY_END unit");
    std::istringstream truncated("IDENTITY_BEGIN unit\nPASS id=68 exit=0\n");
    const std::string detail = NotRunDetail(68) + "\n";
    const std::string tail = "NOT_RUN id=68 exit=77\nIDENTITY_END unit\n";
    std::istringstream skipped("IDENTITY_BEGIN unit\n" + detail + tail);
    std::istringstream missing("IDENTITY_BEGIN unit\n" + tail);
    std::istringstream extra("IDENTITY_BEGIN unit\n" + detail + detail + tail);
    std::istringstream conflict("IDENTITY_BEGIN unit\n" + NotRunDetail(67) + "\n" + tail);
    std::istringstream duplicate("IDENTITY_BEGIN unit\nPASS id=68 exit=0\nPASS id=68 exit=0\nIDENTITY_END unit\n");
    std::istringstream partial("IDENTITY_BEGIN unit\nNOT_RUN id=68\nPASS id=68 exit=0\nIDENTITY_END unit\n");
    std::istringstream vertical("IDENTITY_BEGIN unit\n\vFAIL id=68 exit=1\nPASS id=68 exit=0\nIDENTITY_END unit\n");
    std::istringstream formFeed("IDENTITY_BEGIN unit\n\fNOT_RUN id=68 exit=77\nPASS id=68 exit=0\nIDENTITY_END unit\n");
    std::istringstream invalidSample("IDENTITY_BEGIN unit\nINVALID id=68\nPASS id=68 exit=0\nIDENTITY_END unit\n");
    std::istringstream workerError("IDENTITY_BEGIN unit\n  WORKER: failure\nPASS id=68 exit=0\nIDENTITY_END unit\n");
    std::istringstream contradicted("IDENTITY_BEGIN unit\nFAIL id=68 exit=1\nPASS id=68 exit=0\nIDENTITY_END unit\n");
    std::istringstream peer("IDENTITY_BEGIN unit\nIDENTITY_BEGIN unit\nIDENTITY_END unit\nPASS id=41 exit=0\nIDENTITY_END unit\n");
    std::istringstream unpaired("IDENTITY_BEGIN unit\nIDENTITY_BEGIN unit\nPASS id=41 exit=0\nIDENTITY_END unit\n");
    std::istringstream solo("IDENTITY_BEGIN unit\nPASS id=41 exit=0\nIDENTITY_END unit\n");
#ifdef _WIN32
    const bool peerValid = !CompletedCase(peer, 41, 0, "unit") && CompletedCase(solo, 41, 0, "unit");
#else
    const bool peerValid = CompletedCase(peer, 41, 0, "unit") && !CompletedCase(solo, 41, 0, "unit");
#endif
    if (!peerValid || CompletedCase(unpaired, 41, 0, "unit") || CompletedCase(missingNewline, 68, 0, "unit") ||
        CompletedCase(invalidSample, 68, 0, "unit") || CompletedCase(workerError, 68, 0, "unit") ||
        CompletedCase(vertical, 68, 0, "unit") || CompletedCase(formFeed, 68, 0, "unit") ||
        CompletedCase(partial, 68, 0, "unit") || CompletedCase(duplicate, 68, 0, "unit") || CompletedCase(contradicted, 68, 0, "unit") ||
        !CompletedCase(valid, 68, 0, "unit") || CompletedCase(wrongId, 67, 0, "unit") ||
        CompletedCase(wrongIdentity, 68, 0, "other") || CompletedCase(wrongExit, 68, 77, "unit") ||
        CompletedCase(missing, 68, 77, "unit") || CompletedCase(extra, 68, 77, "unit") ||
        CompletedCase(conflict, 68, 77, "unit") || CompletedCase(truncated, 68, 0, "unit") || !CompletedCase(skipped, 68, 77, "unit"))
    {
        return false;
    }
    std::vector<double> values;
    if (!ReadSamples("SAMPLES probe [3.000,1.000,2.000,4.000]", "probe", values) || values.size() != 4 ||
        values[0] != 3 || values[1] != 1 || values[2] != 2 || values[3] != 4)
    {
        return false;
    }
    const std::string invalid[] = {std::string("SAMPLES probe [1.000]\0x", 23), "SAMPLES probe []", "SAMPLES probe [NaN]", "SAMPLES probe [1.000,]", "SAMPLES probe [1.000",
        "SAMPLES probe [-1]", "SAMPLES probe [1e999]", "SAMPLES probe [0x7ce]", "SAMPLES probe [ 1.000]",
        "SAMPLES probe [+1.000]", "SAMPLES probe [1e-999]", "SAMPLES probe [01.000]", "SAMPLES probe [.5]", "SAMPLES probe [1.]",
        "SAMPLES probe [1.0000000000000001]", "SAMPLES probe [1.00]", "SAMPLES probe [1000000000000.000]"};
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i)
    {
        values.clear();
        bool rejected = false;
        try
        {
            ReadSamples(invalid[i], "probe", values);
        }
        catch (const std::runtime_error&)
        {
            rejected = true;
        }
        if (!rejected)
        {
            return false;
        }
    }
    const std::string probe = "{\"value\":12.5}";
    const size_t offset = std::strlen("{\"value\":");
    if (ReadMetricNumber(probe, offset, probe.size() - 1) != 12.5)
    {
        return false;
    }
    const std::string badFields[] = {std::string("{\"value\":1}\0x", 13), "{}", "{\"value\":NaN}", "{\"value\":-1}", "{\"value\":1e999}",
        "{\"value\":01}", "{\"value\":.5}", "{\"value\":1.}", "{\"value\":1,\"value\":2}", "{\"value\":1", "{\"value\":1x}"};
    for (size_t i = 0; i < sizeof(badFields) / sizeof(badFields[0]); ++i)
    {
        bool rejected = false;
        try
        {
            ReadMetricNumber(badFields[i], offset, badFields[i].size() - 1);
        }
        catch (const std::runtime_error&)
        {
            rejected = true;
        }
        if (!rejected)
        {
            return false;
        }
    }
    return true;
}

/** 核对身份不匹配自检的单项汇总，子项通过但批次必须因身份错误失败
@param [in,out] input 本次自检的汇总流
@return 各统计字段唯一且结论在末行时为真
*/
static bool IdentityFailureReport(std::istream& input)
{
    const char* expected[] = {"unique_ids=1", "configuration_runs=1", "passed=1", "failed=0", "not_run=0",
        "failed_to_start=0", "executed=1", "executed_instant=1", "executed_stress=0",
        "cancellation_supported=0", "cancelled=0", "child_exit_25_1=0", "runner_code_25_1=0"};
    std::map<std::string, std::string> fields;
    std::string line;
    while (ReadEvidenceLine(input, line))
    {
        if (line == "FAIL executable or library identity mismatch")
        {
            for (size_t i = 0; i < sizeof(expected) / sizeof(expected[0]); ++i)
            {
                const std::string field(expected[i]);
                if (fields[field.substr(0, field.find('='))] != field)
                {
                    return false;
                }
            }
            return ReadEvidenceLine(input, line) && line == "batch_errors=1" &&
                ReadEvidenceLine(input, line) && line == "result=FAIL" &&
                !ReadEvidenceLine(input, line) && input.eof() && !input.bad();
        }
        const size_t equals = line.find('=');
        if (equals == 0 || equals == std::string::npos || line.find_first_of(" \t\r\v\f") < equals ||
            line.find('\0') != std::string::npos)
        {
            return false;
        }
        const std::string key = line.substr(0, equals);
        if (key == "batch_errors" || key == "result" || fields.find(key) != fields.end())
        {
            return false;
        }
        fields[key] = line;
    }
    return false;
}

/** 核对模拟回收未确认的批次。子项必须先真实执行成功，之后停止调度并保留完整统计
@param [in] directory 本次反例独占的报告目录
@param [in] image 真实子项必须匹配的执行文件与库身份
@return 进程号、唯一失败原因、明细和未启动状态均符合预期时为真
*/
static bool CleanupFailureReport(const std::string& directory, const std::string& image)
{
    std::ifstream child((directory + "/case-25.log").c_str(), std::ios::binary);
    std::ifstream report((directory + "/summary.txt").c_str(), std::ios::binary);
    std::ifstream cases((directory + "/cases.csv").c_str(), std::ios::binary);
    std::ifstream unexpected((directory + "/case-26.log").c_str(), std::ios::binary);
    if (unexpected || !CompletedCase(child, SemaphoreTestCount, 0, image))
    {
        return false;
    }
    std::map<std::string, std::string> fields;
    std::string line;
    while (ReadEvidenceLine(report, line))
    {
        const size_t equals = line.find('=');
        if (equals == 0 || equals == std::string::npos || fields.count("result") != 0 ||
            !fields.insert(std::make_pair(line.substr(0, equals), line.substr(equals + 1))).second)
        {
            return false;
        }
    }
    const std::string pid = fields["pid_25_1"];
    if (!report.eof() || report.bad() || pid.empty() || pid[0] == '0' || pid.find_first_not_of("0123456789") != std::string::npos ||
        fields["unconfirmed_child"] != pid || fields["unconfirmed_case"] != "25" || fields["child_exit_25_1"] != "0" ||
        fields["runner_code_25_1"] != "0" || fields.count("plan_26_1") || fields.count("pid_26_1") ||
        fields["unique_ids"] != "2" || fields["passed"] != "0" || fields["executed"] != "1" || fields["failed"] != "1" ||
        fields["not_run"] != "1" || fields["failed_to_start"] != "0" || fields["batch_errors"] != "1" || fields["result"] != "FAIL")
    {
        return false;
    }
    return ReadEvidenceLine(cases, line) && line.compare(0, 3, "id,") == 0 &&
        ReadEvidenceLine(cases, line) && line.compare(0, 3, "25,") == 0 && line.find(",FAIL,125,") != std::string::npos &&
        line.find(",unconfirmed_cleanup") != std::string::npos &&
        ReadEvidenceLine(cases, line) && line.compare(0, 3, "26,") == 0 && line.find(",NOT_RUN,77,") != std::string::npos &&
        line.find("prior child cleanup unconfirmed") != std::string::npos &&
        !ReadEvidenceLine(cases, line) && cases.eof() && !cases.bad();
}

/** 以固定摘要验证执行器读文件、跨块填充和字节顺序。
@param [in] output 本次独占报告目录
@return 全部已知消息的文件摘要与预期一致
*/
static bool CheckFileHash(const std::string& output)
{
    const size_t lengths[] = {0, 3, 55, 56, 64, 4096, 4152};
    const char* expected[] = {
        "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
        "9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318",
        "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a",
        "ffe054fe7ae0cb6dc65c3af9b61d5209f439851db43d0ba5997337df154668eb",
        "c93eee2d0db02f10acc7460d9576e122dcf8cd53c4bf8dfcae1b3e74ebcfff5a",
        "4f8834b962ae37bf0d48f0e99f9d60d7de8023caec9348a0468e8745d7cf1168"};
    for (size_t i = 0; i < sizeof(lengths) / sizeof(lengths[0]); ++i)
    {
        const std::string path = output + "/harness-sha-" + Number(static_cast<int32_t>(lengths[i]));
        std::ofstream file;
        OpenReport(file, path);
        file << (lengths[i] == 3 ? "abc" : std::string(lengths[i], 'a'));
        file.close();
        if (SemaphoreTestProcess::reserveReport(path) || SemaphoreTestProcess::hash(path) != expected[i])
        {
            return false;
        }
    }
    return true;
}

/** 根据用例合同推导父进程应收到的模式，独立于子进程输出
@param [in] id 本次测量用例
@param [in] combined 调用者是否请求组合
@return 本项实际应使用组合或预备后端时返回true
*/
static bool ExpectedCombined(int32_t id, bool combined)
{
#ifdef SEMAPHORE_PERF_ALLOCATION
    (void)id;
    (void)combined;
    return false;
#else
    return id == 58 || (combined && (id == 55 || id == 66 || id == 72 || id == 74));
#endif
}

/** 校验性能进程的调度参数。父进程独立启动各轮，正式进程核对父进程观察的 PID，允许系统跨轮复用，其余字段须与同批首轮一致
@param [in] line 当前轮的环境行
@param [in] expected 本项预期的有效组合模式
@param [in] processId 父进程确认的实际进程号，0仅用于故障日志格式检查
@param [in,out] environment 首轮保留去掉进程号的字段，后续只比较
@param [out] affinity 可为空，成功时输出本轮允许的逻辑处理器掩码
@return 记录完整、对象大小及调度条件匹配时为真
*/
static bool CheckBenchmarkEnvironment(const std::string& line, bool expected, std::string& environment,
    uint32_t processId = 0, uint64_t* affinity = nullptr)
{
    uint64_t mask = 0;
    const char* keys[] = {"ENV pid=", " logical_processors=", " sizeof_semaphore=", " affinity=", " priority="};
    size_t offset = 0;
    size_t start = 0;
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i)
    {
        const size_t length = std::strlen(keys[i]);
        if (line.compare(offset, length, keys[i]) != 0)
        {
            return false;
        }
        offset += length;
        size_t end = line.find_first_not_of(i == 3 ? "0123456789abcdef" : "0123456789", offset);
        if (end == std::string::npos)
        {
            end = line.size();
        }
        if (end == offset || (line[offset] == '0' && (i != 1 || end != offset + 1)) ||
            (i == 2 && line.substr(offset, end - offset) != Number(static_cast<int32_t>(sizeof(Semaphore)))))
        {
            return false;
        }
        const size_t digits = end - offset;
        if (i == 3 ? digits > sizeof(uintptr_t) * 2 :
            (digits > 10 || (digits == 10 && line.compare(offset, digits, "4294967295") > 0)))
        {
            return false;
        }
        if (i == 0 && processId != 0 && line.compare(offset, digits, std::to_string(processId)) != 0)
        {
            return false;
        }
        if (i == 3 && affinity != nullptr)
        {
            std::istringstream bits(line.substr(offset, digits));
            if (!(bits >> std::hex >> mask) || !bits.eof() || mask == 0)
            {
                return false;
            }
        }
        offset = end;
        if (i == 0)
        {
            start = end + 1;
        }
    }
    if (line.substr(offset) != (expected ? " combined=1" : " combined=0"))
    {
        return false;
    }
    if (environment.empty())
    {
        environment = line.substr(start);
    }
    if (line.compare(start, std::string::npos, environment) != 0)
    {
        return false;
    }
    if (affinity != nullptr)
    {
        *affinity = mask;
    }
    return true;
}

#ifdef _WIN32
/** 负向性能自检只能产生预设故障，不允许其他失败、样本、矛盾终态或缺失身份尾行
@param [in,out] input 独占的子进程日志
@param [in] identity 期望的加载镜像身份
@param [in] worker 是否注入工作线程异常
@param [in] expected 必须出现且仅出现一次的终态
@return 日志完整且符合预期时为真
*/
static bool ExpectedFailureLog(std::istream& input, const std::string& identity, bool worker, const std::string& expected)
{
    std::string line, environment;
    if (!ReadEvidenceLine(input, line) || line != "IDENTITY_BEGIN " + identity ||
        !ReadEvidenceLine(input, line) || !CheckBenchmarkEnvironment(line, false, environment))
    {
        return false;
    }
    if (worker)
    {
        if (!ReadEvidenceLine(input, line) || line != "WORKER: worker fixture failure")
        {
            return false;
        }
    }
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
    // 只有白盒事件反例会构造带后端观察点的对象，正式库不输出此行。
    else if (!ReadEvidenceLine(input, line) || (line != "BACKEND WaitOnAddress" && line != "BACKEND manual-reset-event"))
    {
        return false;
    }
#endif
    return ReadEvidenceLine(input, line) && line == expected &&
        ReadEvidenceLine(input, line) && line == "IDENTITY_END " + identity &&
        !ReadEvidenceLine(input, line) && input.eof() && !input.bad();
}
#endif

/** 检查性能日志中隐藏或跨场景的保留前缀，其他辅助诊断不作为测量结果
@param [in] line 原始日志行
@param [in] smoke 是否只接受烟测格式
@return 有失败诊断、内嵌零、非列首指标或其他场景的指标时返回true
*/
static bool InvalidMetricLine(const std::string& line, bool smoke)
{
    if (line.find('\0') != std::string::npos)
    {
        return true;
    }
    const size_t start = line.find_first_not_of(" \t\r\v\f");
    if (start == std::string::npos)
    {
        return false;
    }
    const bool measurement = line.compare(start, 3, "ENV") == 0 || line.compare(start, 7, "SAMPLES") == 0 ||
        line.compare(start, 6, "METRIC") == 0;
    const bool sample = line.compare(start, 5, "SMOKE") == 0 || line.compare(start, 7, "[BENCH]") == 0;
    return FailureDiagnostic(line, start) || line.compare(start, 14, "RESOURCE_CHECK") == 0 ||
        line.compare(start, 7, "NOT_RUN") == 0 ||
        line.compare(start, 9, "IDENTITY_") == 0 || (measurement && (smoke || start != 0)) ||
        (sample && (!smoke || start != 0)) ||
        (line.compare(start, 5, "SMOKE") == 0 && line.compare(start, 6, "SMOKE ") != 0);
}

/** 按生命周期总耗时复算每次构造、收发和析构的平均用时
@param [in] elapsed 毫秒总耗时，输出至小数点后三位
@param [in] cycle 微秒均值，同样保留三位小数
@return 一千万次固定工作量下两项舍入区间是否相交
*/
static bool LifecycleMatches(double elapsed, double cycle)
{
    return elapsed > 0 && cycle > 0 && std::fabs(elapsed / 10000.0 - cycle) <= 0.000500051;
}

/** 核对一轮的指标格式、工作量与对应有序样本，拒绝缺项、重复项和跨场景数据
@param [in] id 性能用例编号
@param [in] log 当前轮的日志路径
@param [in] processId 本轮实际子进程号
@param [in] identity 本批实际加载的库摘要和路径
@param [in] combined 由父进程传入的组合请求
@param [in,out] environment 同组首轮的调度环境，后续各轮必须相同
@param [in,out] series 校验通过才追加本轮数值，各项按采集顺序保存
@param [in] allocation 独立分配统计模式，仅适用于55号
@return 产物与全部指标匹配时为true，数值解析异常由批次捕获
*/
static bool ValidPerformanceLog(int32_t id, uint32_t processId, const std::string& log, const std::string& identity, bool combined,
    std::string& environment, std::map<std::string, std::vector<double>>& series, bool allocation = false)
{
    std::map<std::string, uint32_t> latency;
    std::map<std::string, uint32_t> rates;
    std::map<std::string, std::string> fields;
    if (allocation)
    {
        if (id != 55)
        {
            return false;
        }
        fields["allocation_constructor"] = "calls bytes object_bytes";
        fields["allocation_count_hot"] = fields["allocation_event_first"] =
            fields["allocation_event_reuse"] = "calls bytes";
        fields["event_pool_retained"] = "capacity free retired bytes";
        fields["allocation_pool_1"] = fields["allocation_pool_8"] = fields["allocation_pool_64"] =
            fields["allocation_pool_single_8"] = fields["allocation_pool_single_64"] = "calls bytes";
    }
    else
    {
        if (id == 55 || id == 66)
        {
            latency["idle5ms_publish_to_observe"] = 300;
            latency["warm_roundtrip"] = 20000;
            if (id == 66)
            {
                latency[combined ? "idle5ms_default_combined" : "idle5ms_prepared_split"] = 300;
                latency[combined ? "warm_default_combined" : "warm_prepared_split"] = 20000;
            }
            fields["idle"] = "wall_ms cpu_ms one_core_percent";
        }
        if (id == 55 || id == 66 || id == 57 || id == 58 || id == 74)
        {
            latency["ipc_roundtrip"] = 2000;
        }
        if (id == 55 || id == 72)
        {
            latency["event_one_observed"] = 200;
            latency["event_all_8_observed"] = 200;
            fields["event_one_boundary"] = "rescue_timeouts";
            fields["event_all_boundary"] = "rescue_timeouts";
        }
        if (id == 79)
        {
            latency["event_pool_cycle"] = 300;
            latency["event_pool_batch_8"] = 300;
            latency["event_pool_batch_64"] = 300;
            latency["event_pool_single_8"] = latency["event_pool_single_64"] = 300;
            fields["pool_work_single_8"] = fields["pool_work_single_64"] =
                fields["pool_work_1"] = fields["pool_work_8"] = fields["pool_work_64"] =
                "record_bytes retained_bytes records_per_sample batch_records repetitions";
        }
        if (id == 55 || id == 73)
        {
            fields["lifecycle"] = "iterations elapsed_ms cycle_us object_bytes";
            fields["lifecycle_resources"] = "handles_before handles_after";
            rates["bulk"] = 20000000;
            rates["spsc_1p1c"] = rates["mpsc_4p1c"] = 4000000;
            rates["mpmc_4p4c"] = rates["mpmc_8p8c"] = rates["mpmc_16p16c"] = 4000000;
        }
    }
    for (auto i = rates.begin(); i != rates.end(); ++i)
    {
        fields[i->first] = i->first == "bulk" ? "permits permits_per_second elapsed_ms" :
            "permits permits_per_second elapsed_ms cpu_ms";
    }
    for (auto i = latency.begin(); i != latency.end(); ++i)
    {
        fields[i->first] = "samples p50_us p95_us p99_us max_us";
    }
    std::map<std::string, std::vector<double>> raw;
    std::map<std::string, double> values;
    std::ifstream input(log.c_str(), std::ios::binary);
    std::string line;
    // 只有整轮日志通过后才提交环境，首轮无效的环境不能污染汇总。
    std::string candidateEnvironment(environment);
    bool environmentSeen = false;
    uint64_t affinity = 0;
    if (fields.empty() || !ReadEvidenceLine(input, line) || line != "IDENTITY_BEGIN " + identity)
    {
        return false;
    }
    const std::string prefix = "METRIC {\"name\":\"";
    const std::string passed = "PASS id=" + Number(id) + " exit=0";
    while (ReadEvidenceLine(input, line))
    {
        // 在同一次读取中校验指标和完整终态，避免文件重开时两次校验看到不同内容。
        if (line == passed)
        {
            if (!environmentSeen || !fields.empty() || !ReadEvidenceLine(input, line) || line != "IDENTITY_END " + identity ||
                ReadEvidenceLine(input, line) || !input.eof() || input.bad())
            {
                return false;
            }
            for (auto i = values.begin(); i != values.end(); ++i)
            {
                series[i->first].push_back(i->second);
            }
            environment.swap(candidateEnvironment);
            return true;
        }
        if (InvalidMetricLine(line, false))
        {
            return false;
        }
        if (line.compare(0, 3, "ENV") == 0)
        {
            if (environmentSeen || !CheckBenchmarkEnvironment(line, ExpectedCombined(id, combined), candidateEnvironment, processId, &affinity))
            {
                return false;
            }
            environmentSeen = true;
            continue;
        }
        if (line.compare(0, 7, "SAMPLES") == 0)
        {
            const size_t end = line.find(' ', 8);
            const std::string name = line.substr(8, end - 8);
            if (latency.count(name) == 0 || fields.count(name) == 0 ||
                !ReadSamples(line, name.c_str(), raw[name]) || raw[name].size() != latency[name])
            {
                return false;
            }
            continue;
        }
        if (line.compare(0, 6, "METRIC") != 0)
        {
            continue;
        }
        const size_t end = line.find('"', prefix.size());
        if (line.compare(0, prefix.size(), prefix) != 0 || end == std::string::npos)
        {
            return false;
        }
        const std::string name = line.substr(prefix.size(), end - prefix.size());
        if (fields.count(name) == 0)
        {
            return false;
        }
        std::istringstream expected(fields[name]);
        std::string field;
        size_t offset = end + 1;
        std::map<std::string, double> data;
        while (expected >> field)
        {
            const std::string key = ",\"" + field + "\":";
            if (line.compare(offset, key.size(), key) != 0)
            {
                return false;
            }
            offset += key.size();
            const size_t delimiter = line.find_first_of(",}", offset);
            if (delimiter == std::string::npos)
            {
                return false;
            }
            // 计数、工作量与资源字段来自32位整数，先查原文，防止小数舍入后冒充整数
            const bool decimal = field == "permits_per_second" || field == "one_core_percent" ||
                field.find("_ms") != std::string::npos || field.find("_us") != std::string::npos;
            if (decimal && !FixedPoint(line.substr(offset, delimiter - offset), field == "one_core_percent" ? 6 : 3))
            {
                return false;
            }
            if (!decimal && (delimiter - offset > 10 ||
                line.find_first_not_of("0123456789", offset) != delimiter))
            {
                return false;
            }
            const double value = ReadMetricNumber(line, offset, delimiter);
            if (!decimal && value > UINT32_MAX)
            {
                return false;
            }
            data[field] = value;
            values[name + "." + field] = value;
            offset = delimiter;
        }
        if (line.substr(offset) != "}")
        {
            return false;
        }
        fields.erase(name);
        if (latency.count(name) != 0)
        {
            std::vector<double>& samples = raw[name];
            const size_t count = latency[name];
            if (samples.size() != count || data["samples"] != count)
            {
                return false;
            }
            std::sort(samples.begin(), samples.end());
            if (samples.back() <= 0 || samples[(count * 50 + 99) / 100 - 1] != data["p50_us"] ||
                samples[(count * 95 + 99) / 100 - 1] != data["p95_us"] ||
                samples[(count * 99 + 99) / 100 - 1] != data["p99_us"] || samples.back() != data["max_us"])
            {
                return false;
            }
        }
        else if (rates.count(name) != 0)
        {
            const double rate = data["permits_per_second"];
            const double elapsed = data["elapsed_ms"];
            if (data["permits"] != rates[name] || !RateMatches(rates[name], rate, elapsed) ||
                (name != "bulk" && !SemaphoreTests::cpuTimeValid(data["cpu_ms"], elapsed, affinity)))
            {
                return false;
            }
        }
        else if (name == "event_pool_retained" && (data["capacity"] != 16 || data["free"] != 16 ||
            data["retired"] != 0 || data["bytes"] != sizeof(SemaphoreEventPool) + 16 * sizeof(SemaphoreEventRecord)))
        {
            return false;
        }
        else if (name.compare(0, 11, "allocation_") == 0 && name != "allocation_event_first" &&
            (data["calls"] != 0 || data["bytes"] != 0))
        {
            return false;
        }
        else if (name == "allocation_event_first" && (data["calls"] < 17 ||
            data["bytes"] < sizeof(SemaphoreEventPool) + 16 * sizeof(SemaphoreEventRecord)))
        {
            return false;
        }
        else if (name == "allocation_constructor" && data["object_bytes"] != sizeof(Semaphore))
        {
            return false;
        }
        else if (name.compare(0, 10, "pool_work_") == 0)
        {
            const uint32_t count = name == "pool_work_1" ? 1 : (name == "pool_work_8" || name == "pool_work_single_8" ? 8 : 64);
            if (data["batch_records"] != count || data["repetitions"] != 1000 / count ||
                data["records_per_sample"] != (1000 / count) * count || data["record_bytes"] != sizeof(SemaphoreEventRecord) ||
                data["retained_bytes"] != sizeof(SemaphoreEventPool) + count * sizeof(SemaphoreEventRecord))
            {
                return false;
            }
        }
        else if ((name == "lifecycle" && (data["iterations"] != 10000000 ||
            !LifecycleMatches(data["elapsed_ms"], data["cycle_us"]) ||
            data["object_bytes"] != sizeof(Semaphore))) ||
            (name == "lifecycle_resources" && (data["handles_before"] == 0 || data["handles_before"] != data["handles_after"])) ||
            (name == "idle" && (data["wall_ms"] < 1900 || data["wall_ms"] >= 4000 ||
            data["one_core_percent"] >= 20 ||
            std::fabs(data["one_core_percent"] * data["wall_ms"] - 100 * data["cpu_ms"]) >
            0.06 + 0.00051 * data["one_core_percent"])) ||
            (data.count("rescue_timeouts") != 0 && data["rescue_timeouts"] != 0))
        {
            return false;
        }
    }
    return false;
}

/** 输出五个独立进程的原始值、中位数和四分位数，保留调度抖动供调用方判断
@param [in] path 本用例的独占汇总路径
@param [in] series 仅含逐轮校验通过的完整指标
*/
static void WriteSeries(const std::string& path, const std::map<std::string, std::vector<double>>& series)
{
    std::ofstream report;
    OpenReport(report, path);
    report.precision(16);
    report << "metric,round1,round2,round3,round4,round5,q1,median,q3\n";
    for (auto i = series.begin(); i != series.end(); ++i)
    {
        std::vector<double> samples(i->second);
        if (samples.size() != 5)
        {
            throw std::runtime_error("Incomplete performance series");
        }
        report << i->first;
        for (size_t n = 0; n < samples.size(); ++n)
        {
            report << ',' << samples[n];
        }
        std::sort(samples.begin(), samples.end());
        report << ',' << samples[1] << ',' << samples[2] << ',' << samples[3] << '\n';
    }
    report.close();
}

/** 从统一计时器的九个原始值复算三个分位数，同时核对每轮工作量和消费校验和
@param [in] input 同轮子进程的完整日志流
@param [in] identity 本次执行文件和库的期望身份
@return 首尾身份、用例成功终态及唯一一套烟测和批量结果均有效时为真
*/
static bool CheckSmoke(std::istream& input, const std::string& identity)
{
    std::string line;
    if (!ReadEvidenceLine(input, line) || line != "IDENTITY_BEGIN " + identity)
    {
        return false;
    }
    bool smoke = false, benchmark = false;
    while (ReadEvidenceLine(input, line))
    {
        if (line == "PASS id=69 exit=0")
        {
            return smoke && benchmark && ReadEvidenceLine(input, line) && line == "IDENTITY_END " + identity &&
                !ReadEvidenceLine(input, line) && input.eof() && !input.bad();
        }
        if (InvalidMetricLine(line, true))
        {
            return false;
        }
        if (line.compare(0, 6, "SMOKE ") == 0)
        {
            const char* labels[] = {"SMOKE bulk_permits_per_second=", " roundtrip_us p50=", " p95=", " p99="};
            double values[4] = {};
            const char* cursor = line.c_str();
            for (size_t i = 0; i < 4; ++i)
            {
                const size_t length = std::strlen(labels[i]);
                if (std::strncmp(cursor, labels[i], length) != 0)
                {
                    return false;
                }
                const char* number = cursor + length;
                values[i] = ReadDecimal(number, cursor);
                if (i == 0 ? number + std::strspn(number, "0123456789") != cursor :
                    !FixedPoint(std::string(number, cursor)))
                {
                    return false;
                }
            }
            if (smoke || *cursor != 0 || values[0] <= 0 || values[3] <= 0 || values[1] > values[2] || values[2] > values[3])
            {
                return false;
            }
            smoke = true;
        }
        if (line.compare(0, 7, "[BENCH]") != 0)
        {
            continue;
        }
        std::istringstream row(line);
        std::string marker, name, iterations, operations, median, q1, q3, samples, checksum, extra;
        if (benchmark || !(row >> marker >> name >> iterations >> operations >> median >> q1 >> q3 >> samples >> checksum) ||
            row >> extra || marker != "[BENCH]" || name != "local_signal_wait_pair" ||
            operations != "ops_per_iteration=1" || iterations.compare(0, 11, "iterations=") != 0 ||
            samples.compare(0, 11, "samples_ns=") != 0 || checksum.size() != 25 ||
            checksum.compare(0, 9, "checksum=") != 0)
        {
            return false;
        }
        char* end = nullptr;
        const unsigned long count = std::strtoul(iterations.c_str() + 11, &end, 10);
        if (iterations[11] == '0' || iterations.find_first_not_of("0123456789", 11) != std::string::npos ||
            *end != 0 || count == 0 || count > (1u << 26) || (count & (count - 1)) != 0 ||
            checksum.find_first_not_of("0123456789abcdef", 9) != std::string::npos ||
            std::strtoul(checksum.c_str() + 9, &end, 16) != count || *end != 0)
        {
            return false;
        }
        std::vector<double> original;
        if (!ReadSamples("SAMPLES pair [" + samples.substr(11) + "]", "pair", original) ||
            original.size() != 9)
        {
            return false;
        }
        std::sort(original.begin(), original.end());
        if (original.front() <= 0)
        {
            return false;
        }
        const std::string terms[] = {q1, median, q3};
        const char* labels[] = {"q1_ns=", "median_ns=", "q3_ns="};
        for (size_t i = 0; i < 3; ++i)
        {
            const size_t length = std::strlen(labels[i]);
            const char* tail = nullptr;
            if (terms[i].compare(0, length, labels[i]) != 0 ||
                terms[i].size() <= length || !FixedPoint(terms[i].substr(length)) || ReadDecimal(terms[i].c_str() + length, tail) != original[2 + i * 2] ||
                *tail != 0)
            {
                return false;
            }
        }
        benchmark = true;
    }
    return false;
}

/** 固定所有工作量和原始样本，每次只改坏一项，验证不同类型的附加指标不会污染通过记录
@param [in] output 夹具所在的独占批次目录
@return 正例完整通过、各反例被拒绝且不改变已接收的数据时为真
*/
static bool CheckReportFields(const std::string& output)
{
    const int32_t ids[] = {55, 66, 73, 79};
    for (size_t group = 0; group < sizeof(ids) / sizeof(ids[0]); ++group)
    {
        const int32_t id = ids[group];
        std::string environment;
        std::map<std::string, std::vector<double>> series;
        for (int32_t variant = 0; variant <= (id == 73 ? 4 : 2); ++variant)
        {
            const std::string path = output + "/harness-fields-" + Number(id) + "-" + Number(variant) + ".log";
            std::ofstream file;
            OpenReport(file, path);
            file << "IDENTITY_BEGIN fixture\nENV pid=1 logical_processors=8 sizeof_semaphore=" << sizeof(Semaphore)
                 << " affinity=ff priority=32 combined=0\n";
            const size_t record = sizeof(SemaphoreEventRecord);
            const size_t pool = sizeof(SemaphoreEventPool);
            if (id == 55)
            {
                file << "METRIC {\"name\":\"allocation_constructor\",\"calls\":0,\"bytes\":0,\"object_bytes\":"
                     << sizeof(Semaphore) << "}\nMETRIC {\"name\":\"allocation_event_first\",\"calls\":17,\"bytes\":"
                     << pool + 16 * record << "}\n";
                const char* const names[] = {"count_hot", "event_reuse", "pool_1", "pool_8", "pool_64",
                    "pool_single_8", "pool_single_64"};
                for (size_t n = 0; n < sizeof(names) / sizeof(names[0]); ++n)
                {
                    file << "METRIC {\"name\":\"allocation_" << names[n] << "\",\"calls\":"
                         << (variant == 1 && n == 6 ? 1 : 0) << ",\"bytes\":0}\n";
                }
                file << "METRIC {\"name\":\"event_pool_retained\",\"capacity\":16,\"free\":16,\"retired\":0,\"bytes\":"
                     << pool + 16 * record + (variant == 2 ? 1 : 0) << "}\n";
            }
            else if (id == 73)
            {
                const char* const names[] = {"spsc_1p1c", "mpsc_4p1c", "mpmc_4p4c", "mpmc_8p8c", "mpmc_16p16c"};
                for (size_t n = 0; n < sizeof(names) / sizeof(names[0]); ++n)
                {
                    file << "METRIC {\"name\":\"" << names[n] << "\",\"permits\":4000000,"
                         << "\"permits_per_second\":4000000.000,\"elapsed_ms\":1000.000,\"cpu_ms\":"
                         << (variant == 3 && n == 0 ? "999999999999.000" : "200.000") << "}\n";
                }
                file << "METRIC {\"name\":\"bulk\",\"permits\":20000000,\"permits_per_second\":20000000.000,\"elapsed_ms\":1000.000}\n"
                     << "METRIC {\"name\":\"lifecycle\",\"iterations\":10000000,\"elapsed_ms\":1000.000,\"cycle_us\":0.100,\"object_bytes\":"
                     << sizeof(Semaphore) + (variant == 1 ? 1 : 0) << "}\n"
                     << "METRIC {\"name\":\"lifecycle_resources\",\"handles_before\":" << (variant == 4 ? 0 : 4)
                     << ",\"handles_after\":" << (variant == 2 ? 5 : (variant == 4 ? 0 : 4)) << "}\n";
            }
            else
            {
                const char* const names[] = {"event_pool_cycle", "event_pool_batch_8", "event_pool_batch_64",
                    "event_pool_single_8", "event_pool_single_64"};
                const char* const work[] = {"1", "8", "64", "single_8", "single_64"};
                const size_t counts[] = {1, 8, 64, 8, 64};
                const char* const exchanges[] = {"idle5ms_publish_to_observe", "warm_roundtrip", "ipc_roundtrip",
                    "idle5ms_prepared_split", "warm_prepared_split"};
                const size_t totals[] = {300, 20000, 2000, 300, 20000};
                for (size_t n = 0; n < 5; ++n)
                {
                    const char* name = id == 79 ? names[n] : exchanges[n];
                    const size_t samples = id == 79 ? 300 : totals[n];
                    file << "SAMPLES " << name << " [";
                    for (size_t sample = 0; sample < samples; ++sample)
                    {
                        file << (sample == 0 ? "1.000" : ",1.000");
                    }
                    file << "]\nMETRIC {\"name\":\"" << name << "\",\"samples\":" << samples
                         << ",\"p50_us\":1.000,\"p95_us\":1.000,\"p99_us\":1.000,\"max_us\":1.000}\n";
                    if (id == 79)
                    {
                        const size_t count = counts[n];
                        file << "METRIC {\"name\":\"pool_work_" << work[n] << "\",\"record_bytes\":" << record
                             << ",\"retained_bytes\":" << pool + count * record + (variant == 1 && n == 2 ? 1 : 0)
                             << ",\"records_per_sample\":" << 1000 / count * count + (variant == 2 && n == 4 ? 1 : 0)
                             << ",\"batch_records\":" << count << ",\"repetitions\":" << 1000 / count << "}\n";
                    }
                }
                if (id == 66)
                {
                    file << "METRIC {\"name\":\"idle\",\"wall_ms\":" << (variant == 1 ? "100.000" : "2000.000")
                         << ",\"cpu_ms\":0.000,\"one_core_percent\":" << (variant == 2 ? "1.000000" : "0.000000") << "}\n";
                }
            }
            file << "PASS id=" << id << " exit=0\nIDENTITY_END fixture\n";
            file.close();
            if (variant != 0)
            {
                std::string first;
                std::map<std::string, std::vector<double>> rejected;
                if (ValidPerformanceLog(id, 1, path, "fixture", false, first, rejected, id == 55) ||
                    !first.empty() || !rejected.empty())
                {
                    return false;
                }
            }
            const std::map<std::string, std::vector<double>> before(series);
            if (ValidPerformanceLog(id, 1, path, "fixture", false, environment, series, id == 55) != (variant == 0) ||
                series.empty() || (variant != 0 && before != series))
            {
                return false;
            }
        }
    }
    return true;
}

/** 用可手算的原始序列检查性能日志验证器，避免错误分位数或短缺样本冒充有效数据
@param [in] output 当前执行器批次的专属目录
@return 正常日志通过，错误分位数和短缺样本均被拒绝时返回true
*/
static bool CheckPerformanceLogReader(const std::string& output)
{
    const std::string smoke = "SMOKE bulk_permits_per_second=1 roundtrip_us p50=1.000 p95=2.000 p99=3.000\n"
        "[BENCH] local_signal_wait_pair iterations=8 ops_per_iteration=1 median_ns=5.000 q1_ns=3.000 q3_ns=7.000 "
        "samples_ns=9.000,8.000,7.000,6.000,5.000,4.000,3.000,2.000,1.000 checksum=0000000000000008\n";
    const std::string begin = "IDENTITY_BEGIN fixture\n";
    const std::string end = "PASS id=69 exit=0\nIDENTITY_END fixture\n";
    std::istringstream valid(begin + smoke + end), missing(begin + smoke.substr(0, smoke.find('[')) + end),
        duplicate(begin + smoke + smoke + end), incomplete(begin + smoke), wrongId(begin + smoke + "PASS id=55 exit=0\n" + end);
    std::string embedded(smoke);
    embedded.insert(embedded.find(" ops_per_iteration"), "\0junk", 5);
    std::istringstream badNumber(begin + embedded + end);
    std::string badChecksum(smoke);
    badChecksum[badChecksum.size() - 2] = '7';
    std::istringstream mismatch(begin + badChecksum + end);
    std::string exponent(smoke);
    exponent.insert(exponent.find(" q1_ns"), "e0");
    std::istringstream invalidMedian(begin + exponent + end);
    std::istringstream indentedSmoke(begin + smoke + " SMOKE invalid\n" + end);
    std::istringstream indentedBench(begin + smoke + "\t[BENCH] invalid\n" + end);
    std::istringstream partialBench(begin + smoke + "[BENC\n" + end);
    if (CheckSmoke(invalidMedian, "fixture") || CheckSmoke(indentedSmoke, "fixture") ||
        CheckSmoke(indentedBench, "fixture") || CheckSmoke(partialBench, "fixture") ||
        CheckSmoke(incomplete, "fixture") || CheckSmoke(wrongId, "fixture"))
    {
        return false;
    }
    if (CheckSmoke(mismatch, "fixture") || !CheckSmoke(valid, "fixture") || CheckSmoke(missing, "fixture") ||
        CheckSmoke(duplicate, "fixture") || CheckSmoke(badNumber, "fixture"))
    {
        return false;
    }
    std::map<std::string, std::vector<double>> series;
    std::string fixtureEnvironment;
    if (!LifecycleMatches(1230.001, 0.123) || LifecycleMatches(1230.001, 123.0) ||
        LifecycleMatches(1230.001, 0.124) || !InvalidMetricLine("RESOURCE_CHECK lifecycle handles_before=1 handles_after=2", false))
    {
        return false;
    }
    for (int32_t variant = 0; variant < 35; ++variant)
    {
        const std::string path = output + "/harness-metrics-" + Number(variant) + ".log";
        std::ofstream file;
        OpenReport(file, path);
        file << "IDENTITY_BEGIN fixture\n";
        if (variant >= 31)
        {
            const char* const invalid[] = {" PASS id=74 exit=0", "NOT_RUN id=74 exit=77", "\tIDENTITY_BEGIN fixture", "PASS id=74 exit=0"};
            file << invalid[variant - 31] << "\n";
        }
        if (variant >= 24 && variant <= 26)
        {
            const char* const partial[] = {"METRI", "SAMPLE", "[BENC"};
            file << partial[variant - 24] << "\n";
        }
        if (variant == 19 || variant == 20)
        {
            file << (variant == 19 ? "INVALID id=74 invalid sample\n" : "  WORKER: failure\n");
        }
        // 14 至 16 保留其余完整数据，验证缩进不能使矛盾的保留行被当作普通诊断。
        if (variant >= 14 && variant <= 16)
        {
            const char* const extra[] = {" ENV invalid", "\tSAMPLES invalid", "  METRIC invalid"};
            file << extra[variant - 14] << "\n";
        }
        // 8 缺失，9 重复，10 切换处理器掩码，11 改优先级，12 缺少掩码值，13 把夹具大小当成库对象大小。
        for (int32_t n = 0; n < (variant == 8 ? 0 : variant == 9 ? 2 : 1); ++n)
        {
            file << "ENV pid=" << (variant == 21 ? 23 : variant + 1) << " logical_processors=8 sizeof_semaphore="
                 << (variant == 13 ? sizeof(Semaphore) + 3 * sizeof(void*) : sizeof(Semaphore))
                 << " affinity=" << (variant == 10 ? "f" : variant == 12 ? "" : "ff")
                 << " priority=" << (variant == 11 ? 128 : 32)
                 << (variant == 17 ? " combined=1" : variant == 18 ? "" : " combined=0") << "\n";
        }
        file << "SAMPLES ipc_roundtrip [";
        const int32_t last = variant == 2 ? 1 : 0;
        for (int32_t sample = 1999; sample >= last; --sample)
        {
            file << (sample == 1999 ? "" : ",") << (variant == 6 ? 0 : sample)
                 << (variant == 22 && sample == 999 ? ".0000000000000001" : ".000");
        }
        file << "]\nMETRIC {\"name\":\"ipc_roundtrip\",\"samples\":"
             << (variant == 7 ? "2000.00000000000001" : "2000") << ",\"p50_us\":"
             << (variant == 1 ? 1000 : variant == 6 ? 0 : 999)
             << (variant == 23 ? ".0000000000000001" : ".000")
             << (variant == 6 ? ",\"p95_us\":0.000,\"p99_us\":0.000,\"max_us\":0.000" :
                 ",\"p95_us\":1899.000,\"p99_us\":1979.000,\"max_us\":1999.000")
             << (variant == 27 ? ",\"samples\":2000" : "")
             << (variant == 3 ? "" : variant == 4 ? "}junk" : variant == 5 ? "junk}" : "}") << "\n";
        if (variant != 28)
        {
            file << (variant == 29 ? "PASS id=75 exit=0\n" : "PASS id=74 exit=0\n");
        }
        file << (variant == 30 ? "IDENTITY_END other\n" : "IDENTITY_END fixture\n");
        file.close();
        try
        {
            if (ValidPerformanceLog(74, variant + 1, path, "fixture", false, fixtureEnvironment, series) != (variant == 0))
            {
                return false;
            }
        }
        catch (const std::runtime_error& error)
        {
            // 超出打印精度的原始样本在反算分位数之前就应被拒绝。
            if (variant != 22 || std::strcmp(error.what(), "Invalid fixed-point sample") != 0)
            {
                return false;
            }
        }
    }
    if (!CheckReportFields(output) || series.size() != 5 || series["ipc_roundtrip.p50_us"].size() != 1 ||
        series["ipc_roundtrip.p50_us"].front() != 999)
    {
        return false;
    }
    std::map<std::string, std::vector<double>> fixed;
    const double values[] = {5, 1, 4, 2, 3};
    fixed["sample"].assign(values, values + 4);
    try
    {
        WriteSeries(output + "/harness-incomplete.csv", fixed);
        return false;
    }
    catch (const std::runtime_error& error)
    {
        if (std::strcmp(error.what(), "Incomplete performance series") != 0)
        {
            return false;
        }
    }
    fixed["sample"].push_back(values[4]);
    const std::string summary = output + "/harness-series.csv";
    WriteSeries(summary, fixed);
    std::ifstream check(summary.c_str(), std::ios::binary);
    std::string line;
    return ReadEvidenceLine(check, line) && ReadEvidenceLine(check, line) && line == "sample,5,1,4,2,3,2,3,4" &&
        !ReadEvidenceLine(check, line) && check.eof() && !check.bad();
}

int32_t SemaphoreTest::batch(
    const std::vector<int32_t>& selected, const std::string& output, bool combined,
    std::ofstream& summary, int32_t& batchErrors, SemaphoreTestImage& image, bool invalidIdentity, bool simulateCleanup)
{
#ifdef SEMAPHORE_TEST_EXTERNAL_LAUNCH
    std::fprintf(stderr, "NOT_RUN mobile host must invoke --execute for each case and collect its exit code\n");
    return 77;
#endif
    if (!SemaphoreTestProcess::makeDirectory(output))
    {
        throw std::runtime_error("Cannot create output directory; create its parent first");
    }
    const std::string& executable = image.m_program;
    const std::string& library = image.m_library;
    const std::string& libraryHash = image.m_libraryHash;
    const std::string& platform = image.m_platform;
    const std::string& platformHash = image.m_platformHash;
    const std::string& caseVersion = image.m_binary;
    const std::string expectedImage = libraryHash + " " + library + " " + platformHash + " " + platform +
        " " + caseVersion + " " + executable;
    // 先独占汇总和明细文件，避免残留的通过结论与本次新日志混放。
    OpenReport(summary, output + "/summary.txt");
    summary << "purpose=development\ncase_version_sha256=" << caseVersion << "\nconfiguration=" << TestConfiguration()
            << "\ncombined_requested=" << (combined ? 1 : 0) << "\naddress_bits=" << sizeof(void*) * 8 << "\n";
    if (invalidIdentity)
    {
        // 仅改变终态的预期摘要。子项仍按真实起始身份核验。
        image.m_binary += "-intentional-mismatch";
    }
    summary << "executable=" << SemaphoreTestProcess::reportPath(executable) << "\nsha256=" << image.m_binary << "\n";
    summary << "library=" << SemaphoreTestProcess::reportPath(library) << "\nlibrary_sha256=" << libraryHash << "\n";
    summary << "platform=" << SemaphoreTestProcess::reportPath(platform) << "\nplatform_sha256=" << platformHash << "\n";
    summary.flush();
    std::ofstream report;
    OpenReport(report, output + "/cases.csv");
    report << "id,name,expected,type,result,exit,elapsed_ms,log,executed,not_run_reason,failed_start_round,input,timeout_ms,planned_rounds,failure_stage\n";
    std::map<int32_t, std::string> environments;
    int32_t passed = 0, failed = 0, skipped = 0, failedToStart = 0, executedStress = 0;
    bool cleanupFailed = false;
    const double started = SemaphoreTestProcess::now();
    for (size_t i = 0; i < selected.size(); ++i)
    {
        const SemaphoreTestCase* item = FindCase(selected[i]);
        const std::string log = output + "/case-" + Number(item->m_id) + ".log";
        std::string evidence = log;
        const char* stage = "child_process";
        std::vector<std::string> arguments;
        arguments.push_back("--execute");
        arguments.push_back(Number(item->m_id));
        if (combined)
        {
            arguments.push_back("--combined");
        }
        const double before = SemaphoreTestProcess::now();
        bool processStarted = false;
        uint32_t processId = 0;
        int32_t failedStartRound = 0;
        int32_t code = 125;
        // 身份自检嵌套批次只有不派生后代的25号，内层期限短于外层15秒保护。
        const uint32_t timeout = (invalidIdentity || simulateCleanup) ? 10000 : (item->m_stress ? 180000 : 90000);
        const int32_t rounds = PlannedRounds(item->m_id);
        const bool blocked = cleanupFailed;
        bool startedRound = false;
        try
        {
            if (blocked)
            {
                code = 77;
            }
            else
            {
                code = SemaphoreTestProcess::run(executable, arguments, log, timeout, &processStarted,
                    invalidIdentity || simulateCleanup, &summary, 1, &processId);
                summary << "runner_code_" << item->m_id << "_1=" << code << std::endl;
                if (simulateCleanup && processStarted && code == 0)
                {
                    // 负例只在真实子项已安全回收后模拟异常，不能故意遗留子进程。
                    throw SemaphoreChildCleanupFailure{processId};
                }
            }
            // 指标解析同时核对成功终态。跳过项和无正式指标的用例仍走通用终态检查。
#ifdef SEMAPHORE_PERF_ALLOCATION
            const bool performance = item->m_id == 55;
#else
            const bool performance = rounds > 1 || item->m_id == 69;
#endif
            if (!blocked && ((code == 0 && !performance) || code == 77))
            {
                stage = "child_terminal_log";
                std::ifstream completed(log.c_str(), std::ios::binary);
                if (!CompletedCase(completed, item->m_id, code, expectedImage))
                {
                    code = 125;
                }
            }
#ifdef SEMAPHORE_PERF_ALLOCATION
            if (code == 0 && item->m_id == 55)
            {
                try
                {
                    stage = "allocation_metrics";
                    std::map<std::string, std::vector<double>> allocations;
                    if (!ValidPerformanceLog(55, processId, log, expectedImage, combined, environments[55], allocations, true))
                    {
                        code = 125;
                    }
                }
                catch (const std::exception& error)
                {
                    std::fprintf(stderr, "Invalid allocation report: %s\n", error.what());
                    code = 125;
                }
            }
#else
            if (code == 0 && item->m_id == 69)
            {
                stage = "smoke_metrics";
                std::ifstream smoke(log.c_str(), std::ios::binary);
                try
                {
                    if (!CheckSmoke(smoke, expectedImage))
                    {
                        code = 125;
                    }
                }
                catch (const std::exception& error)
                {
                    std::fprintf(stderr, "Invalid smoke report: %s\n", error.what());
                    code = 125;
                }
            }
            if (code == 0 && rounds > 1)
            {
                try
                {
                    std::map<std::string, std::vector<double>> series;
                    for (int32_t round = 1; round <= rounds; ++round)
                    {
                        const std::string path = round == 1 ? log : log + ".round-" + Number(round);
                        if (round > 1)
                        {
                            // 新进程成功启动后才能换用新日志，启动失败仍保留上一轮实际执行的证据。
                            stage = "performance_child";
                            failedStartRound = round;
                            startedRound = false;
                            const int32_t result = SemaphoreTestProcess::run(executable, arguments, path, 180000, &startedRound,
                                false, &summary, round, &processId);
                            if (startedRound)
                            {
                                failedStartRound = 0;
                                evidence = path;
                            }
                            summary << "runner_code_" << item->m_id << "_" << round << "=" << result << std::endl;
                            if (!startedRound)
                            {
                                std::fprintf(stderr, "FAIL id=%d round=%d failed to start\n", item->m_id, round);
                                code = 125;
                                break;
                            }
                            if (result != 0)
                            {
                                code = result == 77 ? 125 : result;
                                break;
                            }
                        }
                        stage = "validate_metrics";
                        if (!ValidPerformanceLog(item->m_id, processId, path, expectedImage, combined,
                                environments[item->m_id], series))
                        {
                            code = 125;
                            break;
                        }
                    }
                    if (code == 0)
                    {
                        stage = "write_series_csv";
                        WriteSeries(log + ".series.csv", series);
                    }
                }
                catch (const std::exception& error)
                {
                    std::fprintf(stderr, "Invalid performance log: %s\n", error.what());
                    code = 125;
                }
            }
#endif
            if (item->m_id == SemaphoreTestHarness && code == 0)
            {
                // 用例进程只执行了基础检查。附加反例另存明细，失败时不得只指向子项的通过日志。
                stage = "harness_checks";
                evidence.clear();
                const std::string detailLog = output + "/harness-checks.log";
                std::ofstream details;
                OpenReport(details, detailLog);
                evidence = detailLog;
                details << "primary=" << SemaphoreTestProcess::reportPath(log) << "\n";
                /** 各反例同时核对启动状态与真实退出码，独占文件冲突须在启动前被拒绝
                @param [in] path 本轮目标日志
                @param [in] budget 保护时长，毫秒
                @param [in] expected 预期退出码
                @param [in] shouldStart 是否应当启动
                @param [in] leaf POSIX下是否沿用外层进程组
                @return 各项均符合预期返回真，否则记录设施错误
                */
                auto fixture = [&](const std::string& path, uint32_t budget, int32_t expected, bool shouldStart, bool leaf) -> bool
                {
                    bool launched = false;
                    SemaphoreChildOutcome outcome = SemaphoreChildOutcome::Facility;
                    const int32_t actual = SemaphoreTestProcess::run(executable, arguments, path, budget, &launched, leaf,
                        nullptr, 1, nullptr, &outcome);
                    const bool expired = outcome == SemaphoreChildOutcome::Stopped ||
                        (budget == 0 && outcome == SemaphoreChildOutcome::Late);
                    const bool correctExit = !shouldStart ? outcome == SemaphoreChildOutcome::ExistingLog :
                        (expected == 124 ? expired : outcome == SemaphoreChildOutcome::Exited);
                    const bool valid = correctExit && launched == shouldStart && actual == expected;
                    details << (valid ? "OK " : "FAILED ") << arguments[0] << " expected=" << expected << " actual=" << actual
                            << " expected_start=" << shouldStart << " started=" << launched << " outcome=" << static_cast<int32_t>(outcome)
                            << " log=" << SemaphoreTestProcess::reportPath(path) << "\n";
                    if (!valid)
                    {
                        code = 125;
                    }
                    return valid;
                };
                const std::string hiddenTail = output + "/harness-control-tail.log";
                {
                    std::ofstream file;
                    OpenReport(file, hiddenTail);
                    file << "IDENTITY_BEGIN test\r\nPASS id=68 exit=0\r\nIDENTITY_END test\r\n"
                         << static_cast<char>(26) << "FAIL hidden tail\n";
                    file.close();
                }
                std::ifstream damaged(hiddenTail.c_str(), std::ios::binary);
                if (!damaged || CompletedCase(damaged, 68, 0, "test") || !damaged.bad())
                {
                    details << "FAILED control character hides trailing diagnostics\n";
                    code = 125;
                }
                if (!CheckFileHash(output))
                {
                    details << "FAILED SHA256 fixtures\n";
                    code = 125;
                }
                if (!CheckPerformanceLogReader(output))
                {
                    details << "FAILED performance log reader fixtures\n";
                    code = 125;
                }
                arguments.clear();
                arguments.push_back("--self-fail");
                const std::string failureLog = output + "/harness-failure.log";
                fixture(failureLog, 5000, 19, true, false);
#ifdef _WIN32
                // 日志已存在，启动前即被拒绝；不能把上一次的退出或旧日志算进实际执行数。
                fixture(failureLog, 5000, 125, false, false);
                // 预算在恢复线程前已耗尽，即使子进程很快正常结束也不得认作按时退出。
                fixture(output + "/harness-zero-budget.log", 0, 124, true, false);
#endif
                arguments[0] = "--self-sleep";
                fixture(output + "/harness-timeout.log", 20, 124, true, false);
#if !defined(_WIN32) && !defined(SEMAPHORE_TEST_EXTERNAL_LAUNCH)
                // 沿用当前进程组的叶子也必须按时回收，后面的身份反例应仍可正常启动。
                fixture(output + "/harness-leaf-timeout.log", 20, 124, true, true);
#endif
                arguments[0] = "--self-identity-mismatch";
                arguments.push_back(output + "/harness-identity-results");
                const std::string identityLog = output + "/harness-identity.log";
                if (!SemaphoreTestProcess::makeDirectory(arguments.back(), true) ||
                    !fixture(identityLog, 15000, 1, true, false))
                {
                    details << "FAILED fresh identity self-check\n";
                    throw std::runtime_error("Cannot start fresh identity self-check");
                }
                std::ifstream identityOutput(identityLog.c_str(), std::ios::binary);
                std::ifstream identityChild((output + "/harness-identity-results/case-25.log").c_str(), std::ios::binary);
                if (!CompletedCase(identityOutput, SemaphoreTestCount, 0, expectedImage) ||
                    !CompletedCase(identityChild, SemaphoreTestCount, 0, expectedImage))
                {
                    details << "FAILED inner identity child log\n";
                    code = 125;
                }
                std::ifstream identityReport((output + "/harness-identity-results/summary.txt").c_str(), std::ios::binary);
                const std::string counts = "child_exit_25_1=0\nrunner_code_25_1=0\nunique_ids=1\nconfiguration_runs=1\npassed=1\nfailed=0\nnot_run=0\n"
                    "failed_to_start=0\nexecuted=1\nexecuted_instant=1\nexecuted_stress=0\ncancellation_supported=0\ncancelled=0\n";
                const std::string failedSummary = counts + "FAIL executable or library identity mismatch\nbatch_errors=1\nresult=FAIL\n";
                std::istringstream duplicate("passed=1\n" + failedSummary);
                std::istringstream conflict(failedSummary + "result=PASS\n");
                if (!IdentityFailureReport(identityReport) || IdentityFailureReport(duplicate) || IdentityFailureReport(conflict))
                {
                    details << "FAILED identity summary or conflict detection\n";
                    code = 125;
                }
                arguments[0] = "--self-unconfirmed";
                arguments[1] = output + "/harness-cleanup-results";
                if (!SemaphoreTestProcess::makeDirectory(arguments[1], true) ||
                    !fixture(output + "/harness-cleanup.log", 15000, 1, true, false) ||
                    !CleanupFailureReport(arguments[1], expectedImage))
                {
                    details << "FAILED unconfirmed child reporting\n";
                    code = 125;
                }
                arguments.resize(1);
                arguments[0] = "--self-expire-gate";
                const std::string gateLog = output + "/harness-gate-expired.log";
                fixture(gateLog, 15000, 1, true, false);
                std::ifstream gateReport(gateLog.c_str(), std::ios::binary);
                std::string gateLine;
                std::istringstream truncatedGate("FAIL exception: pause gate failure");
                if (ReadEvidenceLine(truncatedGate, gateLine) || !truncatedGate.bad() ||
                    !ReadEvidenceLine(gateReport, gateLine) || gateLine != "IDENTITY_BEGIN " + expectedImage ||
                    !ReadEvidenceLine(gateReport, gateLine) || gateLine != "DETAIL gate waited at least 4950 ms" ||
                    !ReadEvidenceLine(gateReport, gateLine) || gateLine != "WORKER: pause gate expired before release" ||
                    !ReadEvidenceLine(gateReport, gateLine) || gateLine != "FAIL exception: pause gate failure" ||
                    ReadEvidenceLine(gateReport, gateLine) || !gateReport.eof() || gateReport.bad())
                {
                    details << "FAILED gate timeout log\n";
                    code = 125;
                }
#ifdef _WIN32
                // 反向验证后端行只在白盒存在，缺失、额外、重复和倒序都不能放过。
                const std::string prefix = "IDENTITY_BEGIN test\nENV pid=1 logical_processors=8 sizeof_semaphore=" +
                    Number(static_cast<int32_t>(sizeof(Semaphore))) + " affinity=ff priority=32 combined=0\n";
                const std::string backend = "BACKEND WaitOnAddress\n";
                const std::string suffix = "FAIL id=-72 event reply\nIDENTITY_END test\n";
                std::istringstream withoutBackend(prefix + suffix);
                std::istringstream withBackend(prefix + backend + suffix);
                std::istringstream repeated(prefix + backend + backend + suffix);
                std::istringstream reversed(backend + prefix + suffix);
#ifdef SEMAPHORE_TEST_INSTRUMENTATION
                const bool needsBackend = true;
#else
                const bool needsBackend = false;
#endif
                const std::string diagnostic = "FAIL id=-72 event reply";
                if (ExpectedFailureLog(withoutBackend, "test", false, diagnostic) == needsBackend ||
                    ExpectedFailureLog(withBackend, "test", false, diagnostic) != needsBackend ||
                    ExpectedFailureLog(repeated, "test", false, diagnostic) ||
                    ExpectedFailureLog(reversed, "test", false, diagnostic))
                {
                    details << "FAILED backend log fixtures\n";
                    code = 125;
                }
                arguments[0] = "--self-worker-failure";
                const std::string workerLog = output + "/harness-worker.log";
                fixture(workerLog, 15000, 1, true, false);
                std::ifstream workerReport(workerLog.c_str(), std::ios::binary);
                if (!ExpectedFailureLog(workerReport, expectedImage, true,
                    "FAIL id=-74 worker failure; main=INVALID_SAMPLE worker fixture"))
                {
                    details << "FAILED worker diagnostic\n";
                    code = 125;
                }
                const int32_t missing[] = {1, 8, 7};
                for (size_t mode = 0; mode < sizeof(missing) / sizeof(missing[0]); ++mode)
                {
                    const int32_t count = missing[mode];
                    const bool partial = count == 7;
                    arguments[0] = partial ? "--self-partial-broadcast" :
                        (count == 1 ? "--self-drop-event" : "--self-drop-broadcast");
                    const std::string negativeLog = output + "/harness-dropped-" + Number(count) + ".log";
                    fixture(negativeLog, 15000, partial ? 125 : 1, true, false);
                    std::ifstream negative(negativeLog.c_str(), std::ios::binary);
                    const std::string expected = partial ? "INVALID id=-75 INVALID_SAMPLE event registration or delivery unconfirmed" :
                        "FAIL id=" + Number(count == 1 ? -72 : -73) + " event reply";
                    if (!ExpectedFailureLog(negative, expectedImage, false, expected))
                    {
                        details << "FAILED dropped notification diagnostic " << count << "\n";
                        code = 125; // 其他失败不能冒充漏通知检测成功，也不能保留失效样本。
                    }
                }
#endif
                details << (code == 0 ? "checks=PASS\n" : "checks=FAIL\n");
                details.close();
                if (code == 0)
                {
                    evidence = log;
                }
            }
        }
        catch (const SemaphoreChildCleanupFailure& error)
        {
            // 子项可能仍在运行，不能再启动同一批次的其他子项或盲目复用旧进程号。
            cleanupFailed = true;
            stage = "unconfirmed_cleanup";
            code = 125;
            if (failedStartRound > 1 && startedRound)
            {
                evidence = log + ".round-" + Number(failedStartRound);
                failedStartRound = 0;
            }
            summary << "unconfirmed_child=" << error.m_pid << "\nunconfirmed_case=" << item->m_id << std::endl;
            std::fprintf(stderr, "FAIL case=%d unconfirmed child=%u\n", item->m_id, static_cast<unsigned>(error.m_pid));
        }
        catch (const std::exception& error)
        {
            std::fprintf(stderr, "FAIL case=%d facility: %s\n", item->m_id, error.what());
            code = 125;
        }
        catch (...)
        {
            std::fprintf(stderr, "FAIL case=%d unknown facility error\n", item->m_id);
            code = 125;
        }
        if (!processStarted)
        {
            evidence.clear();
            failedStartRound = code == 77 ? 0 : 1;
        }
        const bool executed = processStarted && code != 77;
        const char* result = !executed ? "NOT_RUN" : (code == 0 ? "PASS" : "FAIL");
        passed += executed && code == 0 ? 1 : 0;
        skipped += !executed ? 1 : 0;
        failed += executed && code != 0 ? 1 : 0;
        failedToStart += failedStartRound != 0 ? 1 : 0;
        // 同一项既未能启动也没有确认回收时，设施错误仍只计一次。
        if (failedStartRound != 0 || (cleanupFailed && !blocked))
        {
            ++batchErrors;
        }
        executedStress += executed && item->m_stress ? 1 : 0;
        const char* reason = blocked ? "prior child cleanup unconfirmed" :
            (executed ? "" : (processStarted ? NotRunReason(item->m_id) : "failed to start"));
        report << item->m_id << ',' << CsvField(Utf8(item->m_name)) << ',' << CsvField(Utf8(item->m_expected)) << ','
               << (item->m_stress ? "stress" : "instant") << ',' << result << ',' << code << ','
               << SemaphoreTestProcess::now() - before << ',' << CsvField(SemaphoreTestProcess::reportPath(evidence))
               << ',' << (executed ? 1 : 0) << ',' << CsvField(reason) << ',' << failedStartRound
               << ",--execute " << item->m_id << (combined ? " --combined" : "") << ',' << timeout << ',' << rounds
               << ',' << (code == 0 || code == 77 ? "" : stage) << "\n";
        report.flush();
        std::printf("%s id=%d exit=%d\n", result, item->m_id, code);
        std::fflush(stdout);
    }
    report.close();
    const int32_t result = failed != 0 || batchErrors != 0 ? 1 : (passed == 0 ? 77 : 0);
#if defined(_WIN32)
    summary << "os=Windows\n";
#elif defined(__ANDROID__)
    summary << "os=Android\n";
#elif defined(__APPLE__) && TARGET_OS_IPHONE
    summary << "os=iOS\n";
#elif defined(__APPLE__)
    summary << "os=macOS\n";
#elif defined(__linux__)
    summary << "os=Linux\n";
#endif
#if defined(_M_X64) || defined(__x86_64__)
    summary << "abi=x86_64\n";
#elif defined(_M_IX86) || defined(__i386__)
    summary << "abi=x86\n";
#elif defined(__aarch64__) || defined(__arm64__) || defined(_M_ARM64)
    summary << "abi=arm64\n";
#elif defined(__arm__) || defined(_M_ARM)
    summary << "abi=arm32\n";
#endif
    summary << "library_location=" << (library == executable ? "embedded" : "external") << "\n";
    for (auto entry = environments.begin(); entry != environments.end(); ++entry)
    {
        if (entry->second.empty())
        {
            continue;
        }
        const int32_t id = entry->first;
        summary << "environment_" << id << "=" << entry->second << "\n";
        summary << "combined_" << id << "=" << (ExpectedCombined(id, combined) ? 1 : 0) << "\n";
    }
    summary << "unique_ids=" << selected.size() << "\nconfiguration_runs=" << selected.size() << "\npassed=" << passed
            << "\nfailed=" << failed << "\nnot_run=" << skipped
            << "\nfailed_to_start=" << failedToStart << "\nexecuted=" << passed + failed
            << "\nexecuted_instant=" << passed + failed - executedStress
            << "\nexecuted_stress=" << executedStress
            << "\ncancellation_supported=0\ncancelled=0"
            << "\nelapsed_ms=" << SemaphoreTestProcess::now() - started << "\n";
    return result;
}

int32_t SemaphoreTest::dispatch(int32_t argc, char** argv, std::ofstream& summary, int32_t& batchErrors,
    int32_t& executedId, SemaphoreTestImage& image)
{
    if (argc == 3 && std::strcmp(argv[1], "--self-unconfirmed") == 0)
    {
        std::vector<int32_t> selected;
        selected.push_back(SemaphoreTestCount);
        selected.push_back(SemaphoreTestDeadline);
        return batch(selected, argv[2], false, summary, batchErrors, image, false, true);
    }
    if (argc == 3 && std::strcmp(argv[1], "--self-identity-mismatch") == 0)
    {
        const std::vector<int32_t> selected(1, SemaphoreTestCount);
        return batch(selected, argv[2], false, summary, batchErrors, image, true);
    }
    if (argc == 2 && std::strcmp(argv[1], "--self-expire-gate") == 0)
    {
        // 故意不放行，超时必须被工作线程异常边界及主入口识别为失败。
        SemaphoreTestGate gate(0);
        SemaphoreTestThreads threads;
        /** 故意等待未释放的门，验证超时由门记录并由join上报
        */
        threads.start([&]()
        {
            const double started = SemaphoreTestProcess::now();
            gate.hit(0);
            if (SemaphoreTestProcess::now() - started >= 4950)
            {
                std::fprintf(stderr, "DETAIL gate waited at least 4950 ms\n");
            }
        });
        SemaphoreTests::check(gate.reached(), "expiry self-check reached the gate");
        threads.join();
        return 0;
    }
#ifdef _WIN32
    if (argc == 2 && std::strcmp(argv[1], "--self-worker-failure") == 0)
    {
        return SemaphorePerformance::run(-74, false);
    }
    if (argc == 2 && std::strcmp(argv[1], "--self-partial-broadcast") == 0)
    {
        return SemaphorePerformance::run(-75, false);
    }
    if (argc == 2 && (std::strcmp(argv[1], "--self-drop-event") == 0 ||
        std::strcmp(argv[1], "--self-drop-broadcast") == 0))
    {
        return SemaphorePerformance::run(std::strcmp(argv[1], "--self-drop-event") == 0 ? -72 : -73, false);
    }
#endif
    if (argc == 2 && std::strcmp(argv[1], "--self-sleep") == 0)
    {
        std::this_thread::sleep_for(std::chrono::seconds(2));
        return 0;
    }
    if (argc == 2 && std::strcmp(argv[1], "--self-fail") == 0)
    {
        std::fprintf(stderr, "Intentional harness failure; no crash\n");
        return 19;
    }
#ifdef _WIN32
    if (argc == 3 &&
        (std::strcmp(argv[1], "--performance-peer") == 0 || std::strcmp(argv[1], "--performance-peer-combined") == 0))
    {
        return SemaphorePerformance::peer(argv[2], std::strcmp(argv[1], "--performance-peer-combined") == 0);
    }
#endif
#if defined(SEMAPHORE_SHARED_COUNTER) && !defined(_WIN32)
    if (argc > 1 && (std::strcmp(argv[1], "--ipc-session") == 0 || std::strcmp(argv[1], "--peer") == 0 ||
        std::strcmp(argv[1], "--exchange-peer") == 0))
    {
        if (!SetTestProcessDirectory())
        {
            return 2;
        }
    }
#endif
    if (argc == 5 && std::strcmp(argv[1], "--ipc-session") == 0)
    {
        const int32_t id = std::strcmp(argv[2], "41") == 0 ? 41 : (std::strcmp(argv[2], "60") == 0 ? 60 : 0);
        return SemaphoreTests::session(id, argv[3], argv[4]);
    }
    if (argc == 3 && (std::strcmp(argv[1], "--peer") == 0 || std::strcmp(argv[1], "--exchange-peer") == 0))
    {
        return SemaphoreTests::peer(argv[2], std::strcmp(argv[1], "--exchange-peer") == 0);
    }
    std::string mode = "instant", selection, output;
#ifndef _WIN32
    bool createBatchDirectory = false;
#endif
    bool combined = false;
    bool modeSet = false;
    bool casesSet = false;
    int32_t direct = 0;
    for (int32_t i = 1; i < argc; ++i)
    {
        const std::string argument = argv[i];
        if (argument == "--combined")
        {
            if (combined)
            {
                return 2;
            }
            combined = true;
        }
        else if (argument == "--list" && argc == 2)
        {
            for (size_t k = 0; k < sizeof(kCases) / sizeof(kCases[0]); ++k)
            {
                PreviewCase(kCases[k]);
            }
            return 0;
        }
        else if (i + 1 < argc)
        {
            const std::string value = argv[++i];
            if (value.empty())
            {
                return 2;
            }
            if (argument == "--mode" && !modeSet && direct == 0 && (!casesSet || value == "selected"))
            {
                modeSet = true;
                mode = value;
            }
            else if ((argument == "--cases" || argument == "--case") && !casesSet && direct == 0 &&
                (!modeSet || mode == "selected"))
            {
                casesSet = true;
                mode = "selected";
                selection = value;
            }
            else if (argument == "--output" && output.empty() && direct == 0)
            {
                output = value;
#ifndef _WIN32
                createBatchDirectory = false;
#endif
            }
#ifndef _WIN32
            else if (argument == "--output-parent" && output.empty() && direct == 0)
            {
                // CTest 可以反复及并发执行，每个批次独占其报告目录。
                output = value + "/SemaphoreTest-XXXXXX";
                createBatchDirectory = true;
            }
#endif
            else if (argument == "--execute" && !modeSet && !casesSet && direct == 0 && output.empty())
            {
                std::vector<int32_t> ids;
                if (!select(value, ids) || ids.size() != 1)
                {
                    return 2;
                }
                direct = ids[0];
            }
            else
            {
                return 2;
            }
        }
        else
        {
            return 2;
        }
    }
    if (direct != 0)
    {
        executedId = direct;
        return execute(direct, combined);
    }
    if (output.empty())
    {
        std::fprintf(stderr, "Usage: --mode selected|instant|stress|all --cases 25,28,30-33 --output NEW_DIRECTORY\n");
        return 2;
    }
    std::vector<int32_t> selected;
    if (mode == "selected")
    {
        if (!select(selection, selected))
        {
            return 2;
        }
    }
    else if (mode == "instant" || mode == "stress" || mode == "all")
    {
        for (int32_t phase = 0; phase < 2; ++phase)
        {
            const bool stress = phase != 0;
            if (mode != "all" && (mode == "stress") != stress)
            {
                continue;
            }
            for (size_t i = 0; i < sizeof(kCases) / sizeof(kCases[0]); ++i)
            {
                if (kCases[i].m_stress == stress)
                {
                    selected.push_back(kCases[i].m_id);
                }
            }
        }
    }
    else
    {
        return 2;
    }
#ifndef _WIN32
    if (createBatchDirectory)
    {
        std::vector<char> pattern(output.begin(), output.end());
        pattern.push_back(0);
        if (::mkdtemp(&pattern[0]) == nullptr)
        {
            throw std::runtime_error("Cannot create private CTest report directory");
        }
        output.assign(&pattern[0]);
    }
#endif
    for (size_t i = 0; i < selected.size(); ++i)
    {
        PreviewCase(*FindCase(selected[i]));
    }
    std::fflush(stdout);
    return batch(selected, output, combined, summary, batchErrors, image);
}

/** 测试主入口，所有可传播的异常都形成失败退出
@param [in] argc 参数数量
@param [in] argv 参数数组
@return 非零表示失败或明确未执行
*/
int32_t SemaphoreTest::run(int32_t argc, char** argv)
{
    if (argc < 1 || argv == nullptr)
    {
        return 2;
    }
    for (int32_t i = 0; i < argc; ++i)
    {
        // 身份行和计划行以换行分隔，不能让路径或参数注入新字段。
        if (argv[i] == nullptr || std::strpbrk(argv[i], "\r\n") != nullptr)
        {
            return 2;
        }
        // 漏写目录时不能把下一开关当作路径，否则会静默改变性能测试模式。
        if (i >= 2 && (std::strcmp(argv[i - 1], "--output") == 0 || std::strcmp(argv[i - 1], "--output-parent") == 0) &&
            std::strncmp(argv[i], "--", 2) == 0)
        {
            return 2;
        }
    }
    // 移动宿主可绕过命令行直接传入参数；各入口执行之前一并检查用例元数据。
    const size_t count = sizeof(kCases) / sizeof(kCases[0]);
    if (count != SemaphoreTestSendDeadline - SemaphoreTestCount + 1)
    {
        return 1;
    }
    for (size_t i = 0; i < count; ++i)
    {
        const SemaphoreTestCase& item = kCases[i];
        if (item.m_id != SemaphoreTestCount + static_cast<int32_t>(i) ||
            !ChineseMetadata(item.m_name) || !ChineseMetadata(item.m_expected) || !ChineseMetadata(item.m_requirement) ||
            (EntryFor(item.m_id) == SemaphoreTestEntry::Functional) != (SemaphoreTests::handler(item.m_id) != nullptr))
        {
            return 1;
        }
    }
    try
    {
        SemaphoreTestImage image;
        const std::string& library = image.m_library;
        const std::string& identity = image.m_libraryHash;
        const std::string& platform = image.m_platform;
        const std::string& platformHash = image.m_platformHash;
        const std::string& program = image.m_program;
        const std::string& binary = image.m_binary;
        if (program.find_first_of("\r\n") != std::string::npos || library.find_first_of("\r\n") != std::string::npos ||
            platform.find_first_of("\r\n") != std::string::npos)
        {
            throw std::runtime_error("Cannot report multiline module paths");
        }
        std::printf("IDENTITY_BEGIN %s %s %s %s %s %s\n", identity.c_str(), library.c_str(),
            platformHash.c_str(), platform.c_str(), binary.c_str(), program.c_str());
        std::fflush(stdout);
#ifdef _WIN32
        // 独立对端不继承主进程日志。只接受父进程确认的库摘要，匹配后再打开命名对象。
        if (argc >= 2 && (std::strcmp(argv[1], "--peer") == 0 || std::strcmp(argv[1], "--exchange-peer") == 0 ||
            std::strcmp(argv[1], "--performance-peer") == 0 || std::strcmp(argv[1], "--performance-peer-combined") == 0))
        {
            if (argc != 4 || argv[3] != identity + "-" + platformHash + "-" + binary)
            {
                std::fprintf(stderr, "FAIL peer image mismatch\n");
                return 125;
            }
            --argc;
        }
#endif
        // dispatch 返回后本项和独立对端的局部对象都已析构，包含最后一个系统等待句柄。
        std::ofstream summary;
        int32_t batchErrors = 0;
        int32_t executedId = 0;
        int32_t result = dispatch(argc, argv, summary, batchErrors, executedId, image);
        const uint32_t failures = Semaphore::cleanupFailures();
        if (failures != 0)
        {
            std::fprintf(stderr, "FAIL cleanup failures=%u\n", static_cast<unsigned>(failures));
        }
        const SemaphoreTestImage actual;
        const bool changed = actual.m_library != library || actual.m_program != program || actual.m_platform != platform ||
            actual.m_libraryHash != identity || actual.m_platformHash != platformHash || actual.m_binary != binary;
        if (changed && summary.is_open())
        {
            ++batchErrors;
            summary << "FAIL executable or library identity mismatch\n";
            result = 1;
        }
        const bool initialOutput = std::fflush(stdout) == 0 && !std::ferror(stdout);
        const bool reported = std::fflush(stderr) == 0 && !std::ferror(stderr);
        if (failures != 0 || (changed && !summary.is_open()) || !initialOutput || !reported)
        {
            result = 125;
        }
        if (executedId != 0)
        {
            if (result == 77)
            {
                std::printf("%s\n", NotRunDetail(executedId).c_str());
            }
            std::printf("%s id=%d exit=%d\n", result == 0 ? "PASS" : (result == 77 ? "NOT_RUN" : "FAIL"),
                executedId, result);
        }
        std::printf("IDENTITY_END %s %s %s %s %s %s\n", actual.m_libraryHash.c_str(), actual.m_library.c_str(),
            actual.m_platformHash.c_str(), actual.m_platform.c_str(), actual.m_binary.c_str(), actual.m_program.c_str());
        if (std::fflush(stdout) != 0 || std::ferror(stdout))
        {
            result = 125;
        }
        // 顶层标准输出也可能失败。只有身份、清理、输出全部核对完毕才能提交批次终态。
        if (summary.is_open())
        {
            if (result == 125)
            {
                ++batchErrors;
            }
            summary << "batch_errors=" << batchErrors << "\nresult="
                    << (result == 0 ? "PASS" : (result == 77 ? "NOT_RUN" : "FAIL")) << "\n";
            summary.close();
        }
        return result;
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "FAIL exception: %s\n", error.what());
        return 1;
    }
    catch (...)
    {
        std::fprintf(stderr, "FAIL unknown exception\n");
        return 1;
    }
}

#ifndef SEMAPHORE_TEST_HOST_LIBRARY
/** 独立测试程序入口，与移动宿主共用异常处理及文件身份核验。
@param [in] argc 参数数量
@param [in] argv 参数数组
@return 用例、批次或参数的退出状态
*/
int main(int argc, char** argv)
{
    return SemaphoreTest::run(argc, argv);
}
#endif