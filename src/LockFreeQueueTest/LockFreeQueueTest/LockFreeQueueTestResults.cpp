#include "LockFreeQueueTestResults.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>

LockFreeQueueTestMetrics::LockFreeQueueTestMetrics() :
m_samples(0)
{

}

double LockFreeQueueTestResults::whole(const Json::Value& values, const char* key, double maximum)
{
    const double value = number(values, key, false);
    if (value != std::floor(value) || value > maximum)
    {
        throw std::runtime_error(std::string("Invalid evidence integer: ") + key);
    }
    return value;
}

double LockFreeQueueTestResults::number(const Json::Value& values, const char* key, bool positive)
{
    if (!values[key].isNumeric() || !std::isfinite(values[key].asDouble()) ||
        (positive ? values[key].asDouble() <= 0 : values[key].asDouble() < 0))
    {
        throw std::runtime_error(std::string("Missing/invalid evidence number: ") + key);
    }
    return values[key].asDouble();
}

std::map<std::string, double> LockFreeQueueTestResults::scenarios(const std::string& suite, bool reference, bool common, bool checkRejection)
{
    typedef LockFreeQueueTestTool IO;
    std::map<std::string, double> expected;
    if (suite == "35" || suite == "40")
    {
        for (int32_t p = 1; p <= 16; p *= 2)
        {
            if (suite == "35")
            {
                expected["producer" + IO::integer(p)] = 4000000;
                expected["mpsc" + IO::integer(p)] = 1000000;
            }
            else
            {
                expected["wave750_t0_p" + IO::integer(p)] = 1182148;
                expected["wave750_t8_p" + IO::integer(p)] = 1182148;
            }
        }
    }
    else if (suite == "38")
    {
        const char* names[] = {"default_zero", "default_positive", "finite_fixed_zero",
            "finite_fixed_positive", "finite_proportional", "shrink_regrow_zero", "shrink_regrow_positive"};
        for (size_t i = 0; i < 7; ++i)
        {
            for (int32_t cycle = 0; cycle < (i >= 5 ? 8 : 4); ++cycle)
            {
                expected[std::string(names[i]) + (i >= 5 || cycle == 0 ? ".growth#" : ".reuse#") +
                    IO::integer(cycle)] = i < 2 ? 32768 : 4095;
            }
        }
        for (int32_t p = 1; p <= 16; p *= 4)
        {
            expected["bounded0_p" + IO::integer(p) + ".pressure#0"] = 200000;
            expected["bounded1_p" + IO::integer(p) + ".pressure#0"] = 200000;
        }
    }
    else if (suite == "extra")
    {
        expected["burst1"] = 2000000;
        expected["burst4096"] = 1048576;
        expected["burst65536"] = 1048576;
        const char* names[] = {"size_empty", "empty_empty", "pop_empty", "size_one", "push_pop_empty_cycle"};
        const int32_t records[] = {1, 16, 128};
        for (size_t i = 0; common && i < 5; ++i)
        {
            for (size_t r = 0; r < (reference ? 1u : 3u); ++r)
            {
                expected[std::string(names[i]) + "_r" + IO::integer(reference ? 0 : records[r])] = i == 4 ? 10000 : 20000000;
            }
        }
        if (common)
        {
            expected["default_construct_destroy"] = 2000;
            expected["configured_destroy_init"] = 2000;
            expected["clear_65536"] = 65536;
            expected["destroy_65536"] = 65536;
            if (!reference)
            {
                expected["context_acquire_release"] = 5000000;
            }
        }
        expected["payload_inline256"] = 262144;
        expected["payload_string64"] = 262144;
        expected["payload_string1024"] = 131072;
        expected["payload_string16384"] = 8192;
        expected["payload_shared256kb"] = 262144;
        if (!reference && checkRejection)
        {
            expected["full_pool_failure"] = 10000;
        }
    }
    else
    {
        throw std::runtime_error("Unknown performance suite");
    }
    return expected;
}

Json::Value LockFreeQueueTestResults::fields(const std::string& line)
{
    Json::Value result;
    std::istringstream stream(line);
    std::string token;
    while (stream >> token)
    {
        size_t pos = token.find('=');
        if (pos == std::string::npos)
        {
            continue;
        }
        std::string key = token.substr(0, pos), value = token.substr(pos + 1);
        if (result.isMember(key))
        {
            throw std::runtime_error("Duplicate evidence field: " + key);
        }
        std::string special = value;
        for (size_t i = 0; i < special.size(); ++i)
        {
            if (special[i] >= 'A' && special[i] <= 'Z')
            {
                special[i] += 'a' - 'A';
            }
        }
        if (special == "nan" || special == "inf" || special == "+inf" || special == "-inf" || special == "infinity")
        {
            throw std::runtime_error("Nonfinite evidence number: " + line);
        }
        // 保留原始十进制拼写的判定。微小尾数经 strtod 舍入后可能与合法整数相同。
        const bool decimal = !value.empty() && value.find_first_not_of("0123456789") == std::string::npos;
        if (!decimal && (key == "id" || key == "executed" || key == "failed" ||
            (key == "case" && (line.compare(0, 6, "SETUP ") == 0 || line.compare(0, 7, "RESULT ") == 0))))
        {
            throw std::runtime_error("Malformed case number or count: " + key);
        }
        char* end = nullptr;
        double number = std::strtod(value.c_str(), &end);
        if (!value.empty() && end == value.c_str() + value.size())
        {
            // 计数、容量、编号和纳秒原始样本由整数输出。只有速率、均值、秒和毫秒读数可为浮点数。
            const bool signedPriority = key == "priority" && value.size() > 1 && value[0] == '-' &&
                value.find_first_not_of("0123456789", 1) == std::string::npos;
            if (!decimal && !signedPriority && !(key == "finite_limit" && value == "-1") &&
                key != "items_per_second" && key != "producer_items_per_second" && key != "consumer_items_per_second" &&
                key != "producer_seconds" && key != "consumer_seconds" && key != "first_pop_seconds" &&
                key != "ns_per_operation" && key != "median_ns" && key != "q1_ns" && key != "q3_ns" &&
                key != "cpu_ms" && key != "cpu_milliseconds" && key != "active_ms" && key != "drain_ms" &&
                key != "max_cpu_gap_ms" && key != "sampled_progress_gap_ms" && key != "sampled_cpu_gap_ms")
            {
                throw std::runtime_error("Malformed integer field: " + key);
            }
            if (!std::isfinite(number))
            {
                throw std::runtime_error("Nonfinite evidence number: " + line);
            }
            result[key] = number;
        }
        else
        {
            result[key] = value;
        }
    }
    return result;
}

bool LockFreeQueueTestResults::diagnostic(const Json::Value& meta)
{
    // 未绑定变体只作 ID 35 的参照，不能证明绑定生产者路径已经执行。
    return (meta["kind"] == "performance" && (meta["reference"].asBool() ||
        (meta["suite"] == "35" && meta["expected_variant"].asInt() < 3))) ||
        (meta["kind"] == "shared-ptr" && meta["items"].asDouble() != 20000000);
}

Json::Value LockFreeQueueTestResults::parse(const std::string& text, const Json::Value& meta, int32_t code, double childSeconds)
{
    typedef LockFreeQueueTestTool IO;
    std::string kind = meta["kind"].asString();
    Json::Value output;
    const char* tables[] = {"samples", "latencies", "resources", "pools", "maintenance", "lanes", "cases"};
    for (size_t i = 0; i < sizeof(tables) / sizeof(tables[0]); ++i)
    {
        output[tables[i]] = Json::Value(Json::arrayValue);
    }
    // 构建日志可以包含任意环境变量与编译器文本，产物完整性由宿主另行核对。
    if (kind == "build")
    {
        if (code != 0)
        {
            throw std::runtime_error("Build process failed");
        }
        return output;
    }
    std::vector<std::string> lines = IO::split(IO::plain(text), '\n');
    std::string currentCase;
    Json::Value cycle;
    int32_t high = -1, verification = 0, waveStages = 0;
    bool pass = false, sawNotification = false, targetSeen = false;
    const std::string cpuPlan = meta["expected_cpu_plan"].asString();
    bool affinitySeen = false;
    size_t completions = 0;
    std::map<std::string, std::set<size_t>> sharedLanes;
    std::set<int32_t> passed;
    bool reference = meta["reference"].asBool();
    std::string suite = meta["suite"].asString(), profile = meta["profile"].asString();
    bool sufficient = profile == "fixed" || profile == "dynamic" || profile == "grown_reuse";
    const int32_t measurement = kind == "core" && meta["ids"].size() == 1 ? meta["ids"][0u].asInt() : 0;
    const bool coreMeasurement = measurement == 5 || measurement == 22 || measurement == 33 || measurement == 35;
    const bool supplemental = kind == "performance" && suite == "extra";
    const bool common = supplemental && meta.get("include_common", true).asBool();
    const bool backlog = measurement == 22 || common;
    // 每个快照只能匹配所属的场景、周期与阶段，不能用其他周期的重复记录补齐。
    std::set<std::string> resources;
    if (coreMeasurement || suite == "35")
    {
        resources.insert("/before");
        resources.insert("/after_destroy");
    }
    else if (supplemental)
    {
        resources.insert("/before_extra");
        resources.insert("/after_extra");
        if (common)
        {
            resources.insert("clear_65536/before_clear_65536");
            resources.insert("clear_65536/after_clear_65536");
        }
    }
    double measuredGrows = 0, policyGrows = 0, fullBytes = 0, fullAllocations = 0;
    // 独立计时按执行顺序相加。已包含在其他计时内的采样不重复累加。
    double minimumSeconds = 0;
    double minimumCalls = 0, countedPoolCalls = 0;
    std::string previousPolicy;
    int32_t previousCycle = -1;
    std::map<std::string, size_t> requiredLatencies;
    std::map<std::string, size_t> requiredRows;
    if (measurement == 5 || measurement == 33 || measurement == 35)
    {
        if (measurement == 5)
        {
            requiredRows["BURST1"] = 200000;
            requiredRows["BURST4096"] = 122880;
        }
        for (size_t p = 1; p <= 8; p *= 2)
        {
            const std::string count = IO::integer(p);
            if (measurement != 33)
            {
                requiredRows[(measurement == 5 ? "MPSC" : "REGISTERED_MPSC") + count] = 50000 * p;
            }
            if (measurement != 5)
            {
                requiredRows[(measurement == 33 ? "PRODUCERS_ONLY" : "REGISTERED_PRODUCERS") + count] = 250000 * p;
            }
        }
    }
    const bool probes = (common && meta.get("include_probes", true).asBool()) ||
        (measurement == 5 && !meta["preallocated"].asBool() && !meta["counted"].asBool());
    bool expectShrink = !reference && probes;
    if (probes)
    {
        if (!reference)
        {
            requiredLatencies["growth_allocate_publish"] = 50;
            requiredLatencies["full_pool_reject"] = 50;
            requiredLatencies["shrink_detach_free_budget256"] = 50;
        }
        requiredLatencies["direct_destroy_256kb_payload"] = 64;
        requiredLatencies["pop_destroy_256kb_payload"] = 64;
    }
    bool needsEnvironment = coreMeasurement || suite == "35";
    const bool prepared = measurement == 33 || measurement == 35 || (measurement == 5 && meta["preallocated"].asBool());
    std::map<std::string, double> pendingPools;
    std::map<std::string, size_t> snapshots;
    std::set<std::string> configured;
    double previousGrows = 0, largestCapacity = 0, lastCapacity = 0;
    size_t waveStep = 0;
    bool clippedGrowth = false;
    bool preallocated = false;
    double steadyNs = 0, poolCapacity = 0, baselineCalls = 0, preparedBytes = 0;
    const bool timed = meta.isMember("steady_seconds");
    const bool traceCore = kind == "core" && (timed || meta["require_summary"].asBool());
    int32_t started = 0, pendingReturn = 0;
    double pushWindow = 0, popWindow = 0, pushLanes = 1;
    /** 按采样程序的下标计算所有样本合计耗时下界
    @param [in] sample 当前非空延迟记录
    @return 已知分位数所能证明的最少纳秒数
    */
    const auto minimumLatency = [](const Json::Value& sample) -> double
    {
        const size_t count = static_cast<size_t>(whole(sample, "samples", 4000000));
        if (!count)
        {
            throw std::runtime_error("Empty latency distribution");
        }
        const size_t last = count - 1;
        const size_t ranks[] = {last / 2, last * 95 / 100, last * 99 / 100, last};
        const char* keys[] = {"p50_ns", "p95_ns", "p99_ns", "max_ns"};
        double previous = 0, total = 0;
        for (size_t i = 0; i < 4; ++i)
        {
            const double value = whole(sample, keys[i], 9007199254740991.0);
            if (value < previous || (i && ranks[i] == ranks[i - 1] && value != previous))
            {
                throw std::runtime_error("Inconsistent latency ranks");
            }
            total += value * (i == 3 ? size_t(1) : ranks[i + 1] - ranks[i]);
            previous = value;
        }
        return total;
    };
    size_t progressRows = 0, stage = 0;
    const char* progressStages[] = {"initialized", "pushed", "popped", "empty", "reconfigured", "rejected", "recovered"};
    const size_t stageCount = sizeof(progressStages) / sizeof(progressStages[0]);
    double progressNs = 0;
    const bool cancelling = timed && code == 3;
    bool drained = false;
    const bool benchmarkProbe = kind == "cli" && meta.get("benchmark_cli", false).asBool();
    const bool ordinaryPair = measurement == 25 || measurement == 36;
    const int32_t windows = ordinaryPair && timed ? 1 :
        (ordinaryPair || measurement == 18 || measurement == 37 ? 2 : 0);
    int32_t completedWindows = 0;
    double retained = 0, sampleNs = -1, sampleReceived = 0, sampleAllocations = 2, lastEmptyNs = -1;
    size_t sampleCount = 0;
    double scenarioSlots = 0, initialGrows = 0;
    bool scenarioPrepared = false;
    Json::Value shortWarm;
    bool expectCalibration = false;
    // 独立测量与完整基准均按实际启用的分配跟踪模式核验计数。
    const auto checkAllocations = [](const Json::Value& fields, bool enabled)
    {
        if (fields.isMember("cpu_ns"))
        {
            whole(fields, "cpu_ns", 9007199254740991.0);
        }
        else if (!fields.isMember("cpu_metrics_available"))
        {
            throw std::runtime_error("Missing CPU counter or availability marker");
        }
        if (fields["allocation_tracking"].asString() != (enabled ? "enabled" : "disabled") ||
            (!enabled && (fields.isMember("allocations") || fields.isMember("allocated_bytes"))))
        {
            throw std::runtime_error("Allocation tracking differs from the requested pass");
        }
        if (enabled)
        {
            const double calls = whole(fields, "allocations", 9007199254740991.0);
            const double bytes = whole(fields, "allocated_bytes", 9007199254740991.0);
            if (calls == 0 && bytes != 0)
            {
                throw std::runtime_error("Allocated bytes without allocation calls");
            }
        }
    };
    std::set<int32_t> remainingBacklogs;
    if (backlog)
    {
        remainingBacklogs = {1, 1024, 65536, 262144};
    }
    int32_t pendingCount = 0;
    double firstPop = 0;
    std::set<std::string> measured, verified, stages, shrunk, reclaimed;
    std::map<std::string, double> expected = kind == "performance" ?
        scenarios(suite, reference, common, meta.get("include_rejection", true).asBool()) :
        std::map<std::string, double>();
    if (!meta.get("include_constructor", true).asBool())
    {
        expected.erase("default_construct_destroy");
    }
    if (measurement == 5)
    {
        for (const auto& item : requiredRows)
        {
            resources.insert(item.first + (item.first.find("BURST") == 0 ? "/drained" : "/joined"));
        }
    }
    for (const auto& item : expected)
    {
        const std::string& name = item.first;
        if (suite == "35")
        {
            resources.insert(name + (name.find("producer") == 0 ? "/timed_filled" : "/timed_drained"));
            resources.insert(name + "/after_validation");
        }
        else if (suite == "38")
        {
            resources.insert(name + (name.find("bounded") == 0 ? "/bounded_after_join" : "/policy_drained"));
            if (!reference && name.find("shrink_regrow_") == 0)
            {
                resources.insert(name + "/policy_after_shrink");
            }
        }
        else if (suite == "40")
        {
            resources.insert(name + "/wave_before");
            resources.insert(name + "/wave_after");
        }
        else if (supplemental && name.find("burst") == 0)
        {
            resources.insert(name + "/drained");
        }
    }
    for (size_t i = 0; i < lines.size(); ++i)
    {
        const std::string& line = lines[i];
        const size_t head = line.find_first_not_of(" \t\r");
        if (head == std::string::npos)
        {
            continue;
        }
        const size_t end = line.find_first_of(" \t\r", head);
        const std::string tag = line.substr(head, end - head);
        if (pendingReturn || tag == "case")
        {
            if (!pendingReturn || line != "case " + IO::integer(pendingReturn) + " returned 0")
            {
                throw std::runtime_error("PlatformTest result differs from case completion");
            }
            pendingReturn = 0;
            continue;
        }
        if (drained || tag == "MPSC_INCOMPLETE" || (kind == "cli" &&
            (!benchmarkProbe || (tag != "TARGET" && tag != "AFFINITY" && tag != "BENCH"))))
        {
            throw std::runtime_error("Unexpected output in " + kind + ": " + line);
        }
        if (tag == "CANCELLED")
        {
            if (!cancelling || !started || started != measurement || completedWindows != 1 ||
                line != "CANCELLED id=" + IO::integer(started) + " drained=1")
            {
                throw std::runtime_error("Invalid stress cancellation");
            }
            drained = true;
            continue;
        }
        if (tag == "PROGRESS_STAGE")
        {
            if (started != 44 || stage >= stageCount || line != std::string("PROGRESS_STAGE ") + progressStages[stage])
            {
                throw std::runtime_error("Unexpected progress stage");
            }
            ++stage;
            continue;
        }
        if (pass && (kind == "performance" || (kind == "core" && !traceCore)))
        {
            throw std::runtime_error("Benchmark PASS must follow all measurements");
        }
        if ((tag == "FAIL" || tag == "CHECK_FAIL" || tag == "HARNESS_FAIL" || tag == "EXCEPTION") &&
            kind != "cli")
        {
            throw std::runtime_error("Workload reported failure: " + line);
        }
        if ((head != 0 || (end < line.size() && line[end] == '\t')) &&
            (tag == "PASS" || tag == "SUMMARY" || tag == "TARGET" || (traceCore && tag == "BEGIN")))
        {
            throw std::runtime_error("Malformed completion record");
        }
        if (tag == "AFFINITY")
        {
            // 保留计划的原始拼写。首个 CPU 的输出是无前导零的十进制。
            const std::string first = cpuPlan.substr(0, cpuPlan.find(','));
            const size_t digit = first.find_first_not_of('0');
            const std::string cpu = digit == std::string::npos ? "0" : first.substr(digit);
            if (cpuPlan.empty() || affinitySeen || line != "AFFINITY plan=" + cpuPlan + " consumer=" + cpu + " valid=1")
            {
                throw std::runtime_error("Wrong or duplicate CPU plan confirmation");
            }
            affinitySeen = true;
            continue;
        }
        // 显式区分各套件独有的记录，避免把其他任务的结果当作普通输出略过。
        if (((tag == "EXTRA" || tag == "OBSERVER" || tag == "BURST_BEGIN" || tag == "REJECTION" ||
                tag == "REGISTRATION" || tag == "POOL_PATHS") && !supplemental) ||
            ((tag == "LATENCY" || tag == "RESOURCE") && kind != "performance" && !coreMeasurement) ||
            ((tag == "BEGIN" || tag == "SUMMARY") && !traceCore) ||
            (tag == "PRODUCERS_ONLY" && measurement != 33) ||
            ((tag == "SCENARIO" || tag == "REGISTERED_PRODUCERS" || tag == "REGISTERED_MPSC") &&
                measurement != 35 && suite != "35") ||
            (tag == "MPSC" && measurement != 5 && !traceCore) ||
            (tag == "PREALLOC_VERIFY" && !prepared) ||
            (tag == "PREPARED" && !prepared && suite != "35" && !supplemental) ||
            (tag == "POOL_VERIFY" && suite != "35" && !supplemental) ||
            (tag == "MAINTENANCE" && suite != "38") ||
            (tag == "LANE" && kind != "scheduling" && kind != "shared-ptr") ||
            (tag == "SCHEDULE" && kind != "scheduling") ||
            ((tag == "POLICY" || tag == "POLICY_RESULT" || tag == "POLICY_POOL") && suite != "38") ||
            ((tag == "WAVE" || tag == "WAVE_RESULT" || tag == "WAVE_STAGE") && suite != "40") ||
            ((tag == "SETUP" || tag == "RESULT") && kind != "shared-ptr") ||
            (tag == "BENCH" && kind != "performance" && !benchmarkProbe) ||
            ((tag == "STEADY" || tag == "STEADY_SAMPLE" || tag == "NOTIFICATION") && kind != "core"))
        {
            throw std::runtime_error("Record outside selected suite: " + tag);
        }
        Json::Value values = fields(line), row;
        // 校准运行在空读主循环之后。9 个原始读数按 PlatformTest 输出的精度复算四分位数。
        if (expectCalibration || tag == "[BENCH]")
        {
            if (!expectCalibration || line.find("[BENCH] pop_empty ") != 0 || values.size() != 7 ||
                !whole(values, "iterations", UINT32_MAX) || whole(values, "ops_per_iteration", 1) != 1 ||
                whole(values, "checksum", 0) != 0 || !values["samples_ns"].isString())
            {
                throw std::runtime_error("Missing or unexpected empty-pop calibration");
            }
            const std::vector<std::string> fieldsNs = IO::split(values["samples_ns"].asString(), ',');
            std::vector<double> times;
            for (const auto& value : fieldsNs)
            {
                char* tail = nullptr;
                const double ns = std::strtod(value.c_str(), &tail);
                if (value.empty() || tail != value.c_str() + value.size() || !std::isfinite(ns) || ns < 0)
                {
                    throw std::runtime_error("Malformed calibration sample");
                }
                // 每次操作的纳秒数只打印三位小数，按下界还原九次批量测量。
                minimumSeconds += (std::max)(0.0, ns - 0.0005) * values["iterations"].asDouble() * 1e-9;
                times.push_back(ns);
            }
            std::sort(times.begin(), times.end());
            if (times.size() != 9 || times[2] != number(values, "q1_ns", false) ||
                times[4] != number(values, "median_ns", false) || times[6] != number(values, "q3_ns", false))
            {
                throw std::runtime_error("Inconsistent empty-pop calibration");
            }
            // 校准在普通计时行之前独立处理，必须沿用本轮平台、配置和变体。
            row = meta;
            row["case"] = currentCase;
            row["operation"] = "pop_empty_calibration";
            row["samples"] = 9;
            row["samples_ns"] = values["samples_ns"];
            row["iterations"] = values["iterations"];
            row["q1_ns"] = times[2];
            row["median_ns"] = times[4];
            row["q3_ns"] = times[6];
            output["latencies"].append(row);
            expectCalibration = false;
            continue;
        }
        // 观察、生命周期、登记及积压用例在准备完成后才输出操作名。
        // 只在对应操作到达时消费这条证据，不让上一场景的准备记录跨段复用。
        if (supplemental && tag == "PREPARED" && !scenarioSlots)
        {
            if (!common || !shortWarm.isNull() || whole(values, "valid", 1) != 1)
            {
                throw std::runtime_error("Unexpected extra warm-up");
            }
            shortWarm = values;
            continue;
        }
        if (supplemental && (tag == "EXTRA" || tag == "OBSERVER" || tag == "BACKLOG" || tag == "BURST_BEGIN"))
        {
            const std::string op = tag == "EXTRA" ? values["operation"].asString() : "";
            const double slots = tag == "BACKLOG" ? whole(values, "count", 262144) :
                (op == "clear_65536" ? 65536 : (tag == "OBSERVER" || op == "configured_destroy_init" ||
                    op == "context_acquire_release" ? 63 : 0));
            if (slots)
            {
                const double warm = profile == "default" ? (std::min)(63.0, slots) : slots;
                if (!common || whole(shortWarm, reference ? "baseline_warm_items" : "warm", 262144) != warm ||
                    (!reference && (whole(shortWarm, "capacity", 262145) != (sufficient ? slots + 1 : 64) ||
                        whole(shortWarm, "grow_count", 0) || whole(shortWarm, "allocation_calls", 9e15) < 2 ||
                        !whole(shortWarm, "retained_bytes", 9e15))))
                {
                    throw std::runtime_error("Wrong common workload warm-up");
                }
                shortWarm = Json::Value();
            }
            else if (!shortWarm.isNull())
            {
                throw std::runtime_error("Unmatched extra warm-up");
            }
            expectCalibration = op == "pop_empty" && !meta["counted"].asBool();
        }
        if (tag == "ENV" && values.isMember("allocation_tracking"))
        {
            const bool counted = measurement != 22 && meta["counted"].asBool();
            const double pointer = whole(values, "pointer_bytes", 8);
            if (!needsEnvironment || values["allocation_tracking"].asString() != (counted ? "enabled" : "disabled") ||
                (pointer != 4 && pointer != 8) || (meta.isMember("arch") && pointer != (meta["arch"] == "x64" ? 8 : 4)) ||
                !whole(values, "queue_object_bytes", 9e15) || whole(values, "seed", 20261104) != 20261104 ||
                values["implementation"].asString() != (reference ? "std_list_mutex" : "current") ||
                whole(values, "preallocated", 1) != ((prepared || (suite == "35" && sufficient)) ? 1 : 0))
            {
                throw std::runtime_error("Incorrect measurement environment");
            }
            needsEnvironment = false;
            continue;
        }
        if (tag == "TARGET" && meta["require_target"].asBool())
        {
            const std::string arch = meta["arch"].asString();
            if (targetSeen || (arch != "Win32" && arch != "x64") ||
                whole(values, "pointer_bytes", 8) != (arch == "x64" ? 8 : 4) ||
                values["config"] != meta["configuration"] || whole(values, "threads", 1) != 1)
            {
                throw std::runtime_error("Wrong or duplicate Windows target");
            }
            targetSeen = true;
        }
        // 只有实际导出的记录才合入报告。计划字段、派生字段与各类样本的归组字段分别校验。
        const bool producerRow = tag == "MPSC" || tag == "PRODUCERS_ONLY" ||
            tag == "REGISTERED_MPSC" || tag == "REGISTERED_PRODUCERS";
        // 正确性用例也输出 MPSC 进展，只有 ID 5 输出该标签的分项计时。
        const bool pairedTiming = (tag == "MPSC" && measurement == 5) ||
            tag == "REGISTERED_MPSC" || tag == "REGISTERED_PRODUCERS" ||
            (suite == "38" && tag == "POLICY_RESULT" && currentCase.find("bounded") == 0);
        const bool reportRow = producerRow || (tag == "PASS" && kind == "core") || tag == "LANE" || tag == "SCHEDULE" ||
            tag == "RESULT" || tag == "LATENCY" || tag == "RESOURCE" || tag == "MAINTENANCE" ||
            tag == "POLICY_POOL" || tag == "POOL" || tag == "SHRINK" || tag == "WAVE_STAGE" ||
            tag == "EXTRA" || tag == "POLICY_RESULT" || tag == "WAVE_RESULT" || tag == "BURST" || tag == "BACKLOG";
        if (reportRow)
        {
            if (values.isMember("cpu_metrics_available") &&
                (whole(values, "cpu_metrics_available", 1) != 0 || values.isMember("cpu_ns") || values.isMember("cpu_milliseconds")))
            {
                throw std::runtime_error("Inconsistent CPU measurement availability");
            }
            row = meta;
            const std::vector<std::string> keys = values.getMemberNames();
            for (size_t k = 0; k < keys.size(); ++k)
            {
                const std::string& key = keys[k];
                // RESULT、SCHEDULE 重报的请求参数在下方与计划逐项核对。
                const bool schedule = tag == "SCHEDULE" && (key == "mode" || key == "cancelable" ||
                    key == "capacity" || key == "negative_control" || key == "producers");
                const bool shared = tag == "RESULT" && (key == "items" || key == "producers");
                if (schedule || shared)
                {
                    row[key] = values[key];
                    continue;
                }
                if (meta.isMember(key) || key == "phase_group" || key == "exclude_from_concurrent" ||
                    key == "counted" || key == "case_id" || key == "reference" || key == "kind" || key == "version" ||
                    key == "arch" || key == "configuration" || key == "mask" || key == "call" || key == "stalled_lane" ||
                    key == "rate_per_second" || key == "producer_rate_per_second" || key == "consumer_rate_per_second" ||
                    key == "complete_rate_per_second" || key == "dequeue_rate_per_second" || key == "extra_maintenance_ns" ||
                    key == "timed_transfers" || key == "cpu_ns_per_work_unit" || key == "cpu_ns_per_transfer" ||
                    key == "round" || key == "preallocated" || key == "profile" || key == "suite" ||
                    key == "mode" || key == "cancelable" || key == "negative_control" ||
                    (key == "cycle" && tag != "WAVE_STAGE") || (key == "case" && tag != "RESULT") ||
                    (key == "producers" && !producerRow) ||
                    (key == "elapsed_ns" && !producerRow && tag != "PASS" && tag != "BURST" &&
                        tag != "EXTRA" && tag != "POLICY_RESULT" && tag != "WAVE_RESULT" && tag != "MAINTENANCE") ||
                    (key == "items" && !producerRow && tag != "SCHEDULE" && tag != "BURST") ||
                    (key == "items_per_second" && !producerRow && tag != "SCHEDULE" && tag != "BURST" &&
                        tag != "POLICY_RESULT" && tag != "WAVE_RESULT" && tag != "EXTRA") ||
                    (key == "ns_per_operation" && tag != "EXTRA") ||
                    ((key == "p50_ns" || key == "p95_ns" || key == "p99_ns" || key == "max_ns" || key == "samples") &&
                        tag != "LATENCY") ||
                    ((key == "width" || key == "rounds") && tag != "BURST") ||
                    ((key == "timed_pushes" || key == "timed_pops") && tag != "WAVE_RESULT") ||
                    ((key == "producer_elapsed_ns" || key == "consumer_elapsed_ns") && !pairedTiming) ||
                    ((key == "producer_seconds" || key == "consumer_seconds" || key == "first_pop_seconds" ||
                        key == "producer_items_per_second" || key == "consumer_items_per_second") &&
                        (kind != "shared-ptr" || tag != "RESULT")) ||
                    (tag == "POLICY_RESULT" && !pairedTiming && (key == "rejected_retries" ||
                        key == "capacity_rejections" || key == "retry_metrics_available")) ||
                    (key == "first_pop_ns" && !pairedTiming && tag != "BACKLOG") ||
                    ((key == "index" || key == "consumer") && tag != "LANE") ||
                    (key == "capacity" && tag != "POOL" && tag != "POLICY_POOL" && tag != "WAVE_STAGE") ||
                    (key == "phase" && tag != "RESOURCE" && tag != "MAINTENANCE" && tag != "WAVE_STAGE" &&
                        tag != "RESULT" && !(kind == "shared-ptr" && tag == "LANE")) ||
                    (key == "operation" && tag != "LATENCY" && tag != "EXTRA") ||
                    (key == "actual_call" && (tag != "EXTRA" || values["operation"].asString() != "full_pool_failure")))
                {
                    throw std::runtime_error("Unexpected grouping field in " + tag + ": " + key);
                }
                row[key] = values[key];
            }
            if (measurement != 0)
            {
                row["case_id"] = measurement;
            }
        }
        // 一个结果只能使用约定的计数单位，禁止同时携带矛盾的项数和操作数。
        const bool operationRow = tag == "EXTRA" || tag == "POLICY_RESULT" || tag == "WAVE_RESULT";
        if (values.isMember(operationRow ? "items" : "operations"))
        {
            throw std::runtime_error("Unexpected count field for " + tag);
        }
        // 两个入口都要求突发宽度、轮数与实际项数一致，避免错误分组仍能得到合理吞吐。
        if (tag == "BURST" && ((measurement != 5 && !supplemental) ||
            whole(values, "width", 65536) * whole(values, "rounds", 2000000) != whole(values, "items", 2000000)))
        {
            throw std::runtime_error("Inconsistent burst width, rounds or item count");
        }
        // 独立用例和完整基准都要校验起止窗口，防止只改分项时间却保留正确的总吞吐。
        if (pairedTiming)
        {
            number(values, "items_per_second", true);
            const double producer = number(values, "producer_elapsed_ns", true);
            const double consumer = number(values, "consumer_elapsed_ns", tag != "REGISTERED_PRODUCERS");
            if (number(values, "elapsed_ns", true) != (std::max)(producer, consumer) ||
                (tag != "REGISTERED_PRODUCERS" && (std::max)(producer, consumer) >= 30000000000.0) ||
                (tag == "REGISTERED_PRODUCERS" && (consumer != 0 || whole(values, "first_pop_ns", 0) != 0)) ||
                (tag != "REGISTERED_PRODUCERS" && (whole(values, "first_pop_ns", consumer) >= producer)))
            {
                throw std::runtime_error("Inconsistent measurement timing window");
            }
        }
        // 计时行先于它的分位数。分段计时只允许使用所属生产或消费窗口。
        if (pairedTiming || tag == "BURST" || tag == "EXTRA" || tag == "POLICY_RESULT" ||
            tag == "WAVE_RESULT" || tag == "PRODUCERS_ONLY")
        {
            pushWindow = number(values, pairedTiming ? "producer_elapsed_ns" : "elapsed_ns", true);
            popWindow = pairedTiming ? number(values, "consumer_elapsed_ns", false) : pushWindow;
            pushLanes = producerRow ? whole(values, "producers", 16) : 1;
        }
        if (measurement == 5 || measurement == 33 || measurement == 35)
        {
            if (tag == "PREPARED")
            {
                if (!prepared || poolCapacity != 0 || whole(values, "valid", 1) != 1 ||
                    whole(values, "grow_count", 0))
                {
                    throw std::runtime_error("Invalid or duplicate prepared pool");
                }
                poolCapacity = whole(values, "capacity", 2100000);
                baselineCalls = whole(values, "allocation_calls", 9e15);
                preparedBytes = whole(values, "retained_bytes", 9e15);
                if (!preparedBytes || baselineCalls < 2 || whole(values, "reusable", 2100000) + 1 != poolCapacity)
                {
                    throw std::runtime_error("Invalid pool preparation counts");
                }
            }
            if (tag == "PREALLOC_VERIFY")
            {
                if (!poolCapacity || preallocated || whole(values, "capacity", poolCapacity) != poolCapacity ||
                    whole(values, "allocation_before", baselineCalls) != baselineCalls ||
                    whole(values, "allocation_after", baselineCalls) != baselineCalls || whole(values, "allocation_delta", 0) != 0 ||
                    whole(values, "grow_count", 0) != 0 || whole(values, "valid", 1) != 1)
                {
                    throw std::runtime_error("Invalid preallocation evidence");
                }
                preallocated = true;
            }
            if (tag == "BURST" || tag == "MPSC" || tag == "PRODUCERS_ONLY" ||
                tag == "REGISTERED_MPSC" || tag == "REGISTERED_PRODUCERS")
            {
                const size_t width = static_cast<size_t>(whole(values, tag == "BURST" ? "width" : "producers", 4096));
                currentCase = tag + IO::integer(width);
                if (tag != "BURST")
                {
                    whole(values, "rejected_retries", 9e15);
                    const bool registered = tag == "REGISTERED_MPSC" || tag == "REGISTERED_PRODUCERS";
                    if (values.isMember("retry_metrics_available") ||
                        (registered ? whole(values, "capacity_rejections", 0) != 0 : values.isMember("capacity_rejections")))
                    {
                        throw std::runtime_error("Unexpected standalone retry fields");
                    }
                }
                const size_t items = static_cast<size_t>(whole(values, "items", 2000000));
                const bool counted = meta["counted"].asBool();
                checkAllocations(values, counted);
                const size_t slots = tag == "BURST" ? width : items + width * 64;
                if ((prepared && poolCapacity != slots + 1) ||
                    (measurement != 5 && whole(values, "capacity_items", 2100000) != slots) ||
                    !requiredRows.count(currentCase) || requiredRows[currentCase] != items ||
                    preallocated != prepared || (prepared && counted && whole(values, "allocations", 0) != 0) || whole(values, "valid", 1) != 1 ||
                    std::abs(number(values, "items_per_second", true) * number(values, "elapsed_ns", true) / (items * 1e9) - 1) > 0.00001)
                {
                    throw std::runtime_error("Wrong measurement row or throughput");
                }
                requiredRows.erase(currentCase);
                preallocated = false;
                pendingPools[currentCase] = prepared ? poolCapacity : 0;
                poolCapacity = 0;
                const size_t lanes = tag == "BURST" ? 1 : width;
                requiredLatencies[currentCase + "/push"] = lanes * ((items / lanes + 63) / 64);
                if (tag == "BURST" || tag == "MPSC" || tag == "REGISTERED_MPSC")
                {
                    requiredLatencies[currentCase + "/pop"] = tag == "BURST" ?
                        requiredLatencies[currentCase + "/push"] : (items + 63) / 64;
                }
                row["case"] = currentCase;
                output["samples"].append(row);
            }
        }
        if (!backlog && tag == "BACKLOG")
        {
            throw std::runtime_error("Unexpected backlog measurement");
        }
        if (backlog && tag == "BACKLOG")
        {
            const int32_t count = static_cast<int32_t>(whole(values, "count", 262144));
            if (pendingCount || !remainingBacklogs.erase(count) || whole(values, "valid", 1) != 1)
            {
                throw std::runtime_error("Wrong, duplicate or unfinished backlog");
            }
            firstPop = whole(values, "first_pop_ns", 9007199254740991.0);
            pendingCount = count;
            currentCase = "backlog" + IO::integer(pendingCount);
            row["case"] = currentCase;
            if (!supplemental)
            {
                output["samples"].append(row);
            }
        }
        if (backlog && tag == "LATENCY" && (!supplemental || pendingCount || values["operation"].asString() == "pop_backlog"))
        {
            if (!pendingCount || values["operation"].asString() != "pop_backlog" ||
                whole(values, "samples", 262144) != pendingCount)
            {
                throw std::runtime_error("Wrong backlog latency operation or sample count");
            }
            // 所有积压项由同一消费者逐项读钟，分位数对应的样本互不重叠。
            minimumSeconds += minimumLatency(values) * 1e-9;
            const double maximum = values["max_ns"].asDouble();
            if (maximum < firstPop || (pendingCount == 1 && maximum != firstPop))
            {
                throw std::runtime_error("Inconsistent backlog latency distribution");
            }
            row["case"] = "backlog" + IO::integer(pendingCount);
            row["first_pop_ns"] = firstPop;
            output["latencies"].append(row);
            pendingCount = 0;
            continue;
        }
        if (tag == "LATENCY")
        {
            const std::string op = values["operation"].asString();
            const std::string scope = currentCase + (cycle.isNull() ? "" : "#" + IO::integer(cycle.asInt()));
            // 操作名不能携带另一个场景的前缀。独立探针和拒绝延迟另起计时轮次。
            const std::string key = requiredLatencies.count(op) ? op : scope + "/" + op;
            const bool independent = key == op || op == "full_pool_failure";
            if (op.find('/') != std::string::npos || !requiredLatencies.count(key) ||
                whole(values, "samples", 4000000) != requiredLatencies[key])
            {
                throw std::runtime_error("Wrong latency operation or sample count: " + key);
            }
            const double minimum = minimumLatency(values);
            if (independent)
            {
                // 独立探针逐组串行。主窗口内的抽样不重复计入子进程耗时。
                minimumSeconds += minimum * 1e-9;
            }
            else
            {
                const bool pop = op == "pop" || op == "payload_pop";
                const double window = pop ? popWindow : pushWindow;
                const double lanes = op == "push" || op == "push_including_retry" ? pushLanes : 1;
                if (values["max_ns"].asDouble() > window || minimum > lanes * window)
                {
                    throw std::runtime_error("Latency outside its operation window: " + key);
                }
            }
            requiredLatencies.erase(key);
            row["case"] = key == op ? op : currentCase;
            row["cycle"] = cycle;
            if (currentCase == "full_pool_failure" && key != op)
            {
                row["actual_call"] = meta["expected_variant"].asInt() >= 3 ? "producer_tryPush" : "tryPush";
            }
            output["latencies"].append(row);
            continue;
        }
        if (kind == "core" && (tag == "STEADY" || tag == "STEADY_SAMPLE"))
        {
            if (completedWindows >= windows || !passed.empty() || (traceCore && started != measurement))
            {
                throw std::runtime_error("Unexpected steady stress evidence");
            }
            // 当前压力配置不缩容，允许并发增长，不允许同一窗口内的保留字节回退。
            const double bytes = whole(values, "retained_bytes", 9e15);
            if (!bytes || bytes < retained)
            {
                throw std::runtime_error("Inconsistent retained bytes during pressure");
            }
            retained = bytes;
            const bool second = completedWindows != 0;
            const bool prefix = ordinaryPair && second;
            const bool largePool = measurement == 37 || prefix;
            const double capacity = largePool ? 8192 : 256;
            const double seconds = timed ? number(meta, "steady_seconds", true) : 1;
#ifdef _WIN32
            if (tag == "STEADY_SAMPLE")
            {
                if (!whole(values, "private_bytes", 9e15) || !whole(values, "handles", UINT32_MAX - 1))
                {
                    throw std::runtime_error("Invalid pressure resource probe");
                }
            }
            else if (!whole(values, "final_private_bytes", 9e15) || !whole(values, "immediate_handles", UINT32_MAX - 1) ||
                !whole(values, "before_handles", UINT32_MAX - 1) ||
                whole(values, "after_handles", UINT32_MAX - 1) != values["before_handles"].asDouble())
            {
                throw std::runtime_error("Invalid final pressure resource probe");
            }
#endif
            if (tag == "STEADY_SAMPLE")
            {
                const double elapsed = whole(values, "elapsed_ns", 9e15);
                const double received = whole(values, "received", 9e15);
                // 首样本须落在首个采样周期内，以后不允许连续漏掉一个完整周期。
                if (sampleNs < 0 ? elapsed >= 10e9 : elapsed >= sampleNs + 20e9)
                {
                    throw std::runtime_error("Pressure sample missed an entire observation interval");
                }
                const double allocations = whole(values, "allocations", 70);
                if (whole(values, "index", 8641) != sampleCount ||
                    (sampleNs >= 0 && elapsed < sampleNs + 10e9) || received < sampleReceived ||
                    whole(values, "capacity", 8192) != capacity ||
                    allocations < sampleAllocations)
                {
                    throw std::runtime_error("Invalid pressure checkpoint");
                }
                ++sampleCount;
                sampleAllocations = allocations;
                sampleNs = elapsed;
                sampleReceived = received;
                if (!received)
                {
                    lastEmptyNs = elapsed;
                }
                continue;
            }
            const double active = whole(values, "active_ns", 9e15);
            const double received = whole(values, "received", 9e15);
            const double calls = whole(values, "prefix_calls", 9e15);
            const bool bound = ordinaryPair ? measurement == 36 : second;
            // 取消后允许排空时才首收。零接收才允许无首项哨兵，按原文核对，避免 double 舍入。
            const bool noFirst = cancelling && received == 0;
            const double lastFirst = noFirst ? 0 : whole(values, "last_first_ns", 9e15);
            if (noFirst ? (" " + line + " ").find(" last_first_ns=18446744073709551615 ") == std::string::npos :
                lastFirst >= (seconds + 10) * 1e9 || lastEmptyNs > lastFirst)
            {
                throw std::runtime_error("First progress disagrees with received items");
            }
            // 末次采样可以落在排空期。活动期若跨过下一采样点，至少还应留下一条记录。
            if (sampleNs < 0 || sampleNs >= (seconds + 10) * 1e9 || active >= sampleNs + 10e9 ||
                (!cancelling && (lastFirst >= seconds * 1e9 || received < 8 || active < seconds * 1e9)) ||
                whole(values, "observations", 8642) != sampleCount || received < sampleReceived ||
                whole(values, "data_and_resource_valid", 1) != 1 || whole(values, "producer_failed", 0) ||
                whole(values, "seconds", 86400) != seconds || active >= (seconds + 10) * 1e9 ||
                whole(values, "producer_context", 1) != (bound ? 1 : 0) ||
                whole(values, "positive_threshold", 1) != (measurement == 18 ? 1 : 0) ||
                whole(values, "prefix_pool", 1) != (largePool ? 1 : 0) ||
                (prefix ? calls * 64 < received : calls != 0) ||
                whole(values, "used_nodes", 1) != 1 || whole(values, "free_nodes", 8191) != capacity - 1 ||
                whole(values, "retired_nodes", 0) || whole(values, "active_producers", 0) ||
                whole(values, "allocations", 70) < sampleAllocations)
            {
                throw std::runtime_error("Invalid steady stress window");
            }
            whole(values, "cas_retries", 9e15);
            whole(values, "retry_refusals", 9e15);
            retained = 0;
            ++completedWindows;
            steadyNs += (std::max)(lastFirst, (std::max)(active, sampleNs));
            sampleAllocations = 2;
            sampleCount = 0;
            sampleNs = lastEmptyNs = -1;
            sampleReceived = 0;
        }
        if (kind == "core" && tag == "NOTIFICATION")
        {
            if (sawNotification || whole(values, "received", 6000) != 6000 || whole(values, "wake_permits", 191) != 191 ||
                whole(values, "coalesced_batch", 32) != 32 || whole(values, "finite_wait_ms", 5) != 5 ||
                whole(values, "waited_ns", 9e15) < 4000000 || whole(values, "committed", 0) ||
                whole(values, "valid", 1) != 1)
            {
                throw std::runtime_error("Wrong or duplicate notification evidence");
            }
            minimumSeconds += values["waited_ns"].asDouble() * 1e-9;
            sawNotification = true;
        }
        if (traceCore && tag == "BEGIN")
        {
            const int32_t id = static_cast<int32_t>(whole(values, "id", 50));
            if (!id || started || completions || passed.count(id) ||
                (timed && whole(values, "seconds", 86400) != number(meta, "steady_seconds", true)))
            {
                throw std::runtime_error("Invalid or overlapping core BEGIN");
            }
            started = id;
        }
        if (traceCore && measurement != 5 && tag == "MPSC")
        {
            // 功能报告只验证每路收齐、时限和 FIFO，不将它当成吞吐计时。
            const size_t producers = started == 4 && progressRows < 4 ? size_t(1) << progressRows :
                started == 19 ? 8 : started == 26 ? 16 : 4;
            const size_t count = started == 2 ? 10000 : started == 4 ? 20000 : started == 26 ? 5000 : 2000;
            if (!started || whole(values, "producers", 16) != producers ||
                whole(values, "per_producer", 20000) != count || whole(values, "received", 160000) != producers * count ||
                whole(values, "elapsed_ns", 29999999999.0) < whole(values, "since_pop_ns", 29999999999.0) ||
                !whole(values, "in_time", 1) || !whole(values, "drained", 1) || !whole(values, "order_valid", 1) ||
                whole(values, "peak_capacity", started == 2 ? 9e15 : 256) < 64 || whole(values, "allocations", 9e15) < 2)
            {
                throw std::runtime_error("Invalid MPSC progress record");
            }
            whole(values, "rejected_retries", 9e15);
            whole(values, "cas_retries", 9e15);
            progressNs += values["elapsed_ns"].asDouble();
            ++progressRows;
        }
        if (kind == "core" && tag == "SUMMARY")
        {
            if (timed || started || passed.size() != meta["ids"].size() || ++completions != 1 ||
                whole(values, "executed", 50) != meta["ids"].size() || whole(values, "failed", 0) != 0)
            {
                throw std::runtime_error("Wrong or duplicate core summary");
            }
        }
        if (kind == "demo" && line == "LockFreeQueue usage demo passed")
        {
            ++completions;
        }
        if (kind == "module" && tag == "PASS")
        {
            const int32_t width = meta["pointer_bytes"].asInt();
            if ((width != 4 && width != 8) || line.find("PASS module_consumer ") != 0 ||
                whole(values, "engines", 2) != 2 || whole(values, "cross_module_inline", 1) != 1 ||
                whole(values, "producer_context", 1) != 1 || whole(values, "pointer_bytes", 8) != width)
            {
                throw std::runtime_error("Wrong module completion evidence");
            }
            ++completions;
        }
        if (tag == "PASS")
        {
            int32_t id = 0;
            if (values.isMember("id"))
            {
                // Validate before narrowing so fractional and out-of-range IDs
                // follow the same evidence contract before JsonCpp conversion.
                id = static_cast<int32_t>(whole(values, "id", 50));
                if (id == 0)
                {
                    throw std::runtime_error("Zero PASS id");
                }
                if (!passed.insert(id).second)
                {
                    throw std::runtime_error("Duplicate PASS id");
                }
            }
            if (kind == "core")
            {
                if (!id || (traceCore && id != started))
                {
                    throw std::runtime_error("Core PASS requires matching BEGIN and ID");
                }
                const size_t required = id == 4 ? 4 : id == 45 ? 2 : (id == 2 || id == 19 || id == 26 ? 1 : 0);
                if ((traceCore && (progressRows != required || stage != (id == 44 ? stageCount : 0))) ||
                    ((id == 9 || id == 23) && values["scope"].asString() != "queue_snapshot_adapter_only"))
                {
                    throw std::runtime_error("Inconsistent progress or integration scope");
                }
                if (meta["require_summary"].asBool() && !timed)
                {
                    pendingReturn = id;
                }
                progressRows = stage = 0;
                started = 0;
                if (meta["require_summary"].asBool() || windows)
                {
                    if (whole(values, "elapsed_ns", 9007199254740991.0) < steadyNs + progressNs ||
                        completedWindows != windows)
                    {
                        throw std::runtime_error("Completion outside the measured steady window");
                    }
                }
                progressNs = 0;
                row["case_id"] = id;
                row["verdict"] = "PASS";
                output["cases"].append(row);
            }
            if (kind == "performance" && (pass || (suite == "extra" ? values["suite"].asString() != "extra" :
                id != std::atoi(suite.c_str()))))
            {
                throw std::runtime_error("Wrong/duplicate benchmark PASS");
            }
            pass = true;
        }
        if (kind != "scheduling" && (tag == "FAIL" || (values.isMember("valid") && values["valid"].asDouble() != 1)))
        {
            throw std::runtime_error("Workload oracle failed: " + line);
        }
        if (kind == "shared-ptr" && tag == "SETUP")
        {
            const std::string mode = meta["mode"].asString();
            const bool prefix = mode == "prefix" || mode == "distributed" || mode == "reserved";
            const bool distributed = mode == "distributed" || mode == "distributed_pop" || mode == "reserved";
            const bool known = mode == "plain" || mode == "bound" || prefix || distributed;
            preparedBytes = whole(values, "retained_bytes", 9e15);
            if (!preparedBytes || whole(values, "initial_allocations", 2) != 2 || ++completions != 1 || !known || whole(values, "case", 46) != 46 ||
                whole(values, "items", 20000000) != number(meta, "items", true) ||
                whole(values, "producers", 16) != number(meta, "producers", true) ||
                whole(values, "capacity", 9007199254740991.0) != number(meta, "items", true) + 64 * number(meta, "producers", true) + 1 ||
                (whole(values, "bound", 1) != 0) != (mode != "plain") || (whole(values, "prefix", 1) != 0) != prefix ||
                (whole(values, "distributed", 1) != 0) != distributed || (whole(values, "reserved", 1) != 0) != (mode == "reserved"))
            {
                throw std::runtime_error("Shared-ptr setup differs from requested workload");
            }
        }
        if (kind == "shared-ptr" && tag == "LANE")
        {
            const std::string phase = values["phase"].asString();
            const size_t producers = static_cast<size_t>(whole(meta, "producers", 16));
            const size_t index = static_cast<size_t>(whole(values, "index", static_cast<double>(producers)));
            if ((phase != "separate" && phase != "concurrent") || !sharedLanes[phase].insert(index).second ||
                whole(values, "consumer", 1) != (index == producers ? 1 : 0))
            {
                throw std::runtime_error("Wrong or duplicate shared-ptr lane");
            }
            if (!values.isMember("cpu_metrics_available") || whole(values, "cpu_metrics_available", 1) != 0)
            {
                number(values, "cpu_milliseconds", false);
                const double begin = whole(values, "cpu_begin", 63);
                const double end = whole(values, "cpu_end", 63);
                if (!cpuPlan.empty())
                {
                    const size_t participant = index == producers ? 0 : index + 1;
                    std::istringstream plan(cpuPlan);
                    std::string token;
                    for (size_t position = 0; position <= participant; ++position)
                    {
                        if (!std::getline(plan, token, ',') || token.empty() || token.find_first_not_of("0123456789") != std::string::npos)
                        {
                            throw std::runtime_error("Missing CPU for shared-ptr lane");
                        }
                    }
                    if (begin != end || begin != std::strtoul(token.c_str(), nullptr, 10))
                    {
                        throw std::runtime_error("Shared-ptr lane differs from CPU plan");
                    }
                }
            }
            else if (values.isMember("cpu_milliseconds") || values.isMember("cpu_begin") || values.isMember("cpu_end"))
            {
                throw std::runtime_error("Contradictory CPU availability");
            }
            output["lanes"].append(row);
        }
        if (kind == "shared-ptr" && tag == "RESULT")
        {
            const double items = number(values, "items", true);
            number(values, "producers", true);
            const char* seconds[] = {"producer_seconds", "consumer_seconds"};
            const char* speeds[] = {"producer_items_per_second", "consumer_items_per_second"};
            for (size_t metric = 0; metric < 2; ++metric)
            {
                const double elapsed = number(values, seconds[metric], true);
                const double speed = number(values, speeds[metric], true);
                // The workload writes twelve significant digits for both time and rate.
                if (std::fabs(speed * elapsed / items - 1) > 1e-9)
                {
                    throw std::runtime_error("Shared-ptr count/time/rate disagree");
                }
            }
            const std::string mode = meta["mode"].asString();
            const bool prefix = mode == "prefix" || mode == "distributed" || mode == "reserved";
            const double maintenance = whole(values, "prefix_maintenance_calls", 9e15);
            const double polls = whole(values, "empty_polls", 9e15);
            whole(values, "cas_retries", 9e15);
            // 每次消费最多 64 项，距上次维护累计 1024 项后在下一次取数时维护。
            if (!preparedBytes || whole(values, "retained_bytes", 9e15) != preparedBytes || (!prefix && maintenance) ||
                (prefix && (maintenance < std::floor((items - 1) / 1087) ||
                    maintenance > std::floor((items - 1) / 1024) + std::ceil(polls / 1024))))
            {
                throw std::runtime_error("Shared-ptr maintenance evidence differs from consumer mode");
            }
            const double firstPop = number(values, "first_pop_seconds", false);
            const bool concurrent = values["phase"].asString() == "concurrent";
            const bool overlap = concurrent && firstPop < number(values, "producer_seconds", true);
            if ((!concurrent && polls != 0) || firstPop > number(values, "consumer_seconds", true) || whole(values, "overlap", 1) != (overlap ? 1 : 0) ||
                (concurrent && items == 20000000 && !overlap))
            {
                throw std::runtime_error("Shared-ptr consumer overlap not demonstrated");
            }
            row["exclude_from_concurrent"] = concurrent && !overlap;
            if (whole(values, "case", 46) != 46 || whole(values, "status", 0) != 0 || values["valid"].asDouble() != 1 ||
                values["items"] != meta["items"] || values["producers"] != meta["producers"] ||
                whole(values, "pool_allocations", 0) || whole(values, "pool_grows", 0))
            {
                throw std::runtime_error("Shared-ptr oracle/zero-allocation window failed");
            }
            output["samples"].append(row);
        }
        if (kind == "scheduling")
        {
            if (tag == "LANE")
            {
                output["lanes"].append(row);
            }
            if (tag == "SCHEDULE")
            {
                // Windows 六种进程优先级类。读取失败会返回 0，缺失或任意拼接值也须拒绝。
                const double priorityClass = whole(values, "process_priority", 0x8000);
                if (priorityClass != 0x20 && priorityClass != 0x40 && priorityClass != 0x80 &&
                    priorityClass != 0x100 && priorityClass != 0x4000 && priorityClass != 0x8000)
                {
                    throw std::runtime_error("Invalid scheduling process priority class");
                }
                if (whole(values, "negative_control", 1) != (meta.get("negative_control", false).asBool() ? 1 : 0) ||
                    whole(values, "progress_valid", 1) != (meta.get("negative_control", false).asBool() ? 0 : 1))
                {
                    throw std::runtime_error("Missing or inconsistent scheduling verdict");
                }
                if (meta.isMember("expected_mask") &&
                    (values["cpu_mask"].asString() != "m" + meta["expected_mask"].asString() ||
                    whole(values, "consumer_interval", 65536) !=
                    ((meta["mode"].asInt() == 6 || meta["mode"].asInt() == 7) ? 65536 : 4096)))
                {
                    throw std::runtime_error("Scheduling affinity or consumer interval mismatch");
                }
                // Compare the emitted configuration before merging it with metadata.
                const char* settings[] = {"producers", "mode", "capacity", "cancelable"};
                for (size_t setting = 0; setting < 4; ++setting)
                {
                    const char* key = settings[setting];
                    if (meta.isMember(key) && (!values.isMember(key) ||
                        whole(values, key, 20000000) != number(meta, key, false)))
                    {
                        throw std::runtime_error(std::string("Scheduling configuration mismatch: ") + key);
                    }
                }
                output["samples"].append(row);
            }
        }
        if (tag == "RESOURCE")
        {
#if !defined(_WIN32)
            if (values["NOT_RUN"].asString() != "native_resource_probe")
#endif
            {
                if (whole(values, "memory_ok", 1) != 1 || whole(values, "handles_ok", 1) != 1 ||
                    whole(values, "threads_ok", 1) != 1 || whole(values, "threads", UINT32_MAX) == 0 ||
                    !whole(values, "handles", UINT32_MAX) || !whole(values, "private_bytes", 9e15) ||
                    !whole(values, "working_set", 9e15) || !whole(values, "peak_working_set", 9e15))
                {
                    throw std::runtime_error("Resource probe failed");
                }
            }
            row["case"] = currentCase;
            row["cycle"] = cycle;
            const std::string phase = values["phase"].asString();

            if (phase == "before_clear_65536" || phase == "after_clear_65536")
            {
                row["case"] = "clear_65536";
            }
            else if (phase == "before" || phase == "before_extra" || phase == "after_extra" || phase == "after_destroy")
            {
                row["case"] = "";
            }
            const std::string key = row["case"].asString() +
                (cycle.isNull() ? "" : "#" + IO::integer(cycle.asInt())) + "/" + phase;
            if (!resources.erase(key))
            {
                throw std::runtime_error("Unexpected or duplicate resource phase: " + key);
            }
            output["resources"].append(row);
        }
        if (tag == "SHRINK")
        {
            if (!expectShrink || whole(values, "valid", 1) != 1 ||
                whole(values, "initial_capacity", 2) != 2 || whole(values, "drained_capacity", 2) != 2 ||
                !whole(values, "after_retained_bytes", 9e15) ||
                whole(values, "before_retained_bytes", 9e15) <= values["after_retained_bytes"].asDouble())
            {
                throw std::runtime_error("Unexpected shrink or missing memory reduction");
            }
            expectShrink = false;
            row["case"] = "supplement_shrink";
            output["pools"].append(row);
        }
        else if (tag == "POOL")
        {
            const auto expectedPool = pendingPools.find(currentCase);
            if (expectedPool == pendingPools.end())
            {
                throw std::runtime_error("Unexpected or duplicate pool statistics");
            }
            if (reference)
            {
                if (values["NOT_APPLICABLE"].asString() != "list_has_no_node_pool" ||
                    !whole(values, "container_object_bytes", 9e15) || values.isMember("capacity"))
                {
                    throw std::runtime_error("Inapplicable container pool statistics");
                }
            }
            else
            {
                const double capacity = whole(values, "capacity", 9e15);
                const double protection = whole(values, "protection_bytes", 9e15);
                const double retained = whole(values, "retained_bytes", 9e15);
                whole(values, "retries", 9e15);
                if (whole(values, "active_producers", 0) || !protection ||
                    retained <= protection || (preparedBytes && retained != preparedBytes) || values.isMember("NOT_APPLICABLE") ||
                    (expectedPool->second ? capacity != expectedPool->second : (capacity < 64 ||
                        (currentCase == "BURST4096" && capacity <= 4096))))
                {
                    throw std::runtime_error("Inconsistent pool statistics");
                }
            }
            pendingPools.erase(expectedPool);
            preparedBytes = 0;
            row["case"] = currentCase;
            output["pools"].append(row);
        }
        if (kind != "performance" && !benchmarkProbe)
        {
            continue;
        }
        if (tag == "BENCH")
        {
            if (++completions != 1 || whole(values, "variant", 4) != whole(meta, "expected_variant", 4) ||
                whole(values, "profile", 5) != whole(meta, "expected_profile", 5) ||
                whole(values, "pure_items", 4000000) != 4000000 || whole(values, "concurrent_items", 1000000) != 1000000)
            {
                throw std::runtime_error("Benchmark executable or pool profile differs from the request");
            }
        }
        if (tag == "WAVE")
        {
            previousGrows = largestCapacity = 0;
            lastCapacity = 750;
            waveStep = 0;
            clippedGrowth = false;
            currentCase = values["case"].asString();
            if (suite != "40" || !expected.count(currentCase) || !configured.insert(currentCase).second ||
                whole(values, "initial", 750) != 750 || whole(values, "peak_items", 1000) != 1000 ||
                whole(values, "valley_items", 500) != 500 || whole(values, "maximum", 1500) != 1500 ||
                whole(values, "grow_step", 128) != 128 || whole(values, "cycles", 4) != 4 ||
                whole(values, "threshold", 8) != (currentCase.find("_t8_") == std::string::npos ? 0 : 8) ||
                whole(values, "owner_budget", 64) != 64 || whole(values, "idle_ms", 10) != 10 ||
                whole(values, "owner_interval_ms", 1) != 1)
            {
                throw std::runtime_error("Wave configuration differs from the requested scenario");
            }
        }
        else if (tag == "SCENARIO")
        {
            const double producers = number(values, "producers", true);
            if (producers != std::floor(producers) || producers > 16)
            {
                throw std::runtime_error("Invalid scenario producer count");
            }
            if (suite != "35" || scenarioSlots != 0)
            {
                throw std::runtime_error("Unexpected or unfinished benchmark scenario");
            }
            currentCase = values["phase"].asString() + IO::integer(values["producers"].asInt());
            scenarioSlots = (values["phase"].asString() == "producer" ? 4000000 : 1000000) + 64 * producers;
        }
        else if (tag == "BURST_BEGIN")
        {
            if (!supplemental || scenarioSlots || scenarioPrepared)
            {
                throw std::runtime_error("Unexpected burst pool setup");
            }
            scenarioSlots = whole(values, "width", 65536);
            currentCase = "burst" + IO::integer(static_cast<int64_t>(scenarioSlots));
        }
        else if (tag == "PREPARED" && (suite == "35" || (supplemental && scenarioSlots)))
        {
            const double warm = profile == "grown_reuse" ? (std::max)(64.0, scenarioSlots) :
                (sufficient ? scenarioSlots : (std::min)(scenarioSlots, profile == "default" ? 63.0 : 54.0));
            if (scenarioSlots == 0 || scenarioPrepared || whole(values, "valid", 1) != 1 ||
                whole(values, reference ? "baseline_warm_items" : "warm", 4100000) != warm)
            {
                throw std::runtime_error("Wrong or duplicate benchmark warm-up");
            }
            if (!reference)
            {
                poolCapacity = whole(values, "capacity", 9e15);
                initialGrows = whole(values, "grow_count", 9e15);
                baselineCalls = whole(values, "allocation_calls", 9e15);
                preparedBytes = whole(values, "retained_bytes", 9e15);
                double expectedCapacity = sufficient ? scenarioSlots + 1 : 64;
                double expectedGrows = 0;
                if (profile == "grown_reuse")
                {
                    // 单生产者预热，从 64 开始翻倍，另需一个保留节点。
                    expectedCapacity = 64;
                    while (expectedCapacity <= warm)
                    {
                        expectedCapacity *= 2;
                        ++expectedGrows;
                    }
                }
                if (!preparedBytes || baselineCalls < 2 + expectedGrows ||
                    poolCapacity != expectedCapacity || initialGrows != expectedGrows)
                {
                    throw std::runtime_error("Wrong prepared capacity or allocation evidence");
                }
            }
            scenarioPrepared = true;
        }
        else if (tag == "OBSERVER")
        {
            high = static_cast<int32_t>(whole(values, "record_high_water", 128));
            if (suite != "extra" || !common || (reference ? high != 0 : (high != 1 && high != 16 && high != 128)))
            {
                throw std::runtime_error("Invalid observer high water");
            }
        }
        else if (tag == "POLICY")
        {
            const double round = number(values, "cycle", false);
            if (round != std::floor(round) || round > 7)
            {
                throw std::runtime_error("Invalid policy cycle");
            }
            const std::string policy = values["case"].asString();
            if (round > 0 && (policy != previousPolicy || round != previousCycle + 1))
            {
                throw std::runtime_error("Discontinuous pool policy cycle");
            }
            previousPolicy = policy;
            previousCycle = static_cast<int32_t>(round);
            currentCase = policy + "." + values["phase"].asString();
            cycle = values["cycle"];
        }
        if (tag == "BURST")
        {
            if (!supplemental || !scenarioPrepared || (!reference && !verified.count(currentCase)) ||
                whole(values, "width", 65536) != scenarioSlots)
            {
                throw std::runtime_error("Missing or mismatched burst pool evidence");
            }
            if (reference)
            {
                pendingPools[currentCase] = 0;
            }
            scenarioPrepared = false;
            poolCapacity = scenarioSlots = 0;
        }
        if (tag == "EXTRA")
        {
            currentCase = values["operation"].asString();
            if (currentCase == "size_empty" || currentCase == "empty_empty" || currentCase == "pop_empty" || currentCase == "size_one" || currentCase == "push_pop_empty_cycle")
            {
                currentCase += "_r" + IO::integer(high);
            }
        }
        row["case"] = currentCase;
        if (tag != "WAVE_STAGE")
        {
            row["cycle"] = cycle;
        }
        const std::string scenario = currentCase + (cycle.isNull() ? "" : "#" + IO::integer(cycle.asInt()));
        if (tag == "POLICY")
        {
            const bool bounded = currentCase.find("bounded") == 0;
            const int growth = currentCase.find("finite_fixed") == 0 ? 1 :
                (currentCase.find("finite_proportional") == 0 ? 2 : (currentCase.find("shrink_regrow") == 0 ? 3 : 0));
            const int threshold = bounded ? (currentCase.find("bounded1") == 0 ? 1 : 0) :
                (currentCase.find("_positive") != std::string::npos || growth == 2 ? 8 : 0);
            if (suite != "38" || !expected.count(scenario) || !configured.insert(scenario).second ||
                whole(values, "threshold", 8) != threshold || whole(values, "growth_policy", 3) != growth ||
                !values["finite_limit"].isNumeric() || values["finite_limit"].asDouble() != (reference ? -1 : (bounded ? 256 : (growth ? 4096 : -1))) ||
                whole(values, "items", 200000) != expected.at(scenario))
            {
                throw std::runtime_error("Pool policy differs from the requested scenario");
            }
        }
        if (tag == "WAVE_STAGE")
        {
            const double phase = number(values, "phase", false), round = number(values, "cycle", false);
            if (phase > 2 || phase != std::floor(phase) || round > 3 || round != std::floor(round) ||
                !expected.count(currentCase) || !stages.insert(currentCase + "#" + IO::integer(values["cycle"].asInt()) +
                    ":" + IO::integer(values["phase"].asInt())).second)
            {
                throw std::runtime_error("Wrong/duplicate wave stage");
            }
            const double grows = whole(values, "grows", 9007199254740991.0);
            const double capacity = whole(values, "capacity", 1500);
            if (waveStep != round * 3 + phase || grows < previousGrows || std::fmod(capacity, 2) != 0 ||
                (reference ? (capacity != 0 || grows != 0) : (capacity < (phase == 0 ? 1001 : 750) ||
                    grows - previousGrows < std::ceil((capacity - lastCapacity) / 128))))
            {
                throw std::runtime_error("Invalid wave order, growth or capacity");
            }
            clippedGrowth = clippedGrowth || std::fmod(capacity - 750, 128) != 0;
            largestCapacity = (std::max)(largestCapacity, capacity);
            previousGrows = grows;
            lastCapacity = capacity;
            ++waveStep;
            ++waveStages;
            if (whole(values, "backlog", 1000) != (phase == 0 ? 1000 : 500))
            {
                throw std::runtime_error("Wrong wave backlog/capacity");
            }
            output["pools"].append(row);
        }
        if (tag == "REGISTERED_PRODUCERS" || tag == "REGISTERED_MPSC" || tag == "BURST" || tag == "EXTRA" || tag == "POLICY_RESULT" || tag == "WAVE_RESULT")
        {
            if (suite == "35")
            {
                const std::string phase = tag == "REGISTERED_PRODUCERS" ? "producer" : "mpsc";
                if (!scenarioPrepared || (!reference && !verified.count(scenario)) ||
                    whole(values, "capacity_items", 4100000) != scenarioSlots ||
                    (tag != "REGISTERED_PRODUCERS" && tag != "REGISTERED_MPSC") ||
                    phase + IO::integer(static_cast<int64_t>(whole(values, "producers", 16))) != currentCase)
                {
                    throw std::runtime_error("Measured producer count or phase differs from the requested scenario");
                }
                scenarioPrepared = false;
                poolCapacity = 0;
                scenarioSlots = 0;
            }
            else if ((suite == "38" && tag != "POLICY_RESULT") || (suite == "40" && tag != "WAVE_RESULT") ||
                (suite == "extra" && tag != "BURST" && tag != "EXTRA"))
            {
                throw std::runtime_error("Result row belongs to a different benchmark suite");
            }
            const bool counted = meta["counted"].asBool();
            checkAllocations(values, counted);
            if (suite == "35" || suite == "40" || (suite == "38" && currentCase.find(".pressure") != std::string::npos))
            {
                const int32_t variant = meta["expected_variant"].asInt();
                if (variant == 2 || variant == 3)
                {
                    const double rejected = whole(values, "rejected_retries", 9e15);
                    whole(values, "capacity_rejections", suite == "38" || profile == "finite_positive" ? rejected : 0);
                    if (values.isMember("retry_metrics_available"))
                    {
                        throw std::runtime_error("Conflicting retry evidence for a nonblocking call");
                    }
                }
                else if (values.isMember("capacity_rejections") || values.isMember("rejected_retries") ||
                    whole(values, "retry_metrics_available", 0))
                {
                    throw std::runtime_error("Unexpected retry counters for a blocking call");
                }
            }
            const double count = number(values, operationRow ? "operations" : "items", true);
            const double elapsed = number(values, "elapsed_ns", true);
            if (tag == "EXTRA" && std::abs(number(values, "ns_per_operation", true) * count / elapsed - 1) > 0.00001)
            {
                throw std::runtime_error("Duration per operation does not match measured time");
            }
            if ((tag == "BURST" || suite == "38" || values.isMember("items_per_second")) &&
                std::abs(number(values, "items_per_second", true) * elapsed / (count * 1e9) - 1.0) > 0.00001)
            {
                throw std::runtime_error("Rate does not match time and operation count");
            }
            if (!expected.count(scenario) || expected.find(scenario)->second != count || !measured.insert(scenario).second)
            {
                throw std::runtime_error("Unexpected/duplicate scenario or wrong count: " + scenario);
            }
            if (values["valid"].asDouble() != 1)
            {
                throw std::runtime_error("Missing explicit workload validation");
            }
            if (!reference && (suite == "35" || suite == "38" || suite == "40" || tag == "BURST"))
            {
                // 只比较同一计时窗口内的增长。峰谷预填 500 项时未超过初始容量。
                const bool preparedPool = suite == "35" || tag == "BURST";
                double grows = suite == "40" ? previousGrows : measuredGrows;
                if (suite == "38")
                {
                    size_t required = 0;
                    if (currentCase.find(".growth") != std::string::npos)
                    {
                        // 默认池翻倍和按当前容量一半增长分别从 64 到 65536、4096，均需 10 次。
                        required = currentCase.find("finite_fixed") == 0 ? 16 : 10;
                        if (currentCase.find("shrink_regrow_") == 0)
                        {
                            size_t initial = 64;
                            if (cycle.asInt() > 0)
                            {
                                const auto previous = snapshots.find(currentCase + "#" + IO::integer(cycle.asInt() - 1) + "/after");
                                if (previous == snapshots.end())
                                {
                                    throw std::runtime_error("Missing previous shrink capacity");
                                }
                                initial = previous->second;
                            }
                            required = (4096 - initial + 511) / 512;
                        }
                    }
                    grows = whole(values, "grow_delta", 9e15);
                    minimumCalls = (cycle.asInt() ? fullAllocations : 2) + required;
                    policyGrows = (cycle.asInt() ? policyGrows : 0) + required;
                    if (grows != required)
                    {
                        throw std::runtime_error("Growth differs from the selected pool cycle");
                    }
                }
                if (counted)
                {
                    const double calls = whole(values, "allocations", 9e15);
                    if (suite == "38")
                    {
                        // 每个新增段至少占一个字节，不能只上报次数而未记录任何字节。
                        countedPoolCalls = (std::min)(calls, values["allocated_bytes"].asDouble());
                    }
                    if ((preparedPool && sufficient && calls) || calls < grows || (grows && !whole(values, "allocated_bytes", 9e15)))
                    {
                        throw std::runtime_error("Allocation counters disagree with pool growth");
                    }
                }
            }
            if (suite == "40")
            {
                const double calls = whole(values, "explicit_maintenance_calls", 9e15);
                const double released = whole(values, "explicit_released", 9e15);
                const double duration = whole(values, "explicit_maintenance_ns", elapsed);
                const double peak = whole(values, "peak_capacity", 1500);
                if (elapsed >= 60000000000.0 || whole(values, "timed_pushes", count) != count - 500 || whole(values, "timed_pops", count) != count ||
                    waveStep != 12 || peak < largestCapacity || std::fmod(peak, 2) != 0 || std::fmod(released, 2) != 0 ||
                    (reference && (peak != 0 || calls != 0)) ||
                    // 仅触及上限后才可能存在 128 个节点以外的尾块，整块释放保持同样的粒度。
                    (!reference && peak < 1500 && (clippedGrowth || std::fmod(peak - 750, 128) != 0 ||
                        std::fmod(released, 128) != 0)) ||
                    // 最后一阶段后只排空。自动维护可能另有释放，预留峰值则可能包含尚未发布的申请。
                    (!reference && released + (lastCapacity - 750) > previousGrows * 128) ||
                    // 各生产者至多持有一次尚未发布的增长预留。
                    peak > 750 + 128 * (previousGrows + std::atoi(currentCase.c_str() + currentCase.rfind("_p") + 2)) ||
                    calls * 1000000 > elapsed || (calls && duration > elapsed - 1000000) ||
                    (calls == 0 && (released != 0 || duration != 0)))
                {
                    throw std::runtime_error("Invalid wave maintenance or peak capacity");
                }
            }
            const size_t items = static_cast<size_t>(count);
            if (suite == "35" || suite == "38" || suite == "40" || tag == "BURST")
            {
                const bool pressure = currentCase.find(".pressure") != std::string::npos;
                size_t lanes = 1;
                if (suite == "35")
                {
                    lanes = values["producers"].asUInt();
                }
                else if (pressure || suite == "40")
                {
                    lanes = static_cast<size_t>(std::atoi(currentCase.c_str() + currentCase.rfind("_p") + 2));
                }
                pushLanes = static_cast<double>(lanes);
                const size_t batch = 64 * lanes;
                const size_t pushCount = suite == "40" ? 4 * (lanes * ((500 + batch - 1) / batch) + 4608)
                    : lanes * ((items + batch - 1) / batch);
                requiredLatencies[scenario + (pressure ? "/push_including_retry" : "/push")] = pushCount;
                if (!pressure && tag != "REGISTERED_PRODUCERS")
                {
                    requiredLatencies[scenario + "/pop"] = (items + 63) / 64;
                }
            }
            else if (currentCase.find("payload_") == 0)
            {
                requiredLatencies[scenario + "/payload_push"] = items / 64;
                requiredLatencies[scenario + "/payload_pop"] = items / 64;
            }
            else if (currentCase.find("push_pop_empty_cycle") == 0)
            {
                requiredLatencies[scenario + "/pop_empty_after_activity"] = items;
                requiredLatencies[scenario + "/pop_empty_poll_burst16"] = items * 16;
            }
            else if (currentCase == "full_pool_failure")
            {
                if (values["actual_call"].asString() != (meta["expected_variant"].asInt() >= 3 ? "producer_tryPush" : "tryPush"))
                {
                    throw std::runtime_error("Wrong full-pool rejection API");
                }
                requiredLatencies[scenario + "/full_pool_failure"] = items;
            }
            output["samples"].append(row);
        }
        if (tag == "POOL_VERIFY")
        {
            if (reference || whole(values, "valid", 1) != 1)
            {
                throw std::runtime_error("Invalid or inapplicable pool verification");
            }
            if (suite == "35" || supplemental)
            {
                if (!scenarioPrepared || !expected.count(scenario) || !verified.insert(scenario).second)
                {
                    throw std::runtime_error("Wrong/duplicate pool verification scenario");
                }
                const double capacity = whole(values, "capacity", 9e15);
                const double peak = whole(values, "peak_capacity", 9e15);
                pendingPools[currentCase] = capacity;
                const double delta = whole(values, "allocation_delta", 9e15);
                const double grown = whole(values, "grow_delta", 9e15);
                const bool pure = currentCase.find("producer") == 0;
                measuredGrows = grown;
                // 并发增长可以小于翻倍，单次增长不会超过申请时的已发布容量。
                double upper = poolCapacity;
                for (double step = 0; step < grown && upper < capacity; ++step)
                {
                    upper *= 2;
                }
                if (delta != 0)
                {
                    preparedBytes = 0;
                }
                if ((supplemental && capacity <= scenarioSlots) || (pure && (capacity <= 4000000 || (!sufficient && (!grown || !delta)))) ||
                    (capacity > poolCapacity) != (grown > 0) || delta < grown ||
                    whole(values, "allocation_before", 9e15) != baselineCalls ||
                    whole(values, "allocation_after", 9e15) != baselineCalls + delta ||
                    whole(values, "grow_count", 9e15) != initialGrows + grown ||
                    capacity < poolCapacity || capacity > upper || peak < capacity || (sufficient && capacity != poolCapacity) ||
                    (profile == "fixed" && peak != capacity) ||
                    (profile == "finite_positive" && peak > scenarioSlots + 1))
                {
                    throw std::runtime_error("Inconsistent capacity or allocation snapshots");
                }
            }
            ++verification;
            if (sufficient && (!values.isMember("allocation_delta") || !values.isMember("grow_delta") || values["allocation_delta"].asDouble() != 0 || values["grow_delta"].asDouble() != 0))
            {
                throw std::runtime_error("Sufficient pool allocated or grew");
            }
        }

        if (tag == "POLICY_POOL")
        {
            const size_t capacity = static_cast<size_t>(whole(values, "capacity", UINT32_MAX));
            const bool after = shrunk.count(scenario) != 0;
            const size_t required = currentCase.find("bounded") == 0 ? 256 :
                (currentCase.find("default") == 0 ? 65536 : 4096);
            const double used = whole(values, "used", capacity);
            const double bytes = whole(values, "retained_bytes", 9e15);
            const double allocations = whole(values, "allocations", 9e15);
            whole(values, "retries", 9e15);
            if (reference || suite != "38" || !measured.count(scenario) || whole(values, "active", 0) != 0 ||
                whole(values, "reserved", 0) || whole(values, "retired", 0) || whole(values, "pending", 0) ||
                !used || ((after || required == 256) && used != 1) ||
                used + whole(values, "free", capacity) != capacity || whole(values, "peak", required) != required ||
                !bytes || whole(values, "grows", 9e15) != policyGrows ||
                // 256 节点固定池只有两次初始化分配和最多 4 * 1024 + 4 个辅助段。
                // 计数轮新增的辅助段也一定经过被跟踪的 new，启动前的两次分配除外。
                (required == 256 && (allocations > 2 + 4 * 1024 + 4 ||
                    (meta["counted"].asBool() && allocations > 2 + countedPoolCalls))) ||
                allocations < minimumCalls || (!after && capacity != required) ||
                (currentCase.find(".reuse") != std::string::npos &&
                    (allocations != fullAllocations || bytes != fullBytes)) ||
                (after && (snapshots[scenario + "/after"] != capacity || bytes >= fullBytes || allocations != fullAllocations)) ||
                !snapshots.insert(std::make_pair(scenario + (after ? "/shrunk" : "/full"), capacity)).second)
            {
                throw std::runtime_error("Unexpected policy pool snapshot");
            }
            if (!after)
            {
                fullBytes = bytes;
                fullAllocations = allocations;
            }
            output["pools"].append(row);
        }
        if (tag == "MAINTENANCE")
        {
            if (reference)
            {
                // 链表没有池。每个缩容周期只允许一条明确的免测标记，不能生成维护成本。
                if (suite != "38" || line != "MAINTENANCE NOT_APPLICABLE=std_list_mutex_has_no_pool" ||
                    currentCase.find("shrink_regrow_") != 0 || !measured.count(scenario) || !shrunk.insert(scenario).second)
                {
                    throw std::runtime_error("Invalid list maintenance marker");
                }
                continue;
            }
            number(values, "elapsed_ns", false);
            if (whole(values, "valid", 1) != 1 || suite != "38")
            {
                throw std::runtime_error("Invalid maintenance result");
            }
            if (values["phase"].asString() == "shrink")
            {
                if (currentCase.compare(0, 14, "shrink_regrow_") != 0 ||
                    !expected.count(scenario) || !shrunk.insert(scenario).second)
                {
                    throw std::runtime_error("Wrong/duplicate shrink cycle");
                }
                const size_t before = static_cast<size_t>(whole(values, "before_capacity", 4096));
                const size_t after = static_cast<size_t>(whole(values, "after_capacity", 576));
                if ((after != 64 && after != 512 && after != 576) || snapshots[scenario + "/full"] != before ||
                    whole(values, "released", before) != before - after)
                {
                    throw std::runtime_error("Inconsistent released capacity");
                }
                snapshots[scenario + "/after"] = after;
            }
            else if (values["phase"].asString() == "reclaim")
            {
                if (!expected.count(scenario) || !reclaimed.insert(scenario).second)
                {
                    throw std::runtime_error("Wrong/duplicate reclamation cycle");
                }
            }
            else
            {
                throw std::runtime_error("Unknown maintenance phase");
            }
            // ID 38 单列回收及缩容。ID 40 的显式维护已包含在 WAVE_RESULT 内。
            minimumSeconds += values["elapsed_ns"].asDouble() * 1e-9;
            output["maintenance"].append(row);
        }
    }
    if (!cpuPlan.empty() && !affinitySeen)
    {
        throw std::runtime_error("Missing CPU plan confirmation");
    }
    if (meta["require_target"].asBool() && !targetSeen)
    {
        throw std::runtime_error("Missing Windows target evidence");
    }
    if (expectCalibration || !shortWarm.isNull() || pendingReturn || needsEnvironment || expectShrink || !pendingPools.empty() || !requiredLatencies.empty() || !requiredRows.empty() || poolCapacity || scenarioSlots || preallocated || pendingCount || !remainingBacklogs.empty())
    {
        throw std::runtime_error("Missing measurements or latency samples");
    }
    if (!resources.empty())
    {
        throw std::runtime_error("Missing resource phase: " + *resources.begin());
    }
    if (kind == "performance")
    {
        if (completions != 1 || measured.size() != expected.size() || !pass || code != 0)
        {
            throw std::runtime_error("Missing benchmark rows/PASS; got " + IO::integer(output["samples"].size()));
        }
        if (!reference && ((suite == "35" && verification != 10) || (supplemental && verification != 3)))
        {
            throw std::runtime_error("Missing pool verification windows");
        }
        if (suite == "38" && (shrunk.size() != 16 ||
            (!reference && (reclaimed.size() != expected.size() || snapshots.size() != expected.size() + 2 * shrunk.size()))))
        {
            throw std::runtime_error("Missing shrink/regrow/reclamation cycles");
        }
        if (suite == "40" && waveStages != 120)
        {
            throw std::runtime_error("Missing wave stages");
        }
    }
    else if (kind == "shared-ptr")
    {
        if (code || completions != 1 || output["samples"].size() != 2)
        {
            throw std::runtime_error("Missing shared-ptr measurement phase");
        }
        std::set<std::string> phases;
        for (Json::Value::UInt i = 0; i < 2; ++i)
        {
            phases.insert(output["samples"][i]["phase"].asString());
        }
        const size_t laneCount = static_cast<size_t>(whole(meta, "producers", 16)) + 1;
        if (phases != std::set<std::string>({"separate", "concurrent"}) ||
            sharedLanes["separate"].size() != laneCount || sharedLanes["concurrent"].size() != laneCount)
        {
            throw std::runtime_error("Invalid shared-ptr phases");
        }
        if (output["samples"][0u]["exclude_from_concurrent"].asBool() ||
            output["samples"][1u]["exclude_from_concurrent"].asBool())
        {
            for (Json::Value::UInt index = 0; index < output["lanes"].size(); ++index)
            {
                Json::Value& lane = output["lanes"][index];
                lane["exclude_from_concurrent"] = lane["phase"].asString() == "concurrent";
            }
        }
    }
    else if (kind == "scheduling")
    {
        if (output["samples"].size() != 1 || output["lanes"].size() != meta["producers"].asUInt() + 1)
        {
            throw std::runtime_error("Missing scheduling lanes/summary");
        }
        Json::Value summary = output["samples"][0u];
        const bool control = meta.get("negative_control", false).asBool();
        bool negative = control && code == 3 && summary["progress_valid"].asDouble() == 0;
        if (control && (!negative || summary["negative_control"].asDouble() != 1))
        {
            throw std::runtime_error("Scheduling negative control did not detect the injected stall");
        }
        if (summary["data_valid"].asDouble() != 1 || summary["same_priority"].asDouble() != 1 ||
            (!negative && (code != 0 || summary["progress_valid"].asDouble() != 1)))
        {
            throw std::runtime_error("Scheduling oracle failed");
        }
        std::set<int32_t> indices;
        const double duration = number(meta, "duration_ms", true);
        const double activeMs = number(summary, "active_ms", true);
        const double drainMs = number(summary, "drain_ms", false);
        if (activeMs < duration || std::abs(number(summary, "items_per_second", true) *
            (activeMs + drainMs) / (number(summary, "items", true) * 1000) - 1) > 0.00002)
        {
            throw std::runtime_error("Invalid active window or scheduling rate");
        }
        const double gapLimit = (std::max)(100.0, (std::min)(1000.0, std::floor(duration / 4)));
        if (number(summary, "max_cpu_gap_ms", true) != gapLimit)
        {
            throw std::runtime_error("Scheduling CPU gap limit differs from requested window");
        }
        const double exactLimit = 9007199254740991.0;
        double produced = 0, consumed = 0;
        uint64_t activeSum = 0, activeConsumed = 0, least = UINT64_MAX, most = 0;
        const Json::Value& priority = output["lanes"][0u]["priority"];
        bool observedProgress = true;
        bool expectedStall = false;
        const int32_t mode = summary["mode"].asInt();
        const double apiLimit = (mode == 6 ? 256 :
            ((mode == 4 || mode == 5 || mode == 8 || mode == 9) ? 64 : 1));
        // 一次前缀消费在交还额度前收集整批。固定池还须扣除一个哨兵。
        const double capacity = whole(summary, "capacity", 20000000);
        if (capacity < 2)
        {
            throw std::runtime_error("Scheduling needs at least one usable slot");
        }
        const double consumerBatch = (std::min)(apiLimit, capacity - 1);
        // 固定池不封段。关闭预约时没有取消空洞，可以从累计消费数推算 256 槽的段界。
        const bool contiguous = consumerBatch > 1 && summary["cancelable"].asInt() == 0;
        // 输入起始位置和项数，返回最少非空调用次数。只有 255 项上限不能整除一段。
        const auto minimumCalls = [contiguous, consumerBatch](double start, double items) -> double
        {
            if (!contiguous)
            {
                return std::ceil(items / consumerBatch);
            }
            const double offset = std::fmod(start, 256);
            const double first = offset == 0 ? 0 : (std::min)(items, 256 - offset);
            items -= first;
            return std::ceil(first / consumerBatch) + std::floor(items / 256) * std::ceil(256 / consumerBatch) +
                std::ceil(std::fmod(items, 256) / consumerBatch);
        };
        const int32_t stalled = control ? static_cast<int32_t>(whole(meta, "stalled_lane", meta["producers"].asInt())) : -1;
        for (Json::Value::UInt i = 0; i < output["lanes"].size(); ++i)
        {
            const Json::Value& lane = output["lanes"][i];
            const int32_t index = static_cast<int32_t>(whole(lane, "index", 16));
            if (!indices.insert(index).second || index < 0 || index > meta["producers"].asInt())
            {
                throw std::runtime_error("Duplicate/invalid scheduling lane");
            }
            if (whole(lane, "consumer", 1) != (index == meta["producers"].asInt() ? 1 : 0))
            {
                throw std::runtime_error("Wrong consumer lane");
            }
            if (!priority.isNumeric() || !lane["priority"].isNumeric() || lane["priority"] != priority ||
                priority.asDouble() != std::floor(priority.asDouble()))
            {
                throw std::runtime_error("Scheduling lanes disagree on thread priority");
            }
            const double gap = number(lane, "sampled_cpu_gap_ms", false);
            const double progressGap = number(lane, "sampled_progress_gap_ms", false);
            number(lane, "cpu_ms", false);
            if (lane["progress_basis"].asString() != "success")
            {
                throw std::runtime_error("Scheduling progress requires a successful transfer");
            }
            const double attempts = whole(lane, "active_attempts", exactLimit), cycles = whole(lane, "cycles", exactLimit);
            const double active = whole(lane, "active_count", exactLimit), count = whole(lane, "count", exactLimit);
            const double totalAttempts = whole(lane, "attempts", exactLimit);
            const double full = whole(lane, "capacity_failures", totalAttempts);
            const double busy = whole(lane, "busy", totalAttempts);
            const double unavailable = whole(lane, "unavailable", totalAttempts);
            const double empty = whole(lane, "empty", totalAttempts);
            // 生产者和单项消费者仅在首次成功及 64 的倍数上报。批量消费可以跨过采样点。
            const bool consumer = lane["consumer"].asInt() != 0;
            const double batch = consumer ? consumerBatch : 1;
            // 先上报返回次数，再上报成功数。返回采样为 1 时最多完成 63 次，
            // 之后每 64 次采一次。不能把停表后的返回拿来证明先前有足够的调用。
            const double sampledLimit = attempts == 0 ? 0 : (attempts == 1 ? 63 : attempts + 63);
            if ((batch == 1 && active > 1 && std::fmod(active, 64) != 0) ||
                gap > activeMs || progressGap > activeMs || attempts > totalAttempts || active > count ||
                (attempts > 1 && std::fmod(attempts, 64) != 0))
            {
                throw std::runtime_error("Scheduling snapshot outside sampling bounds");
            }
            if (consumer)
            {
                const double nonempty = totalAttempts - empty;
                // 求上报时已完成的非空批次数范围。第一次上报就是首批，之后必须跨过 64 的倍数。
                // 上报后非空批次仍须能容纳剩余项，不能用最终排空数伪造活动进展。
                const double tail = count - active;
                const double lower = (std::max)(minimumCalls(0, active), nonempty - tail);
                const double crossed = active < 64 ? 1 : active - std::fmod(active, 64);
                // 首次上报为 1～3 项时，普通前缀接下来至多 7 次非空调用只能单取。
                // probeReadyEntrySpan 不走自适应预算。后续采样未记录批长，不推断其内部状态。
                const double singles = apiLimit == 64 && active > 0 && active < 4 ? (std::min)(tail, 7.0) : 0;
                const double remainingCalls = singles + minimumCalls(active + singles, tail - singles);
                const double upper = (std::min)(crossed, nonempty - remainingCalls);
                // 每段首 63 项不会跨 64 的采样点。只有整个队列的首批可例外上报。
                const double offset = std::fmod(active, 256);
                if (full || busy || unavailable || count < nonempty || nonempty < minimumCalls(0, count) ||
                    (contiguous && active > 256 && offset > 0 && offset < 64) ||
                    (active > 0 && (lower > upper || lower > sampledLimit)))
                {
                    throw std::runtime_error("Scheduling consumer count disagrees with nonempty calls");
                }
                consumed = count;
                activeConsumed = static_cast<uint64_t>(active);
            }
            else
            {
                if (empty || active > sampledLimit || totalAttempts - full - busy - unavailable != count ||
                    ((mode == 0 || mode == 1 || mode == 5 || mode == 7) && totalAttempts != count))
                {
                    throw std::runtime_error("Scheduling producer count disagrees with returned statuses");
                }
                if (count > exactLimit - produced)
                {
                    throw std::runtime_error("Scheduling producer sum exceeds exact integer range");
                }
                produced += count;
                const uint64_t submitted = static_cast<uint64_t>(active);
                activeSum += submitted;
                least = (std::min)(least, submitted);
                most = (std::max)(most, submitted);
            }
            if (index == stalled)
            {
                expectedStall = gap > gapLimit;
            }
            observedProgress = observedProgress && gap <= gapLimit && attempts > 0 && cycles > 0 && active > 0;
        }
        // 先采生产者再采消费者。除可用槽位外，允许消费进度未到下一个采样点，
        // 以及最后一批已归还槽位但尚未上报。反向差值会受采样线程被抢占影响。
        const uint64_t unreported = activeConsumed == 0 ? 0 : 63 - activeConsumed % 64;
        if (activeSum > activeConsumed + unreported + static_cast<uint64_t>(capacity - 1 + consumerBatch))
        {
            throw std::runtime_error("Scheduling backlog exceeds usable slots and reporting allowance");
        }
        if (produced != consumed || produced != whole(summary, "items", exactLimit) ||
            consumed != whole(summary, "consumed", exactLimit) || whole(summary, "valid", 1) != (negative ? 0 : 1))
        {
            throw std::runtime_error("Scheduling totals or final verdict disagree with lane evidence");
        }
        const uint64_t lanes = meta["producers"].asUInt();
        if (whole(summary, "least_active", exactLimit) != least || whole(summary, "most_active", exactLimit) != most ||
            whole(summary, "active_total", exactLimit) != activeSum)
        {
            throw std::runtime_error("Producer share summary disagrees with active counts");
        }
        if (duration >= 2000 && (least * lanes * 5 < activeSum * 4 || most * lanes * 5 > activeSum * 6))
        {
            observedProgress = false;
        }
        if ((control && !expectedStall) || observedProgress != (summary["progress_valid"].asDouble() == 1))
        {
            throw std::runtime_error("Scheduling lane progress disagrees with summary");
        }
    }
    else if (kind == "core")
    {
        std::set<int32_t> expected;
        for (Json::Value::UInt i = 0; i < meta["ids"].size(); ++i)
        {
            expected.insert(meta["ids"][i].asInt());
        }
        if (cancelling && drained && ordinaryPair && passed.empty() && expected.size() == 1)
        {
            minimumSeconds += steadyNs * 1e-9;
        }
        else if (code || started || expected.empty() || passed != expected ||
            sawNotification != (expected.count(9) != 0) || completedWindows != windows || (timed && !ordinaryPair) ||
            (meta["require_summary"].asBool() && completions != 1))
        {
            throw std::runtime_error("Core selection and PASS IDs disagree");
        }
    }
    else if (kind == "module" || kind == "demo")
    {
        if (code != 0 || completions != 1)
        {
            throw std::runtime_error("Missing or repeated completion evidence");
        }
    }
    else if (code != meta.get("expected_exit", 0).asInt() || (benchmarkProbe && completions != 1))
    {
        throw std::runtime_error("Unexpected child exit");
    }
    // 同一个命令的阶段、线程、子场景均已核验，整个计时用例只登记一次。
    if (!diagnostic(meta) && (kind == "shared-ptr" || (kind == "performance" && suite != "extra")))
    {
        Json::Value entry = meta;
        entry["case_id"] = kind == "shared-ptr" ? 46 : std::atoi(suite.c_str());
        entry["verdict"] = "PASS";
        output["cases"].append(entry);
    }
    // 独立阶段串行相加，并行阶段只取较慢的一端。给秒数字段的十进制往返保留舍入余量。
    for (Json::Value::UInt i = 0; i < output["cases"].size(); ++i)
    {
        minimumSeconds += output["cases"][i].get("elapsed_ns", 0.0).asDouble() * 1e-9;
    }
    for (Json::Value::UInt i = 0; i < output["samples"].size(); ++i)
    {
        const Json::Value& row = output["samples"][i];
        if (kind == "shared-ptr")
        {
            const double push = row["producer_seconds"].asDouble(), pop = row["consumer_seconds"].asDouble();
            minimumSeconds += row["phase"] == "separate" ? push + pop : (std::max)(push, pop);
        }
        else if (kind == "scheduling")
        {
            minimumSeconds += (row["active_ms"].asDouble() + row["drain_ms"].asDouble()) * 1e-3;
        }
        else
        {
            minimumSeconds += row.get("elapsed_ns", 0.0).asDouble() * 1e-9;
        }
    }
    if (childSeconds != -1 && (!std::isfinite(childSeconds) || childSeconds < 0 || childSeconds + 1e-6 < minimumSeconds))
    {
        throw std::runtime_error("Child duration shorter than its measured phases");
    }
    return output;
}

double LockFreeQueueTestResults::median(std::vector<double>& values)
{
    if (values.empty())
    {
        throw std::runtime_error("Empty median");
    }
    for (size_t i = 0; i < values.size(); ++i)
    {
        if (!std::isfinite(values[i]))
        {
            throw std::runtime_error("Nonfinite median");
        }
    }
    std::sort(values.begin(), values.end());
    size_t middle = values.size() / 2;
    return values.size() % 2 ? values[middle] : values[middle - 1] / 2 + values[middle] / 2;
}

const char* LockFreeQueueTestResults::rangeEvidence(size_t leftCount, double leftMin, double leftMax,
    size_t rightCount, double rightMin, double rightMax)
{
    if (leftCount < 2 || rightCount < 2)
    {
        return "single_sample";
    }
    return leftMin > rightMax || rightMin > leftMax ? "separate_ranges" : "overlapping_ranges";
}

void LockFreeQueueTestResults::rates(Json::Value& row, double extra)
{
    if (!row.isMember("elapsed_ns"))
    {
        return;
    }
    if (row.isMember("items") == row.isMember("operations"))
    {
        throw std::runtime_error("Expected exactly one workload count");
    }
    const double count = number(row, row.isMember("items") ? "items" : "operations", true);
    const double elapsed = number(row, "elapsed_ns", true);
    if (!std::isfinite(extra) || extra < 0 || !std::isfinite(elapsed + extra))
    {
        throw std::runtime_error("Invalid timed operation count/duration");
    }
    if (row.isMember("producer_elapsed_ns"))
    {
        row["producer_rate_per_second"] = count * 1e9 / number(row, "producer_elapsed_ns", true);
        if (number(row, "consumer_elapsed_ns", false) > 0)
        {
            row["consumer_rate_per_second"] = count * 1e9 / number(row, "consumer_elapsed_ns", true);
        }
    }
    row["rate_per_second"] = count * 1e9 / elapsed;
    row["complete_rate_per_second"] = count * 1e9 / (elapsed + extra);
    row["extra_maintenance_ns"] = extra;
    // 工作单位与吞吐的分母一致。明确知道成功收发次数时，另报单次成功收发成本。
    double transfers = 0;
    const std::string scenario = row.get("case", "").asString();
    if (row.isMember("timed_pushes") && row.isMember("timed_pops"))
    {
        // 峰谷场景初始积压不计入生产量，只计入出队量。
        transfers = number(row, "timed_pushes", false) + number(row, "timed_pops", true);
        row["dequeue_rate_per_second"] = number(row, "timed_pops", true) * 1e9 / elapsed;
    }
    else if (scenario.find("PRODUCERS_ONLY") == 0)
    {
        transfers = count;
    }
    else if (row.isMember("width") || row.get("suite", "").asString() == "38" ||
        scenario.find("payload_") == 0 || scenario.find("push_pop_empty_cycle_r") == 0)
    {
        transfers = count * 2;
    }
    else if (row.isMember("consumer_elapsed_ns"))
    {
        transfers = row["consumer_elapsed_ns"].asDouble() > 0 ? count * 2 : count;
    }
    if (transfers > 0)
    {
        row["timed_transfers"] = transfers;
    }
    if (row.isMember("cpu_ns"))
    {
        const double cpu = number(row, "cpu_ns", false);
        // 保留原始计数。短窗口未跨过 CPU 计时刻度，不能据此计算零成本。
        if (cpu == 0)
        {
            return;
        }
        row["cpu_ns_per_work_unit"] = cpu / count;
        if (transfers > 0)
        {
            row["cpu_ns_per_transfer"] = cpu / transfers;
        }
    }
}

void LockFreeQueueTestResults::csv(const std::string& path, const Json::Value& rows)
{
    std::set<std::string> names;
    for (Json::Value::UInt i = 0; i < rows.size(); ++i)
    {
        std::vector<std::string> keys = rows[i].getMemberNames();
        names.insert(keys.begin(), keys.end());
    }
    std::ostringstream output;
    output << "\xef\xbb\xbf" << std::setprecision(17);
    for (std::set<std::string>::const_iterator key = names.begin(); key != names.end(); ++key)
    {
        if (key != names.begin())
        {
            output << ',';
        }
        output << *key;
    }
    output << "\r\n";
    for (Json::Value::UInt i = 0; i < rows.size(); ++i)
    {
        for (std::set<std::string>::const_iterator key = names.begin(); key != names.end(); ++key)
        {
            if (key != names.begin())
            {
                output << ',';
            }
            const Json::Value& value = rows[i][*key];
            if (value.isNull())
            {
                output << "N/A";
            }
            else if (value.isNumeric())
            {
                output << value.asDouble();
            }
            else if (value.isBool())
            {
                output << (value.asBool() ? 1 : 0);
            }
            else
            {
                std::string text = value.isString() ? value.asString() : Json::FastWriter().write(value);
                output << '"';
                for (size_t j = 0; j < text.size(); ++j)
                {
                    if (text[j] == '"')
                    {
                        output << '"';
                    }
                    output << text[j];
                }
                output << '"';
            }
        }
        output << "\r\n";
    }
    LockFreeQueueTestTool::write(path, output.str());
}

Json::Value LockFreeQueueTestResults::verifyReceipt(const std::string& batch, const Json::Value& record,
    const Json::Value& expected, const Json::Value& hashes)
{
    typedef LockFreeQueueTestTool IO;
    if (record["validated_exit"] != Json::Value(0) || record["timeout"] != Json::Value(false) ||
        !record["seconds"].isNumeric() || record["seconds"].isBool() ||
        !std::isfinite(record["seconds"].asDouble()) || record["seconds"].asDouble() < 0 ||
        !expected["timeout_seconds"].isInt() || record["seconds"].asDouble() >= expected["timeout_seconds"].asInt() ||
        !expected["cwd"].isString() || record["cwd"] != expected["cwd"] || !expected["command"].isArray() ||
        expected["command"].empty() || !expected["command"][0u].isString() ||
        record["launch_cwd"] != IO::path(IO::parent(expected["command"][0u].asString())) ||
        !record["exit"].isInt() || record["exit"] != Json::Value(record["exit"].asInt()) ||
        (expected["meta"].isMember("steady_seconds") && record["exit"] == Json::Value(3)) ||
        record.isMember("not_run") || record.isMember("cancelled") || record.isMember("validation_error") ||
        record["label"] != expected["label"])
    {
        throw std::runtime_error("Missing or failed completion evidence");
    }
    const std::string label = expected["label"].asString();
    const char* artifacts[] = {"binary", "provider"};
    for (size_t i = 0; i < 2; ++i)
    {
        if (expected["meta"].isMember(artifacts[i]))
        {
            const std::string file = expected["meta"][artifacts[i]].asString();
            IO::inside(file, batch);
            if (file.size() <= batch.size() || !hashes.isMember(file.substr(batch.size() + 1)))
            {
                throw std::runtime_error("Build artifact missing from frozen manifest: " + file);
            }
        }
    }
    if (record["meta"] != expected["meta"] || record["command"] != expected["command"] ||
        record["relative_log"] != label + ".raw.log")
    {
        throw std::runtime_error("Recorded command differs from matrix");
    }
    std::string log = IO::join(batch, record["relative_log"].asString());
    IO::inside(log, batch);
    std::string raw = IO::read(log);
    if (IO::digest(raw) != record["sha256"].asString())
    {
        throw std::runtime_error("Raw log identity changed");
    }
    Json::Value parsed = parse(raw, record["meta"], record["exit"].asInt(), record["seconds"].asDouble());
    // 对原始日志重新解析，逐项核对首次规范序列化的摘要，避免大量重复明细。
    if (IO::digest(Json::FastWriter().write(parsed)) != record["parsed_sha256"].asString())
    {
        throw std::runtime_error("Raw log and stored parsed evidence disagree");
    }
    return parsed;
}

void LockFreeQueueTestResults::verifyFrozen(const std::string& batch, const Json::Value& hashes)
{
    if (!hashes.isObject() || !hashes.isMember("host/LockFreeQueueTestTool.exe") ||
        !hashes.isMember("environment.json") || !hashes.isMember("plan.json"))
    {
        throw std::runtime_error("Missing frozen parser, environment or plan identity");
    }
    std::vector<std::string> names = hashes.getMemberNames();
    for (size_t i = 0; i < names.size(); ++i)
    {
        std::string file = LockFreeQueueTestTool::join(batch, names[i]);
        LockFreeQueueTestTool::inside(file, batch);
        if (LockFreeQueueTestTool::digest(LockFreeQueueTestTool::read(file)) != hashes[names[i]].asString())
        {
            throw std::runtime_error("Frozen input/binary changed: " + names[i]);
        }
    }
}

void LockFreeQueueTestResults::summarize(const std::string& batch, const Json::Value* frozen)
{
    typedef LockFreeQueueTestTool IO;
    const std::string comparison = IO::join(batch, "comparison.json");
    if (IO::exists(comparison))
    {
        // 数组表示完整导出。读取计划和回执前先将旧结论置空，失败时不能沿用它。
        IO::save(comparison, Json::Value());
    }
    Json::Value plan = IO::load(IO::join(batch, "plan.json"));
    Json::Value commands = IO::load(IO::join(batch, "commands.json")), data;
    if (!plan.isArray() || !commands.isArray() || plan.empty() || commands.size() != plan.size())
    {
        throw std::runtime_error("Incomplete matrix; cannot summarize as complete");
    }
    Json::Value identities = IO::load(IO::join(batch, "frozen-hashes.json"));
    if (identities.isMember("host/LockFreeQueueTestTool.exe") &&
        IO::digest(IO::read(IO::executable())) != identities["host/LockFreeQueueTestTool.exe"].asString())
    {
        throw std::runtime_error("Parser identity differs; run the frozen host/LockFreeQueueTestTool.exe summarize");
    }
    if (frozen && *frozen != identities)
    {
        throw std::runtime_error("Frozen manifest changed before export");
    }
    verifyFrozen(batch, identities);
    bool workload = false;
    std::map<std::string, Json::Value::UInt> planned;
    for (Json::Value::UInt j = 0; j < plan.size(); ++j)
    {
        const std::string kind = plan[j]["meta"]["kind"].asString();
        workload = workload || (!kind.empty() && kind != "build" && kind != "cli");
        if (!planned.emplace(plan[j]["label"].asString(), j).second)
        {
            throw std::runtime_error("Duplicate planned command");
        }
    }
    if (!workload)
    {
        throw std::runtime_error("No workload in frozen plan");
    }
    // 每个场景只保留计算中位数所需的数值序列，原始行按表分段导出。
    typedef std::map<std::string, LockFreeQueueTestMetrics> Versions;
    std::map<std::string, Versions> groups;
    std::map<std::string, size_t> parts;
    std::set<int32_t> distinct;
    size_t executions = 0;
    std::string reports = IO::join(batch, "reports");
    std::map<std::string, Json::Value> keys;
    const char* keyFields[] = {"kind", "case_id", "arch", "configuration", "profile", "preallocated", "suite", "case", "cycle", "phase", "mode", "producers", "mask", "cancelable", "capacity", "call", "actual_call", "operation", "index", "consumer"};
    for (Json::Value::UInt i = 0; i < commands.size(); ++i)
    {
        const Json::Value& record = commands[i];
        std::string label = record["label"].asString();
        const auto command = planned.find(label);
        if (command == planned.end())
        {
            throw std::runtime_error("Unknown or duplicate completed command");
        }
        const Json::Value& expected = plan[command->second];
        planned.erase(command);
        Json::Value parsed = verifyReceipt(batch, record, expected, identities);
        // 维护时间只归入同一进程、同一场景和同一周期，空周期与第零周期分开。
        typedef std::pair<Json::Value, Json::Value> MaintenanceKey;
        std::map<MaintenanceKey, double> costs;
        const Json::Value& maintenance = parsed["maintenance"];
        for (Json::Value::UInt m = 0; m < maintenance.size(); ++m)
        {
            const Json::Value& cost = maintenance[m];
            costs[MaintenanceKey(cost["case"], cost["cycle"])] += cost["elapsed_ns"].asDouble();
        }
        const std::vector<std::string> tables = parsed.getMemberNames();
        for (size_t t = 0; t < tables.size(); ++t)
        {
            const std::string& table = tables[t];
            Json::Value& rows = parsed[table];
            for (Json::Value::UInt j = 0; j < rows.size(); ++j)
            {
                Json::Value& page = data[table];
                if (page.size() == 8192)
                {
                    csv(IO::join(reports, table + "-raw-" + IO::integer(++parts[table]) + ".csv"), page);
                    page.clear();
                }
                page.append(rows[j]);
                if (table == "cases")
                {
                    ++executions;
                    distinct.insert(rows[j]["case_id"].asInt());
                    continue;
                }
                if (table == "maintenance" || table == "pools")
                {
                    continue;
                }
                // page 已保留原始记录，派生指标只写入待汇总的本进程副本。
                const Json::Value& row = rows[j];
                Json::Value key;
                if (row["phase_group"].asString() == "preflight" || row.get("exclude_from_concurrent", false).asBool())
                {
                    continue;
                }
                key["table"] = table;
                key["counted"] = row["counted"];
                for (size_t k = 0; k < sizeof(keyFields) / sizeof(keyFields[0]); ++k)
                {
                    key[keyFields[k]] = row[keyFields[k]];
                }
                if (row["suite"].asString() == "38" && row["reference"].asBool())
                {
                    // 加锁列表没有容量上限和池策略，保留原始观测，不计算有界池相对倍率。
                    key["profile"] = "unbounded_list";
                }
                if (table == "samples")
                {
                    double extra = 0;
                    if (!costs.empty())
                    {
                        const auto cost = costs.find(MaintenanceKey(row["case"], row["cycle"]));
                        if (cost != costs.end())
                        {
                            extra = cost->second;
                        }
                    }
                    rates(rows[j], extra);
                }
                // 观察、生命周期及补充路径固定调用同一接口，不能按入队变体制造差异。
                const std::string scenarioName = row["case"].isString() ? row["case"].asString() : "";
                if (scenarioName == "default_construct_destroy")
                {
                    // 每个对象都核对有效性。标准列表无池快照，不给出不同观测成本的倍率。
                    key["construction_checks"] = row["reference"].asBool() ? "empty" : "capacity_and_empty";
                }
                if (scenarioName == "configured_destroy_init" || scenarioName == "destroy_65536")
                {
                    // 链表适配器只清空容器，不能与节点池的销毁和重建计算相对倍率。
                    key["lifecycle"] = row["reference"].asBool() ? "list_clear" : "pool_destroy";
                }
                const bool extra = row["suite"].asString() == "extra";
                if (extra && (scenarioName == "default_construct_destroy" || scenarioName == "growth_allocate_publish" ||
                    scenarioName == "full_pool_reject" || scenarioName == "shrink_detach_free_budget256" ||
                    scenarioName == "direct_destroy_256kb_payload" || scenarioName == "pop_destroy_256kb_payload"))
                {
                    key["profile"] = "independent";
                }
                if (extra && scenarioName == "full_pool_failure")
                {
                    key["profile"] = row["expected_profile"].asInt() == 0 ? "fixed2_threshold0" : "fixed2_threshold1";
                }
                const bool processSnapshot = extra && table == "resources" && scenarioName.empty();
                if (processSnapshot)
                {
                    // 每个进程的资源读数受整段负载影响，区分完整与精简批次并保留实际变体。
                    key["include_common"] = row.get("include_common", true);
                    key["include_rejection"] = row.get("include_rejection", true);
                    key["include_probes"] = row.get("include_probes", key["include_common"]);
                    key["include_constructor"] = row.get("include_constructor", key["include_common"]);
                }
                const bool sharedOperation = extra && !processSnapshot &&
                    scenarioName.find("burst") != 0 && scenarioName.find("payload_") != 0;
                std::string encoded = Json::FastWriter().write(key), version = row["version"].asString();
                if (sharedOperation && version != "std_list_mutex")
                {
                    version = "current";
                }
                if (row.isMember("actual_call") && !row["actual_call"].isNull())
                {
                    version = row["actual_call"].asString();
                }
                keys.emplace(encoded, key);
                LockFreeQueueTestMetrics& series = groups[encoded][version];
                ++series.m_samples;
                if (row["round"].isNumeric())
                {
                    series.m_rounds.insert(row["round"].asInt());
                }
                for (const auto& name : row.getMemberNames())
                {
                    // 本仓库的 JsonCpp 把布尔值也视作整数。轮换的调度标记只用于分组和原始记录，不是性能指标。
                    if (!row[name].isBool() && row[name].isNumeric() && !key.isMember(name) && name != "round" && name != "iterations" && name != "expected_variant" &&
                        name != "expected_profile" && name != "cpu_begin" && name != "cpu_end" && name != "cpu_metrics_available" &&
                        name != "valid" && name != "order_valid" && name != "progress_valid" && name != "in_time" &&
                        name != "drained" && name != "overlap" && name != "status" && name != "priority")
                    {
                        series.m_values[name].push_back(row[name].asDouble());
                    }
                }
            }
        }
    }
    for (const std::string& table : data.getMemberNames())
    {
        const std::string suffix = parts[table] ? "-" + IO::integer(parts[table] + 1) : "";
        csv(IO::join(reports, table + "-raw" + suffix + ".csv"), data[table]);
    }
    if (executions)
    {
        std::cout << "CASES distinct=" << distinct.size() << " executions=" << executions << " failed=0" << std::endl;
    }
    Json::Value summary(Json::arrayValue);
    for (auto group = groups.begin(); group != groups.end(); ++group)
    {
        Json::Value out = keys[group->first];
        std::set<std::string> metrics;
        std::map<std::string, std::map<std::string, double>> medians;
        for (Versions::iterator version = group->second.begin(); version != group->second.end(); ++version)
        {
            const size_t samples = version->second.m_samples;
            const size_t rounds = version->second.m_rounds.empty() ? samples : version->second.m_rounds.size();
            out[version->first + "_sample_count"] = static_cast<int32_t>(samples);
            out[version->first + "_round_count"] = static_cast<int32_t>(rounds);
            for (auto& field : version->second.m_values)
            {
                const std::string& metric = field.first;
                std::vector<double>& values = field.second;
                if (metric == "cpu_milliseconds" || metric == "cpu_ms" || metric == "cpu_ns" ||
                    metric == "cpu_ns_per_work_unit" || metric == "cpu_ns_per_transfer")
                {
                    const bool derived = metric == "cpu_ns_per_work_unit" || metric == "cpu_ns_per_transfer";
                    const auto& raw = derived ? version->second.m_values.at("cpu_ns") : values;
                    const size_t unresolved = std::count(raw.begin(), raw.end(), 0.0);
                    const std::string prefix = version->first + "_" + metric;
                    out[prefix + "_valid_samples"] = static_cast<int32_t>(raw.size() - unresolved);
                    if (unresolved)
                    {
                        // 不丢弃零值后仅以正值计算中位数，整组保留原始行和低于分辨率的数量。
                        out[prefix + "_below_resolution"] = static_cast<int32_t>(unresolved);
                        continue;
                    }
                }
                else if (values.size() != samples)
                {
                    throw std::runtime_error("Metric missing in one round: " + metric);
                }
                double value = median(values);
                // 一次成功操作可能跨不过计时刻度。保留零分位数，禁止解释成零耗时或 100% 提升。
                const bool latency = metric == "q1_ns" || metric == "median_ns" || metric == "q3_ns" ||
                    metric == "p50_ns" || metric == "p95_ns" || metric == "p99_ns" ||
                    metric == "max_ns" || metric == "first_pop_seconds" ||
                    (metric == "first_pop_ns" && out["case"].asString().find("REGISTERED_PRODUCERS") != 0 &&
                        out["case"].asString().find("producer") != 0);
                if (latency && value == 0)
                {
                    out[version->first + "_" + metric + "_below_resolution"] = static_cast<int32_t>(
                        std::count(values.begin(), values.end(), 0.0));
                }
                else
                {
                    medians[version->first][metric] = value;
                }
                metrics.insert(metric);
                out[version->first + "_" + metric] = value;
                out[version->first + "_" + metric + "_min"] = values.front();
                out[version->first + "_" + metric + "_max"] = values.back();
                if (values.size() > 1 && value > 0)
                {
                    const double spread = values.back() - values.front();
                    out[version->first + "_" + metric + "_spread_percent"] = 100 * spread / value;
                }
            }
        }
        // 子集也可比较。只以选中的队列入口为分子，始终保持参照方向。
        std::string candidate;
        for (const char* call : {"current", "push", "tryPush", "producer_tryPush", "producer_push"})
        {
            if (medians.count(call))
            {
                candidate = call;
                break;
            }
        }
        if (medians.count(candidate))
        {
            for (std::map<std::string, std::map<std::string, double>>::const_iterator reference = medians.begin(); reference != medians.end(); ++reference)
            {
                if (reference->first == candidate)
                {
                    continue;
                }
                for (std::set<std::string>::const_iterator metric = metrics.begin(); metric != metrics.end(); ++metric)
                {
                    // 分配跟踪增加共享写入，保留该轮的原始观测及分布，只比较分配和空间指标。
                    if (out["counted"].asBool() && *metric != "allocations" && *metric != "allocated_bytes")
                    {
                        continue;
                    }
                    std::string label = *metric + "_" + candidate + "_vs_" + reference->first + "_percent";
                    if (medians[candidate].count(*metric) && reference->second.count(*metric) && reference->second.find(*metric)->second != 0)
                    {
                        out[label] = (medians[candidate][*metric] / reference->second.find(*metric)->second - 1) * 100;
                        const std::string left = candidate + "_" + *metric, right = reference->first + "_" + *metric;
                        out[label + "_evidence"] = rangeEvidence(group->second.at(candidate).m_values.at(*metric).size(),
                            out[left + "_min"].asDouble(), out[left + "_max"].asDouble(),
                            group->second.at(reference->first).m_values.at(*metric).size(), out[right + "_min"].asDouble(), out[right + "_max"].asDouble());
                    }
                    else
                    {
                        out[label] = Json::Value();
                    }
                }
            }
        }
        summary.append(out);
    }
    csv(IO::join(reports, "comparison.csv"), summary);
    Json::Value wave(Json::arrayValue);
    for (Json::Value::UInt i = 0; i < summary.size(); ++i)
    {
        if (summary[i]["suite"].asString() == "40")
        {
            wave.append(summary[i]);
        }
    }
    csv(IO::join(reports, "wave750-1000-500.csv"), wave);
    IO::save(comparison, summary);
    std::cout << "EXPORTED " << summary.size() << " comparison rows; positive percent means larger metric (cost increases are worse)." << std::endl;
}