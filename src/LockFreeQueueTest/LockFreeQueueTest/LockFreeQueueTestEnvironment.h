#pragma once

#include <cstdint>
#include <iostream>
#include <string>
#include <set>


// Stable registry; external IDs are dispatched by the C++ LockFreeQueueTestTool runner.
enum LockFreeQueueTestId
{
    // 单生产者及丢弃输出的FIFO
    LockFreeQueueTestFifo = 1,
    // 多生产者集合与每线程顺序
    LockFreeQueueTestMpsc = 2,
    // 初始化销毁和多实例隔离
    LockFreeQueueTestLifecycle = 3,
    // 有限小池分级并发压力
    LockFreeQueueTestScale = 4,
    // 通用吞吐及载荷成本
    LockFreeQueueTestPerformance = 5,
    // 共享载荷及裸指针所有权
    LockFreeQueueTestOwnership = 6,
    // 唯一消费者clear与生产并发
    LockFreeQueueTestClear = 7,
    // 排空复用无新增分配
    LockFreeQueueTestReuse = 8,
    // 真实通知组件接入冒烟
    LockFreeQueueTestNotification = 9,
    // 非默认构造及64字节对齐
    LockFreeQueueTestAlignment = 10,
    // 复制和赋值异常回滚
    LockFreeQueueTestExceptions = 11,
    // 非法容量和未初始化结果
    LockFreeQueueTestBoundaries = 12,
    // 增长阈值与物理上限
    LockFreeQueueTestThresholds = 13,
    // 策略上下文及饱和计数
    LockFreeQueueTestPolicies = 14,
    // 各分配点失败后的恢复
    LockFreeQueueTestAllocation = 15,
    // 发布前暂停不阻塞其它线程
    LockFreeQueueTestBeforePublish = 16,
    // 发布后暂停不依赖补链
    LockFreeQueueTestAfterPublish = 17,
    // 受保护发布段及初始批次
    LockFreeQueueTestProtectedNode = 18,
    // 并发扩容预留和发布竞争
    LockFreeQueueTestReservation = 19,
    // 空闲时长及物理缩容下限
    LockFreeQueueTestShrink = 20,
    // 池保护转交与回收交错
    LockFreeQueueTestInterleavings = 21,
    // 不同积压量的逐项消费
    LockFreeQueueTestBacklog = 22,
    // 四库头文件同编译单元
    LockFreeQueueTestFourHeaders = 23,
    // 停用编号，禁止复用
    LockFreeQueueTestRetired24 = 24,
    // 持续有界多生产压力
    LockFreeQueueTestSteady = 25,
    // 私有空闲批次及共享组
    LockFreeQueueTestCache = 26,
    // 缓存转交与小预算维护
    LockFreeQueueTestCachePause = 27,
    // 模计数和回绕观察
    LockFreeQueueTestCounters = 28,
    // 恢复发布者后的实际发布顺序
    LockFreeQueueTestPublicationOrder = 29,
    // Fixed ring generations, reuse and structural exhaustion.
    LockFreeQueueTestRingReuse = 30,
    // Bounded private batches and stealing unused cached nodes.
    LockFreeQueueTestRingCachedBatches = 31,
    // Payload contracts and policy continuity across capacity modes.
    LockFreeQueueTestRingContracts = 32,
    // Producer-only throughput; drain and independent oracle outside timing.
    LockFreeQueueTestProducerPerformance = 33,
    // Bound producer lifetime and serial handoff
    LockFreeQueueTestProducerLease = 34,
    // Sufficient-capacity producer-only and simultaneous throughput
    LockFreeQueueTestRegisteredPerformance = 35,
    // Bound producer sustained finite-capacity pressure
    LockFreeQueueTestBoundSteady = 36,
    // Initial block and dynamic growth transitions
    LockFreeQueueTestGrowthTransitions = 37,
    // Pool growth/reuse, shrink-regrow and bounded-backpressure measurements
    LockFreeQueueTestPoolPerformance = 38,
    // Bounded maintenance visits, including zero and very large budgets
    LockFreeQueueTestMaintenanceBounds = 39,
    // 750 initial nodes with 1000/500 backlog waves
    LockFreeQueueTestWavePerformance = 40,
    // Ordinary enqueue retries arbitrary uncommitted contention
    LockFreeQueueTestRetryContention = 41,
    // Exhausted producer records return a resource error
    LockFreeQueueTestRegistrationProgress = 42,
    // Cached physical capacity cannot force an indefinite retry
    LockFreeQueueTestCacheResourceProgress = 43,
    // Producer/consumer bounded cooperative scheduling
    LockFreeQueueTestCooperativeProgress = 44,
    // Busy is distinct from physical capacity and state errors
    LockFreeQueueTestBusyContract = 45,
    // Precreated shared_ptr values, separate and simultaneous phases
    LockFreeQueueTestSharedPtrPerformance = 46,
    // Independent contention/capacity retry controls and growth notification
    LockFreeQueueTestRetryContract = 47,
    // Consumer scheduling interval and batch accounting
    LockFreeQueueTestConsumerYield = 48,
    // Entry spans across publication segments and reuse boundaries
    LockFreeQueueTestEntrySpan = 49,
    // 初始化前设置的实际执行效果和拒绝边界
    LockFreeQueueTestConfiguration = 50
};
// 直接按编号索引。独立程序的用例由宿主分发，核心程序不重复登记。
struct LockFreeQueueTestCase
{
    // 对外固定编号
    LockFreeQueueTestId id;
    // 中文功能、输入场景和预期结果，宿主和核心程序共用
    const char* name;
    // 操作或输入的摘要
    const char* scenario;
    // 判定通过所需的关键条件
    const char* expected;
    // 由核心程序执行，独立程序和保留编号为 false
    bool core;
    // 是否为压力用例
    bool pressure;
    // 单线程 Wasm 的核心执行器是否能运行
    bool singleThread;
};

#if defined(_MSC_VER) && !defined(__clang__) && !defined(_MSVC_EXECUTION_CHARACTER_SET)
// VS2013 及未显式选择执行字符集的 cl 命令均以 UTF-8 输出中文登记及宿主 JSON。
#pragma execution_character_set("utf-8")
#endif
static const LockFreeQueueTestCase g_lockFreeQueueCases[] = {
    {LockFreeQueueTestFifo, "单生产者 FIFO", "连续写入与批量读取", "顺序准确且边界未越界", true, false, true},
    {LockFreeQueueTestMpsc, "多生产者集合及顺序", "四路并发发布", "每路有序且集合相同", true, true, false},
    {LockFreeQueueTestLifecycle, "生命周期", "反复销毁与初始化", "旧代数据清空且实例隔离", true, false, true},
    {LockFreeQueueTestScale, "分级并发压力", "逐级增加生产者", "限期收齐且容量不超限", true, true, false},
    {LockFreeQueueTestPerformance, "突发、并发与载荷开销", "默认和预热队列收发", "逐项有序且预热池无新增申请", false, true, false},
    {LockFreeQueueTestOwnership, "载荷所有权", "消费与拒绝不同载荷", "引用及时释放且失败项未转交", true, false, true},
    {LockFreeQueueTestClear, "清理并发", "清空期间继续发布", "移除已发布项且可以再用", true, true, false},
    {LockFreeQueueTestReuse, "池复用", "多次填满再排空", "安全复用且不持续申请", true, false, true},
    {LockFreeQueueTestNotification, "通知适配", "批量通知与停止许可交付", "数据和通知许可全部收齐", false, false, false},
    {LockFreeQueueTestAlignment, "非默认构造和对齐", "过度对齐及延迟构造", "地址对齐且只析构有效对象", true, false, true},
    {LockFreeQueueTestExceptions, "复制赋值异常", "复制和批量输出抛错", "未提交项可重试且成功前缀不重复", true, false, true},
    {LockFreeQueueTestBoundaries, "空及非法配置", "配置越界与未初始化操作", "拒绝非法输入且状态正确", true, false, true},
    {LockFreeQueueTestThresholds, "阈值与上限", "零阈值和正阈值扩容", "时机准确且提前增长失败不撤销提交", true, false, true},
    {LockFreeQueueTestPolicies, "策略与饱和", "增长策略拒绝和异常", "旧策略有效且计数不回绕", true, false, true},
    {LockFreeQueueTestAllocation, "分配故障", "逐点注入分配失败", "预留回退且恢复后可用", true, false, true},
    {LockFreeQueueTestBeforePublish, "发布前暂停", "构造后暂停发布者", "其余收发可继续", true, false, false},
    {LockFreeQueueTestAfterPublish, "发布后暂停", "发布后暂停返回", "已发布项可见且后继可提交", true, false, false},
    {LockFreeQueueTestProtectedNode, "暂停发布段保护", "同时暂停多个发布者", "受保护段不提前复用", true, true, false},
    {LockFreeQueueTestReservation, "扩容预留并发", "并发预留和发布增长块", "容量和预留峰值准确", true, false, false},
    {LockFreeQueueTestShrink, "动态多批缩容", "控制时钟并反复缩容", "只释放满足条件的空闲块", true, false, true},
    {LockFreeQueueTestInterleavings, "池保护及缩容竞争", "保护转移和块摘除交错", "不漏保护且各流有序", true, true, false},
    {LockFreeQueueTestBacklog, "大积压 pop 延迟", "四种积压逐项消费", "顺序正确且延迟样本数准确", false, true, false},
    {LockFreeQueueTestFourHeaders, "四库头文件兼容", "同一单元实例化四库", "能编译并完成基本操作", false, false, false},
    {LockFreeQueueTestRetired24, "保留编号", "保留编号", "不执行", false, false, false},
    {LockFreeQueueTestSteady, "持续有界压力", "固定池八路持续收发", "线程收尾且数据和容量准确", true, true, false},
    {LockFreeQueueTestCache, "缓存上限及共享组压力", "多路领取和归还", "缓存计入上限且无重复", true, true, false},
    {LockFreeQueueTestCachePause, "缓存转交和小预算维护", "暂停增长并转交缓存", "小预算可推进且不误报满池", true, false, false},
    {LockFreeQueueTestCounters, "模计数及回绕观察", "计数回绕与跨登记归还", "统计落点和静止积压正确", true, true, false},
    {LockFreeQueueTestPublicationOrder, "恢复生产者后的发布顺序", "分别在发布前后暂停", "严格按成功发布顺序消费", true, false, false},
    {LockFreeQueueTestRingReuse, "发布段复用及序号耗尽", "复用发布段并耗尽代次", "拒绝回绕且重建可恢复", true, false, false},
    {LockFreeQueueTestRingCachedBatches, "批量空闲缓存及接手", "暂停持有并转交空闲批次", "活跃缓存不被抢占且归还精确", true, false, false},
    {LockFreeQueueTestRingContracts, "固定池载荷及策略切换", "固定动态池切换策略", "错误优先级和载荷契约一致", true, false, true},
    {LockFreeQueueTestProducerPerformance, "生产者独立基准", "仅计入队再逐项取回", "顺序正确且分离生产计时", false, true, false},
    {LockFreeQueueTestProducerLease, "生产者上下文及租约转交", "重复绑定和少量额度归还", "租约不丢失且剩余额度可共享", true, false, true},
    {LockFreeQueueTestRegisteredPerformance, "生产者上下文性能", "绑定生产者分别投递和收发", "模式匹配且工作量完整", false, true, false},
    {LockFreeQueueTestBoundSteady, "上下文持续有界压力", "独占上下文有界收发", "顺序正确且释放后无残留", true, true, false},
    {LockFreeQueueTestGrowthTransitions, "初始块及动态增长", "并发观察和跨块复用", "无撕裂且发布顺序准确", true, true, false},
    {LockFreeQueueTestPoolPerformance, "全容量生命周期性能", "不同策略扩缩及满池并发", "容量准确且单列维护代价", false, true, false},
    {LockFreeQueueTestMaintenanceBounds, "空返回及维护工作上限", "极端预算和空轮询", "工作量有界且可见新发布", true, false, true},
    {LockFreeQueueTestWavePerformance, "750节点峰谷并发及正常维护", "峰谷交替收发和维护", "积压与实际操作量相符", false, true, false},
    {LockFreeQueueTestRetryContention, "普通入队持续重试竞争", "持续注入领取竞争", "普通提交自行重试", true, false, true},
    {LockFreeQueueTestRegistrationProgress, "登记槽占满时明确结束", "占满登记后再申请", "明确拒绝且释放后恢复", true, false, false},
    {LockFreeQueueTestCacheResourceProgress, "活跃缓存占额时明确结束", "活跃缓存占满可用额度", "不夺取活跃缓存且归还后可用", true, false, false},
    {LockFreeQueueTestCooperativeProgress, "生产消费调度让步及错误码", "记录生产消费让步", "按配置让步且错误码准确", true, false, true},
    {LockFreeQueueTestBusyContract, "Busy竞争与空间不足分离", "竞争和满池交替", "仅尝试接口竞争可返回忙", true, false, true},
    {LockFreeQueueTestSharedPtrPerformance, "2000万预建shared_ptr及充足池", "预建共享载荷并同时收发", "全量有序且两端计时真实重叠", false, true, false},
    {LockFreeQueueTestRetryContract, "独立重试开关及容量退避", "切换重试开关并释放单槽", "按配置等待或拒绝且不重复提交", true, false, true},
    {LockFreeQueueTestConsumerYield, "消费者协作间隔及整批结算", "切换消费间隔和批量", "按实际消费量结算让步", true, false, true},
    {LockFreeQueueTestEntrySpan, "长Entry前缀边界及额度复用", "跨段预算和额度归还", "前缀有界且额度可复用", true, false, true},
    {LockFreeQueueTestConfiguration, "初始化前参数、回滚与换代", "设置参数并提交非法值", "默认值和覆盖值生效且拒绝不污染状态", true, false, true}
};

/** 校验编号、执行入口及中文登记信息
@return 所有编号完整、有序且无重复
*/
static inline bool LockFreeQueueRegistryValid()
{
    const size_t count = sizeof(g_lockFreeQueueCases) / sizeof(g_lockFreeQueueCases[0]);
    for (size_t i = 0; i < count; ++i)
    {
        const LockFreeQueueTestCase& item = g_lockFreeQueueCases[i];
        const bool separate = item.id == LockFreeQueueTestPerformance || item.id == LockFreeQueueTestNotification ||
            item.id == LockFreeQueueTestBacklog || item.id == LockFreeQueueTestFourHeaders ||
            item.id == LockFreeQueueTestProducerPerformance || item.id == LockFreeQueueTestRegisteredPerformance ||
            item.id == LockFreeQueueTestPoolPerformance || item.id == LockFreeQueueTestWavePerformance ||
            item.id == LockFreeQueueTestSharedPtrPerformance || item.id == LockFreeQueueTestRetired24;
        if (static_cast<size_t>(item.id) != i + 1 || item.core == separate || (item.singleThread && !item.core) ||
            !item.name || !*item.name || !item.scenario || !*item.scenario || !item.expected || !*item.expected)
        {
            return false;
        }
    }
    return count == LockFreeQueueTestConfiguration;
}

/** 核心执行器与宿主共享压力分类
@param [in] id 正式用例编号
@return 压力用例返回 true
*/
static inline bool LockFreeQueuePressure(int32_t id)
{
    return id >= 1 && id <= LockFreeQueueTestConfiguration && g_lockFreeQueueCases[id - 1].pressure;
}

/** 展开显式编号或闭区间，宿主与核心程序共享相同的退役编号语义
@param [in] text 逗号分隔的十进制编号或范围
@param [out] retired 可选，记录有效清单中是否包含已删除的 24
@return 升序去重后的有效编号，格式错误、越界或全为退役编号时返回空集合
*/
inline std::set<int32_t> LockFreeQueueSelectCases(const std::string& text, bool* retired = nullptr)
{
    std::set<int32_t> ids;
    size_t pos = 0;
    while (pos < text.size())
    {
        int32_t first = 0, last = 0;
        for (int bound = 0; bound < 2; ++bound)
        {
            if (pos >= text.size() || text[pos] < '1' || text[pos] > '9')
            {
                return std::set<int32_t>();
            }
            last = 0;
            while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9')
            {
                last = last * 10 + text[pos++] - '0';
                if (last > LockFreeQueueTestConfiguration)
                {
                    return std::set<int32_t>();
                }
            }
            if (bound == 0)
            {
                first = last;
                if (pos >= text.size() || text[pos] != '-')
                {
                    break;
                }
                ++pos;
            }
        }
        if (first > last || (pos < text.size() && (text[pos++] != ',' || pos == text.size())))
        {
            return std::set<int32_t>();
        }
        for (int32_t id = first; id <= last; ++id)
        {
            ids.insert(id);
        }
    }
    const bool skipped = ids.erase(LockFreeQueueTestRetired24) != 0;
    if (retired)
    {
        *retired = skipped;
    }
    if (skipped && !retired)
    {
        std::cerr << "SKIP retired id=24" << std::endl;
    }
    return ids;
}

// 每个独立样本流各持有一份，空读重试沿用同一序号和采样位置。
class LockFreeQueueLatencySampler
{
public:
    /** 创建采样游标
    @param [in] total 本轮本流总项数，不含空读和竞争重试
    @param [in] stream 可复现的流编号，零用于消费，生产按轮次、线程错开位置
    */
    explicit LockFreeQueueLatencySampler(size_t total, size_t stream = 0)
        : m_total(total), m_seed(20261104u + static_cast<uint32_t>(stream) * 0x9e3779b9u), m_selected(SIZE_MAX) {}

    /** 每 64 项计算一次固定种子位置，尾组也取一个样本
    @param [in] index 从零开始的流内序号，必须小于本流总项数
    @return 是否对这一项计时
    */
    bool selected(size_t index)
    {
        const size_t group = index / 64;
        if (m_selected / 64 != group)
        {
            const size_t begin = group * 64;
            const size_t remaining = m_total - begin;
            uint32_t hash = static_cast<uint32_t>(group) + m_seed;
            hash = (hash ^ (hash >> 16)) * 0x7feb352du;
            hash = (hash ^ (hash >> 15)) * 0x846ca68bu;
            hash ^= hash >> 16;
            m_selected = begin + (remaining >= 64 ? hash % 64 : hash % remaining);
        }
        return index == m_selected;
    }

private:
    // 流的固定样本范围
    const size_t m_total;
    // 流内固定种子，跨队列变体保持一致
    const uint32_t m_seed;
    // 已计算组的采样序号，初始值在测试规模之外
    size_t m_selected;
};

/** 计算同一计数器的有效差值，避免采样失败导致无符号回绕
@param [in] before 起点读数，UINT64_MAX 表示不可用
@param [in] after 终点读数，采用相同单位和失败标记
@return 有效差值，读数失败或回退时为 UINT64_MAX
*/
inline uint64_t LockFreeQueueCpuDelta(uint64_t before, uint64_t after)
{
    return after == UINT64_MAX || after < before ? UINT64_MAX : after - before;
}

/** 计时结束后格式化进程 CPU 指标
@param [in] elapsed CPU 纳秒数，UINT64_MAX 表示未取得数据
@return 可用时输出实际耗时，否则只声明指标缺失
*/
inline std::string LockFreeQueueCpuField(uint64_t elapsed)
{
    return elapsed == UINT64_MAX ? " cpu_metrics_available=0" : " cpu_ns=" + std::to_string(elapsed);
}

/** 给每个计时窗口标记分配统计状态，仅在实际计数时给出数值
@param [in] disabled 是否关闭计数
@param [in] calls 当前窗口内的分配次数
@param [in] bytes 当前窗口内的分配字节数
@return 计时结束后追加到结果行的字段
*/
inline std::string LockFreeQueueAllocationFields(bool disabled, uint64_t calls, uint64_t bytes)
{
    return disabled ? " allocation_tracking=disabled" :
        " allocation_tracking=enabled allocations=" + std::to_string(calls) + " allocated_bytes=" + std::to_string(bytes);
}

/** 输出测试模块自身的 ABI、构建配置及线程能力，供宿主核对混装产物
*/
inline void LockFreeQueueReportTarget()
{
    std::cout << "TARGET pointer_bytes=" << sizeof(void*) << " config="
#ifdef LFQ_BUILD_CONFIG
        << LFQ_BUILD_CONFIG
#elif defined(_DEBUG)
        << "Debug"
#elif defined(NDEBUG)
        << "Release"
#else
        << "Unspecified"
#endif
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
        << " threads=0"
#else
        << " threads=1"
#endif
        << std::endl;
}