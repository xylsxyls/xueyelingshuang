#include "NetRunnerSelfTest.h"
#include "NetTestProbeCatalog.h"
#include "NetTestBatch.h"
#include "NetGatewayTestRunner.h"
#include "NetGatewayTestPlatform.h"
#include "NetTestProcess.h"
#include "NetTestProcessStartTest.h"
#include "NetIsolatedTest.h"
#include "NetGatewayProcessSuite.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <sstream>
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <future>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <unistd.h>
#endif

/** 核对真实进程等待所共用的判定内核，模拟观察和调度跨过截止
@return 所有迟到结果均拒绝，零期限保留一次查询语义时 true
*/
static bool ProcessWaitDeadlineChecks()
{
    for (uint32_t scenario = 0; scenario < 8; ++scenario)
    {
        uint64_t now = 1000;
        uint32_t calls = 0, sleeps = 0, clocks = 0;
        // 无参数；返回受控单调毫秒值，在场景5的第二次取时推进到1001，以检查截止边界。
        const auto clock = [&]() {
            ++clocks;
            if (scenario == 5 && clocks == 2) { now = 1001; }
            return now;
        };
        // 无参数；递增calls并按场景推进now，返回1为观察到退出、0为仍运行。
        const auto observe = [&]() {
            ++calls;
            if (scenario == 1 || scenario == 3) { now = 1001; }
            if (scenario == 2) { now = 1002; }
            return scenario == 3 || scenario == 4 || scenario == 7 ? 0 : 1;
        };
        // 无参数、无返回值；记录一次等待并推进受控时钟，不执行真实睡眠。
        const auto sleep = [&]() { ++sleeps; now = 1001; };
        const int32_t result = NetTestProcess::waitObserved(scenario >= 6 ? 0 : 1, observe, clock, sleep);
        const int32_t expected = scenario == 0 || scenario == 6 ? 1 : 0;
        if (result != expected || calls != (scenario == 5 ? 0U : 1U) ||
            sleeps != (scenario == 4 ? 1U : 0U) || (scenario >= 6 && clocks != 0))
        {
            return false;
        }
    }
    return true;
}

/** 固定独立预期验证执行器的实际排序，覆盖类型交错与指定模式
@return 清单内容完整、全量按类型分组且其他模式按ID返回true
*/
static bool RunnerSelectionOrderChecks()
{
    const NetGatewayTestEntry entries[] = {
        { 6, "瞬时六", false, nullptr, 0 }, { 2, "压力二", true, nullptr, 0 },
        { 3, "瞬时三", false, nullptr, 0 }, { 5, "压力五", true, nullptr, 0 },
        { 1, "瞬时一", false, nullptr, 0 }, { 4, "压力四", true, nullptr, 0 }
    };
    const int expected[][6] = { { 1, 2, 3, 4, 5, 6 }, { 1, 3, 6, 2, 4, 5 } };
    for (size_t mode = 0; mode < 2; ++mode)
    {
        std::vector<const NetGatewayTestEntry*> selected;
        for (size_t index = 0; index < 6; ++index)
        {
            selected.push_back(&entries[index]);
        }
        NetGatewaySortTestEntries(selected, mode != 0);
        for (size_t index = 0; index < 6; ++index)
        {
            if (selected[index]->m_id != expected[mode][index])
            {
                return false;
            }
        }
    }
    return true;
}

/** 读取受控小文本，保留UTF8路径和内容，不把读取失败当作空文本
@param [in] path UTF8路径
@param [out] text 完整文本
@return 文件可完整读取且不超过16MiB返回true
*/
static bool ReadRunnerText(const std::string& path, std::string& text)
{
    std::vector<uint8_t> bytes;
    if (!CSystem::readBinaryFile(CStringManager::Utf8ToUnicode(path), 16 * 1024 * 1024, bytes))
    {
        return false;
    }
    text.assign(bytes.begin(), bytes.end());
    return true;
}

bool NetRunnerSelfTest::declarations(const std::string& source, std::vector<std::string>& result)
{
    std::string clean;
    for (size_t index = 0; index < source.size();)
    {
        if (source.compare(index, 2, "/*") == 0)
        {
            const size_t end = source.find("*/", index + 2);
            if (end == std::string::npos)
            {
                return false;
            }
            clean += ' ';
            index = end + 2;
        }
        else if (source.compare(index, 2, "//") == 0)
        {
            const size_t end = source.find('\n', index + 2);
            clean += ' ';
            index = end == std::string::npos ? source.size() : end + 1;
        }
        else
        {
            clean += source[index++];
        }
    }
    const size_t begin = clean.find("public:");
    const size_t end = begin == std::string::npos ? std::string::npos : clean.find("private:", begin);
    if (begin == std::string::npos || end == std::string::npos)
    {
        return false;
    }
    clean = clean.substr(begin + 7, end - begin - 7);
    const char* owners[] = { "NetPeerNetSender", "NetWorkNetSender" };
    for (size_t owner = 0; owner < 2; ++owner)
    {
        const std::string from(owners[owner]);
        for (size_t position = clean.find(from); position != std::string::npos; position = clean.find(from, position + 9))
        {
            clean.replace(position, from.size(), "NetSender");
        }
    }
    std::vector<std::string> parsed;
    size_t position = 0;
    for (;;)
    {
        const size_t semicolon = clean.find(';', position);
        const std::string section = clean.substr(position, semicolon == std::string::npos ?
            std::string::npos : semicolon - position);
        std::istringstream words(section);
        std::string word;
        std::string item;
        while (words >> word)
        {
            if (!item.empty())
            {
                item += ' ';
            }
            item += word;
        }
        if (semicolon == std::string::npos)
        {
            if (!item.empty())
            {
                return false;
            }
            break;
        }
        if (item.empty())
        {
            return false;
        }
        parsed.push_back(item);
        position = semicolon + 1;
    }
    // 三个门面均为非虚函数；声明顺序不影响调用契约。保留重复项以检查数量。
    std::sort(parsed.begin(), parsed.end());
    result.swap(parsed);
    return !result.empty();
}

bool NetRunnerSelfTest::contracts(const std::string& repository)
{
    const char* owners[] = { "NetSender", "NetPeer", "NetWork" };
    std::vector<std::string> reference;
    for (size_t owner = 0; owner < 3; ++owner)
    {
        const std::string name(owners[owner]);
        std::string source;
        std::vector<std::string> actual;
        if (!ReadRunnerText(repository + "/src/" + name + "/" + name + "/src/NetSender.h", source) ||
            !declarations(source, actual) || (owner != 0 && actual != reference))
        {
            return false;
        }
        reference.swap(actual);
    }
    // 反例检查独立于生产头，防止比较器漏掉参数类型、默认值或限定符
    std::vector<std::string> first;
    std::vector<std::string> same;
    std::vector<std::string> changed;
    return declarations("public: int a(); void b(); private:", first) &&
        declarations("public: void b(); int a(); private:", same) && first == same &&
        declarations("public: int a(); int a(); private:", changed) && first != changed &&
        declarations("public: int run(int count = 1) const; private:", first) &&
        declarations("public: /* comment */ int run(int count = 1) const; // comment\nprivate:", same) &&
        declarations("public: int run(unsigned count = 1) const; private:", changed) &&
        first == same && first != changed &&
        declarations("public: int run(int count = 2) const; private:", changed) && first != changed &&
        declarations("public: int run(int count = 1); private:", changed) && first != changed;
}

bool NetRunnerSelfTest::reportMatches(const std::string& text, const std::vector<std::string>& expectedRows)
{
    std::istringstream lines(text);
    std::string line;
    if (!std::getline(lines, line) || line != "id,name,state,duration_ms,detail")
    {
        return false;
    }
    std::vector<std::string> rows;
    const char* states[] = { "PASS", "FAIL", "CANCELLED", "NOT_RUN" };
    size_t counts[] = { 0, 0, 0, 0 };
    bool total = false;
    while (std::getline(lines, line))
    {
        if (total || line.empty())
        {
            return false;
        }
        if (line.compare(0, 6, "TOTAL,") == 0)
        {
            std::string expected = "TOTAL," + std::to_string(rows.size());
            for (size_t state = 0; state < 4; ++state)
            {
                expected += std::string(",") + states[state] + "," + std::to_string(counts[state]);
            }
            if (line != expected)
            {
                return false;
            }
            total = true;
            continue;
        }
        std::vector<std::string> fields;
        size_t position = 0;
        for (;;)
        {
            std::string field;
            if (position < line.size() && line[position] == '"')
            {
                ++position;
                bool closed = false;
                while (position < line.size())
                {
                    const char byte = line[position++];
                    if (byte != '"')
                    {
                        field += byte;
                    }
                    else if (position < line.size() && line[position] == '"')
                    {
                        field += '"';
                        ++position;
                    }
                    else
                    {
                        closed = true;
                        break;
                    }
                }
                if (!closed || (position < line.size() && line[position] != ','))
                {
                    return false;
                }
            }
            else
            {
                while (position < line.size() && line[position] != ',')
                {
                    if (line[position] == '"')
                    {
                        return false;
                    }
                    field += line[position++];
                }
            }
            fields.push_back(field);
            if (position == line.size())
            {
                break;
            }
            ++position;
        }
        if (fields.size() != 5 || fields[0].empty() || fields[1].empty() || fields[3].empty() ||
            fields[0].find_first_not_of("0123456789") != std::string::npos ||
            fields[3].find_first_not_of("0123456789") != std::string::npos)
        {
            return false;
        }
        size_t state = 0;
        while (state < 4 && fields[2] != states[state])
        {
            ++state;
        }
        if (state == 4)
        {
            return false;
        }
        ++counts[state];
        rows.push_back(fields[0] + ":" + fields[2]);
    }
    return total && rows == expectedRows;
}

bool NetRunnerSelfTest::nativeReport(const std::string& listing, const std::string& report)
{
    std::istringstream lines(listing);
    std::vector<std::string> expected;
    std::vector<std::string> stress;
    std::string line;
    uint32_t previous = 0;
    while (std::getline(lines, line))
    {
        std::istringstream fields(line);
        std::string id;
        std::string name;
        uint32_t value = 0;
        if (!(fields >> id >> name) || id.empty() || id.find_first_not_of("0123456789") != std::string::npos)
        {
            return false;
        }
        std::istringstream number(id);
        if (!(number >> value) || value <= previous || std::to_string(value) != id)
        {
            return false;
        }
        std::string kind, trailing;
        while (fields >> trailing)
        {
            kind = trailing;
        }
        if (kind != "instant" && kind != "stress")
        {
            return false;
        }
        previous = value;
        (kind == "stress" ? stress : expected).push_back(id + ":PASS");
    }
    expected.insert(expected.end(), stress.begin(), stress.end());
    return !expected.empty() && reportMatches(report, expected);
}

bool NetRunnerSelfTest::validatePlatformCatalog(const std::string& listing, NetTestCatalogPlatform platform,
    std::string& error)
{
    error.clear();
    if (platform < NET_TEST_CATALOG_WINDOWS || platform > NET_TEST_CATALOG_PORTABLE)
    {
        error = "Unknown C++ catalog platform";
        return false;
    }
    // 能力契约固定维护，不读取g_tests、不从当前目录反推必含项；其余已登记项由nativeReport核验。
    // 协议固定向量、入口、TLS身份和帧、握手、请求/RPC、文件及信用必须适用于所有平台。
    const uint32_t common[] = { 1, 8, 10, 11, 24, 25, 36, 40, 47, 48, 62, 63, 69, 70, 73, 75, 77 };
    // 原生TCP、共享内存、路由、IPC、文件和公平能力属于桌面档，移动端/Wasm不得登记。
    const uint32_t desktop[] = { 22, 27, 30, 50, 53, 60, 64, 65, 66, 72, 76, 82, 107, 121 };
    // 下列进程间资源用例只在Windows登记；macOS资源用例35只在macOS登记。
    const uint32_t windows[] = { 34, 54, 55, 56, 58, 59, 74, 86, 89, 115, 116, 117, 156, 249 };
    const uint32_t macos[] = { 35 };
    const uint32_t* groups[] = { common, desktop, windows, macos };
    const size_t counts[] = { sizeof(common) / sizeof(common[0]), sizeof(desktop) / sizeof(desktop[0]),
        sizeof(windows) / sizeof(windows[0]), sizeof(macos) / sizeof(macos[0]) };
    const bool required[] = { true, platform != NET_TEST_CATALOG_PORTABLE,
        platform == NET_TEST_CATALOG_WINDOWS, platform == NET_TEST_CATALOG_MACOS };
    std::vector<uint32_t> ids; // 保留规范升序，既拒绝重复也支持独立必含/禁含查询。
    std::istringstream lines(listing);
    std::string line;
    uint32_t previous = 0;
    while (std::getline(lines, line))
    {
        std::istringstream fields(line);
        std::string id, name, kind, trailing;
        uint32_t value = 0;
        if (!(fields >> id >> name) || id.find_first_not_of("0123456789") != std::string::npos)
        {
            error = "Malformed C++ catalog row";
            return false;
        }
        std::istringstream number(id);
        if (!(number >> value) || value <= previous || std::to_string(value) != id)
        {
            error = "C++ catalog IDs must be canonical, unique and increasing";
            return false;
        }
        while (fields >> trailing)
        {
            kind = trailing;
        }
        if (kind != "instant" && kind != "stress")
        {
            error = "C++ catalog row has no valid case kind";
            return false;
        }
        ids.push_back(value);
        previous = value;
    }
    for (size_t group = 0; group < sizeof(groups) / sizeof(groups[0]); ++group)
    {
        for (size_t index = 0; index < counts[group]; ++index)
        {
            const uint32_t id = groups[group][index];
            if (std::binary_search(ids.begin(), ids.end(), id) != required[group])
            {
                error = std::string(required[group] ? "Missing required C++ case " : "Forbidden C++ case ") +
                    std::to_string(id) + " for catalog platform " + std::to_string(static_cast<int>(platform));
                return false;
            }
        }
    }
    return true;
}

/** 将固定测试编号排成互相一致的目录和PASS报告，故意模拟两者同时漏项的风险
@param [in] ids 自检专用固定编号；保持输入次序及重复，不读取生产登记表
@param [out] report 与输入逐行一致的合成CSV，仅供判定器自检，不是平台执行结果
@return 与合成CSV逐行对应的--list样本
*/
static std::string PlatformCatalogFixture(const std::vector<uint32_t>& ids, std::string& report)
{
    std::string listing;
    report = "id,name,state,duration_ms,detail\n";
    for (size_t index = 0; index < ids.size(); ++index)
    {
        const std::string id = std::to_string(ids[index]);
        listing += id + " catalog fixture instant\n";
        report += id + ",catalog fixture,PASS,0,\"\"\n";
    }
    report += "TOTAL," + std::to_string(ids.size()) + ",PASS," + std::to_string(ids.size()) +
        ",FAIL,0,CANCELLED,0,NOT_RUN,0\n";
    return listing;
}

bool NetRunnerSelfTest::platformCatalogChecks()
{
    // 固定正例与判定器的能力数组分开维护；不能由validate或g_tests导出预期。
    const std::vector<uint32_t> fixtures[] = {
        { 1, 8, 10, 11, 22, 24, 25, 27, 30, 34, 36, 40, 47, 48, 50, 53, 54, 55, 56, 58, 59, 60,
            62, 63, 64, 65, 66, 69, 70, 72, 73, 74, 75, 76, 77, 82, 86, 89, 107, 115, 116, 117, 121, 156, 249 },
        { 1, 8, 10, 11, 22, 24, 25, 27, 30, 36, 40, 47, 48, 50, 53, 60, 62, 63, 64, 65, 66, 69, 70,
            72, 73, 75, 76, 77, 82, 107, 121 },
        { 1, 8, 10, 11, 22, 24, 25, 27, 30, 35, 36, 40, 47, 48, 50, 53, 60, 62, 63, 64, 65, 66, 69, 70,
            72, 73, 75, 76, 77, 82, 107, 121 },
        { 1, 8, 10, 11, 24, 25, 36, 40, 47, 48, 62, 63, 69, 70, 73, 75, 77 }
    };
    const NetTestCatalogPlatform platforms[] = { NET_TEST_CATALOG_WINDOWS, NET_TEST_CATALOG_LINUX,
        NET_TEST_CATALOG_MACOS, NET_TEST_CATALOG_PORTABLE };
    const size_t count = sizeof(platforms) / sizeof(platforms[0]);
    std::string report, error; // 报告仅构造在内存中，不能作为非Windows平台运行证据。
    for (size_t fixture = 0; fixture < count; ++fixture)
    {
        const std::string valid = PlatformCatalogFixture(fixtures[fixture], report);
        if (!nativeReport(valid, report) || !validatePlatformCatalog(valid, platforms[fixture], error) || !error.empty())
        {
            return false;
        }
        for (size_t other = 0; other < count; ++other)
        {
            if (other != fixture && (validatePlatformCatalog(valid, platforms[other], error) || error.empty()))
            {
                return false;
            }
            // 每个异平台独有能力逐一误含，不能因列表与CSV同步增加而通过。
            for (size_t index = 0; index < fixtures[other].size(); ++index)
            {
                const uint32_t forbidden = fixtures[other][index];
                if (std::binary_search(fixtures[fixture].begin(), fixtures[fixture].end(), forbidden))
                {
                    continue;
                }
                std::vector<uint32_t> changed = fixtures[fixture];
                changed.insert(std::lower_bound(changed.begin(), changed.end(), forbidden), forbidden);
                const std::string added = PlatformCatalogFixture(changed, report);
                if (!nativeReport(added, report) || validatePlatformCatalog(added, platforms[fixture], error) || error.empty())
                {
                    return false;
                }
            }
        }
        for (size_t index = 0; index < fixtures[fixture].size(); ++index)
        {
            std::vector<uint32_t> changed = fixtures[fixture];
            changed.erase(changed.begin() + index);
            const std::string removed = PlatformCatalogFixture(changed, report);
            if (!nativeReport(removed, report) || validatePlatformCatalog(removed, platforms[fixture], error) || error.empty())
            {
                return false;
            }
            changed = fixtures[fixture];
            changed.insert(changed.begin() + index, fixtures[fixture][index]);
            const std::string duplicated = PlatformCatalogFixture(changed, report);
            if (nativeReport(duplicated, report) || validatePlatformCatalog(duplicated, platforms[fixture], error) || error.empty())
            {
                return false;
            }
        }
        std::vector<uint32_t> extended = fixtures[fixture];
        extended.push_back(999); // 目录契约不冻结合法新增编号，也不改变--cases选择语义。
        const std::string extra = PlatformCatalogFixture(extended, report);
        if (!nativeReport(extra, report) || !validatePlatformCatalog(extra, platforms[fixture], error) || !error.empty())
        {
            return false;
        }
    }
    // 973使用的实际夹具序列化也须通过目录门槛；只读固定样本不能覆盖夹具接入错误。
    for (size_t index = 1; index <= 2; ++index)
    {
        const bool macos = index == 2;
        const std::string listing = NetTestProbeCatalog::listing(macos);
        const std::string csv = NetTestProbeCatalog::report(macos, 7);
        if (!validatePlatformCatalog(listing, platforms[index], error) || !nativeReport(listing, csv) ||
            validatePlatformCatalog("1 deliberate-orphan instant\n", platforms[index], error))
        {
            return false;
        }
    }
    const std::string malformed[] = { "", "0 zero instant\n", "+1 signed instant\n", "01 leading instant\n",
        "4294967296 overflow instant\n", "1 missing-kind\n", "1 invalid-kind unknown\n" };
    for (size_t index = 0; index < sizeof(malformed) / sizeof(malformed[0]); ++index)
    {
        if (validatePlatformCatalog(malformed[index], NET_TEST_CATALOG_PORTABLE, error) || error.empty())
        {
            return false;
        }
    }
    const std::string valid = PlatformCatalogFixture(fixtures[0], report);
    const bool invalidPlatform = !validatePlatformCatalog(valid, static_cast<NetTestCatalogPlatform>(0), error) &&
        !error.empty();
    std::printf("PLATFORM_CATALOG_SELF_CHECK fixtures_only=1 foreign_runtime_results=NOT_RUN\n");
    return invalidPlatform;
}

bool NetRunnerSelfTest::reportChecks()
{
    const std::string prefix = "id,name,state,duration_ms,detail\n";
    const std::string row = "1,\"comma, escaped \"\"quote\"\"\",PASS,3,\"\"\n";
    const std::string total = "TOTAL,1,PASS,1,FAIL,0,CANCELLED,0,NOT_RUN,0\n";
    const std::vector<std::string> expected = { "1:PASS" };
    if (!reportMatches(prefix + row + total, expected))
    {
        return false;
    }
    const std::string invalid[] = {
        prefix + total, prefix + row, prefix + row + total + total, prefix + row + row + total,
        prefix + row + "TOTAL,1,PASS,0,FAIL,1,CANCELLED,0,NOT_RUN,0\n",
        prefix + "1,name,FAIL,3,\"\"\n" + total,
        prefix + "1,name,RUNNING,3,\"\"\n" + total,
        prefix + "1,name,PASS,-1,\"\"\n" + total,
        prefix + "1,\"unclosed,PASS,3,\n" + total,
        prefix + "1,na\"me,PASS,3,\"\"\n" + total,
        prefix + "1,\"name\"suffix,PASS,3,\"\"\n" + total,
        prefix + row + total + "unexpected\n"
    };
    for (size_t index = 0; index < sizeof(invalid) / sizeof(invalid[0]); ++index)
    {
        if (reportMatches(invalid[index], expected))
        {
            return false;
        }
    }
    const std::string mixedList = "1 pressure stress\n2 fast case instant\n";
    const std::string fastRow = "2,fast,PASS,0,\"\"\n";
    const std::string mixedTotal = "TOTAL,2,PASS,2,FAIL,0,CANCELLED,0,NOT_RUN,0\n";
    if (!nativeReport(mixedList, prefix + fastRow + row + mixedTotal) ||
        nativeReport(mixedList, prefix + row + fastRow + mixedTotal) ||
        nativeReport("1 case unknown\n", prefix + row + total) ||
        nativeReport("1 case\n", prefix + row + total))
    {
        return false;
    }
    const std::string valid = prefix + row + total;
    return reportMatches(prefix + "2,name,CANCELLED,0,reason\n" +
        "TOTAL,1,PASS,0,FAIL,0,CANCELLED,1,NOT_RUN,0\n", { "2:CANCELLED" }) &&
        nativeReport("1 case instant\n", valid) && !nativeReport("", valid) &&
        !nativeReport("1 case instant\n2 other stress\n", valid) && !nativeReport("1 case instant\n1 duplicate stress\n", valid) &&
        !nativeReport("2 case instant\n1 unsorted instant\n", valid) && !nativeReport("+1 signed instant\n", valid) &&
        !nativeReport("4294967296 overflow instant\n", valid) && !nativeReport("01 leading instant\n", valid);
}

int NetRunnerSelfTest::processProbe(int argc, char** argv)
{
    std::vector<std::string> arguments;
    if (!CSystem::commandArguments(argc, argv, arguments) || arguments.empty() ||
        arguments[0] != "--test-process-probe")
    {
        return 2;
    }
#ifndef _WIN32
    if (arguments.size() == 3 && arguments[1] == "closed-streams")
    {
        // Only this dedicated child closes its own standard streams. Its parent
        // observes the result through the independent supervisor status pipe.
        close(STDIN_FILENO);
        close(STDOUT_FILENO);
        close(STDERR_FILENO);
        NetTestProcess child;
        int32_t code = 0;
        std::string text;
        const bool echoed = child.start(CSystem::currentExecutablePathUtf8(), { "--test-process-probe", "echo", "closed" }, arguments[2]) &&
            child.wait(5000, code) == 1 && code == 0 && child.waitTree(1000) == 1 && child.output(text) &&
            text == "ARG0=636C6F736564\n";
        const std::string executable = CSystem::currentExecutablePathUtf8();
        const std::vector<std::string> waitArgs = { "--test-process-probe", "wait" };
        NetTestProcess first, second, duplicate;
        // 与当前线程并发启动第一棵树；future 返回第一次启动是否收到监督器的 STARTED。
        auto started = std::async(std::launch::async, [&]() {
            return first.start(executable, waitArgs, arguments[2] + "-a");
        });
        const bool secondStarted = second.start(executable, waitArgs, arguments[2] + "-b");
        const bool firstStarted = started.get();
        const bool rejected = !duplicate.start(executable, waitArgs, arguments[2]);
        // 停止一棵树须取得自己的 EOF，另一个仍存活的子进程不得持有其写端。
        const bool firstDrained = first.terminateTree() && first.waitTree(0) == 1;
        const bool secondAlive = second.poll(code) == 0;
        const bool secondDrained = second.terminateTree() && second.waitTree(0) == 1;
        const bool closed = fcntl(STDIN_FILENO, F_GETFD) == -1 && errno == EBADF &&
            fcntl(STDOUT_FILENO, F_GETFD) == -1 && errno == EBADF &&
            fcntl(STDERR_FILENO, F_GETFD) == -1 && errno == EBADF;
        return echoed && firstStarted && secondStarted && rejected && firstDrained && secondAlive && secondDrained && closed ? 0 : 1;
    }
    if (arguments.size() == 3 && arguments[1] == "signal-child")
    {
        struct sigaction disposition = {};
        if (sigaction(SIGPIPE, nullptr, &disposition) != 0)
        {
            return 1;
        }
        return (arguments[2] == "default" && disposition.sa_handler == SIG_DFL) ||
            (arguments[2] == "ignore" && disposition.sa_handler == SIG_IGN) ? 0 : 1;
    }
    if (arguments.size() == 3 && arguments[1] == "signals")
    {
        // Signal changes occur only in this dedicated probe process. The runner
        // and any of its executing test threads retain their original handlers.
        struct sigaction savedPipe = {}, savedChild = {}, disposition = {};
        if (sigaction(SIGPIPE, nullptr, &savedPipe) != 0 || sigaction(SIGCHLD, nullptr, &savedChild) != 0)
        {
            return 1;
        }
        sigemptyset(&disposition.sa_mask);
        bool passed = true;
        for (int ignored = 0; ignored < 2; ++ignored)
        {
            disposition.sa_handler = ignored == 0 ? SIG_DFL : SIG_IGN;
            passed = sigaction(SIGPIPE, &disposition, nullptr) == 0 && passed;
            NetTestProcess child;
            int32_t code = 0;
            passed = child.start(CSystem::currentExecutablePathUtf8(), { "--test-process-probe", "signal-child",
                ignored == 0 ? "default" : "ignore" }, arguments[2] + CStringManager::Format("-%d.log", ignored)) &&
                child.wait(5000, code) == 1 && code == 0 && child.waitTree(1000) == 1 && passed;
        }
        passed = sigaction(SIGPIPE, &savedPipe, nullptr) == 0 && passed;
        for (int ignored = 0; ignored < 2; ++ignored)
        {
            disposition.sa_handler = ignored == 0 ? SIG_IGN : SIG_DFL;
            disposition.sa_flags = ignored == 0 ? 0 : SA_NOCLDWAIT;
            passed = sigaction(SIGCHLD, &disposition, nullptr) == 0 && passed;
            NetTestProcess rejected;
            const std::string log = arguments[2] + CStringManager::Format("-rejected-%d.log", ignored);
            passed = !rejected.start(CSystem::currentExecutablePathUtf8(), { "--list" }, log) &&
                rejected.pid() == 0 && access(log.c_str(), F_OK) != 0 && passed;
            passed = sigaction(SIGCHLD, &savedChild, nullptr) == 0 && passed;
        }
        return passed ? 0 : 1;
    }
    if (arguments.size() == 1)
    {
        const std::string helper = CSystem::joinPath(CSystem::GetName(CSystem::currentExecutablePathUtf8(), 4),
            "NetTestProcessSupervisor");
        // This intentionally leaves a live descendant after a normal zero exit,
        // and is reached through the real NetIsolatedTest single-argument API.
        execl(helper.c_str(), helper.c_str(), "--probe-orphan", static_cast<char*>(nullptr));
        return 1;
    }
    if (arguments.size() == 5 && arguments[1] == "chain")
    {
        uint32_t depth = 0;
        int witness = -1;
        std::istringstream level(arguments[2]), descriptor(arguments[4]);
        if (!(level >> depth) || depth > 3 || level.peek() != std::char_traits<char>::eof() ||
            !(descriptor >> witness) || witness < 3 || descriptor.peek() != std::char_traits<char>::eof())
        {
            return 2;
        }
        NetTestProcess child;
        if (depth != 0)
        {
            const std::string log = arguments[3] + CStringManager::Format("-%u.log", depth - 1);
            if (!child.start(CSystem::currentExecutablePathUtf8(), { "--test-process-probe", "chain",
                CStringManager::Format("%u", depth - 1), arguments[3], arguments[4] }, log))
            {
                return 1;
            }
            bool ready = false;
            const uint64_t end = CSystem::monotonicMilliseconds() + 5000;
            while (CSystem::monotonicMilliseconds() < end)
            {
                std::string text;
                if (child.output(text) && text.find("PROCESS_PROBE_READY") != std::string::npos)
                {
                    ready = true;
                    break;
                }
                CSystem::Sleep(1);
            }
            if (!ready)
            {
                return 1;
            }
        }
        else if (write(witness, "R", 1) != 1)
        {
            return 1;
        }
        std::printf("PROCESS_PROBE_READY pid=%d group=%d\n", static_cast<int>(getpid()), static_cast<int>(getpgrp()));
        std::fflush(stdout);
        const uint64_t end = CSystem::monotonicMilliseconds() + 30000;
        while (CSystem::monotonicMilliseconds() < end && access((arguments[3] + ".finish").c_str(), F_OK) != 0)
        {
            CSystem::Sleep(10);
        }
        std::puts("PROCESS_PROBE_COMPLETED");
        return 0;
    }
#endif
    if (arguments.size() < 2)
    {
        return 2;
    }
    if (arguments[1] == "wait" && arguments.size() == 2)
    {
        std::fputs("PROCESS_PROBE_READY\n", stdout);
        std::fflush(stdout);
        CSystem::Sleep(30000);
        std::fputs("PROCESS_PROBE_COMPLETED\n", stdout);
        return 0;
    }
#ifdef _WIN32
    if (arguments[1] == "console" && arguments.size() == 3)
    {
        uint32_t pid = 0;
        std::istringstream input(arguments[2]);
        if (!(input >> pid) || pid == 0 || input.peek() != std::char_traits<char>::eof()) { return 2; }
        FreeConsole();
        SetLastError(0);
        const bool attached = AttachConsole(pid) != FALSE;
        const DWORD error = GetLastError();
        if (attached) { FreeConsole(); }
        std::printf("CONSOLE_PROBE pid=%u attached=%d error=%u\n", pid, attached ? 1 : 0, error);
        return !attached && error == ERROR_INVALID_HANDLE ? 0 : 1;
    }
    if ((arguments[1] == "tree" || arguments[1] == "orphan") && arguments.size() == 3)
    {
        uint32_t pid = 0;
        uint64_t monitor = 0;
        if (CSystem::startCapturedProcess(CSystem::currentExecutablePathUtf8(),
            { "--test-process-probe", "wait" }, arguments[2], pid, monitor) != 0)
        {
            return 1;
        }
        std::printf("PROCESS_PROBE_CHILD=%u\n", pid);
        std::fflush(stdout);
        if (arguments[1] == "tree")
        {
            CSystem::Sleep(30000);
        }
        CSystem::closeProcessMonitor(monitor);
        return 0;
    }
#endif
    if (arguments[1] != "echo")
    {
        return 2;
    }
    for (size_t index = 2; index < arguments.size(); ++index)
    {
        std::printf("ARG%u=", static_cast<unsigned>(index - 2));
        for (size_t byte = 0; byte < arguments[index].size(); ++byte)
        {
            std::printf("%02X", static_cast<unsigned>(static_cast<uint8_t>(arguments[index][byte])));
        }
        std::fputc('\n', stdout);
    }
    return 0;
}

void NetRunnerSelfTest::processChecks(const std::string& executable, const std::string& output,
    std::vector<std::pair<int, bool>>& results)
{
    int32_t code = 0;
    NetTestProcess echo;
    std::string text;
    const std::string log = output + "/960-UTF8-\xe4\xb8\xad\xe6\x96\x87.log";
    const bool launched = echo.start(executable,
        { "--test-process-probe", "echo", "", "a b", "q\"r", "tail\\", "a\\\"b", "\xe4\xb8\xad" }, log);
    const bool echoed = launched && echo.wait(15000, code) == 1 && code == 0 && echo.output(text);
    const std::string originalLog = text;
    // Windows CRT写文本stdout使用CRLF，比较前仅统一换行，不丢弃任何参数字节
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    results.push_back(std::make_pair(960, echoed &&
        text == "ARG0=\nARG1=612062\nARG2=712272\nARG3=7461696C5C\nARG4=615C2262\nARG5=E4B8AD\n"));
    results.push_back(std::make_pair(961, launched && echo.poll(code) == 1 && code == 0 &&
        echo.wait(0, code) == 1 && echo.terminate() &&
        !echo.start(executable, { "--list" }, output + "/961-reuse.log")));
    NetTestProcess duplicate;
    std::string unchanged;
    results.push_back(std::make_pair(962, echoed &&
        !duplicate.start(executable, { "--list" }, log) && echo.output(unchanged) &&
        unchanged == originalLog));
    NetTestProcess absent;
    results.push_back(std::make_pair(963, !absent.start(output + "/absent.exe", {}, output + "/963.log") &&
        absent.pid() == 0 && absent.poll(code) == -1 && absent.terminate()));
    NetTestProcess invalid;
    results.push_back(std::make_pair(964,
        !invalid.start(executable, { std::string("a\0b", 3) }, output + "/964.log") && invalid.pid() == 0));
    NetTestProcess waiting;
    const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
    const bool started = waiting.start(executable, { "--test-process-probe", "wait" }, output + "/965.log");
    const bool timeout = started && waiting.wait(100, code) == 0 &&
        std::chrono::steady_clock::now() - begin >= std::chrono::milliseconds(100);
    const bool stopped = waiting.terminate() && waiting.poll(code) == 1 && code != 0;
    results.push_back(std::make_pair(965, timeout && stopped));
#ifdef _WIN32
    results.push_back(std::make_pair(968, echo.waitTree(1000) == 1 && absent.waitTree(0) == -1));
    {
        NetTestProcess orphan;
        const bool launchedOrphan = orphan.start(executable,
            { "--test-process-probe", "orphan", output + "/969-descendant.log" }, output + "/969.log");
        const bool parentExited = launchedOrphan && orphan.wait(5000, code) == 1 && code == 0;
        // 父测试正常返回0，后代仍在运行；汇总器必须检测到，不能靠析构清理后冒充正常收尾。
        const bool treeStillLive = parentExited && orphan.waitTree(100) == 0;
        const bool reaped = orphan.terminateTree();
        results.push_back(std::make_pair(969, treeStillLive && reaped &&
            orphan.waitTree(0) == 1 && orphan.poll(code) == 1 && code == 0 && orphan.terminateTree()));
    }
    {
        NetTestProcess owner;
        NetTestProcess outsider;
        std::vector<uint32_t> owned;
        const bool launchedBoth = owner.start(executable, { "--test-process-probe", "wait" }, output + "/967-owned.log") &&
            outsider.start(executable, { "--test-process-probe", "wait" }, output + "/967-outsider.log");
        uint64_t ownerIdentity = 0, outsiderIdentity = 0;
        const bool identities = launchedBoth && CSystem::processIdentity(owner.pid(), ownerIdentity) &&
            CSystem::processIdentity(outsider.pid(), outsiderIdentity);
        const bool isolated = identities && owner.ownedProcesses(executable, owned) && owned.size() == 1 &&
            owned[0] == owner.pid() && !owner.terminateOwned(outsider.pid(), executable, outsiderIdentity) && outsider.poll(code) == 0 &&
            !owner.terminateOwned(owner.pid(), output + "/missing-image.exe", ownerIdentity) && owner.poll(code) == 0;
        const bool rejectsWrongIdentity = isolated &&
            !owner.terminateOwned(owner.pid(), executable, 0) && owner.poll(code) == 0 &&
            !owner.terminateOwned(owner.pid(), executable, ownerIdentity ^ UINT64_C(0x100000000)) &&
            owner.poll(code) == 0;
        const bool stoppedOwn = rejectsWrongIdentity && owner.terminateOwned(owner.pid(), executable, ownerIdentity) &&
            owner.wait(5000, code) == 1 && code == 125 && owner.ownedProcesses(executable, owned) &&
            owner.waitTree(1000) == 1 && owner.ownedProcesses(executable, owned) && owned.empty();
        results.push_back(std::make_pair(967, stoppedOwn && outsider.poll(code) == 0 && outsider.terminate()));
        if (!results.back().second)
        {
            std::fprintf(stderr, "Owned process isolation: owner=%u outsider=%u started=%d isolated=%d stopped=%d matches=%u exit=%d\n",
                owner.pid(), outsider.pid(), launchedBoth ? 1 : 0, isolated ? 1 : 0, stoppedOwn ? 1 : 0,
                static_cast<unsigned>(owned.size()), code);
        }
    }
    uint64_t descendant = 0;
    bool ownedTree = false;
    const std::chrono::steady_clock::time_point treeBegin = std::chrono::steady_clock::now();
    {
        NetTestProcess tree;
        const bool treeStarted = tree.start(executable,
            { "--test-process-probe", "tree", output + "/966-descendant.log" }, output + "/966.log");
        const std::chrono::steady_clock::time_point end =
            std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (treeStarted && std::chrono::steady_clock::now() < end && tree.poll(code) == 0)
        {
            if (tree.output(text) && text.find('\n') != std::string::npos &&
                text.compare(0, 20, "PROCESS_PROBE_CHILD=") == 0)
            {
                std::istringstream identity(text.substr(20));
                uint32_t pid = 0;
                if (identity >> pid && pid != 0)
                {
                    descendant = CSystem::openProcessMonitor(pid);
                }
                break;
            }
            CSystem::Sleep(1);
        }
        ownedTree = descendant != 0 && CSystem::pollProcessMonitor(descendant, code) == 0;
    }
    // 回收原内核句柄，不能按PID重新查找并结束任何无关进程。
    const std::chrono::steady_clock::time_point end =
        std::chrono::steady_clock::now() + std::chrono::seconds(5);
    int32_t state = -1;
    while (descendant != 0 && (state = CSystem::pollProcessMonitor(descendant, code)) == 0 &&
        std::chrono::steady_clock::now() < end)
    {
        CSystem::Sleep(1);
    }
    // KILL_ON_JOB_CLOSE可以给出0退出码；必须用存活转退出、期限和未完成标记证明被回收。
    const bool childLog = ReadRunnerText(output + "/966-descendant.log", text);
    results.push_back(std::make_pair(966, ownedTree && state == 1 && childLog &&
        text.find("PROCESS_PROBE_COMPLETED") == std::string::npos &&
        std::chrono::steady_clock::now() - treeBegin < std::chrono::seconds(10)));
    if (!results.back().second)
    {
        std::fprintf(stderr, "Owned tree observation: live=%d state=%d exit=%d\n", ownedTree ? 1 : 0, state, code);
    }
    CSystem::closeProcessMonitor(descendant);
#endif
}

#ifndef _WIN32
/** Observe an independent pipe held by every recursive test process and supervisor.
@param [in] descriptor Read endpoint owned by the selfcheck, never used to signal PIDs.
@param [in] timeoutMs Deadline for every inherited writer to close.
@return True only after kernel EOF observed before the deadline; readiness bytes are consumed.
*/
static bool WitnessEnded(int descriptor, uint32_t timeoutMs)
{
    const uint64_t end = CSystem::monotonicMilliseconds() + timeoutMs;
    do
    {
        char value = 0;
        const ssize_t count = read(descriptor, &value, 1);
        if (count == 0)
        {
            return CSystem::monotonicMilliseconds() < end;
        }
        if (count < 0 && errno != EAGAIN && errno != EINTR)
        {
            return false;
        }
        CSystem::Sleep(1);
    } while (CSystem::monotonicMilliseconds() < end);
    return false;
}

/** Wait for a complete probe readiness line rather than an assumed startup delay.
@param [in] process Owned test root.
@return True only while the acknowledged root remains running.
*/
static bool ProbeReady(NetTestProcess& process)
{
    const uint64_t end = CSystem::monotonicMilliseconds() + 5000;
    int32_t code = 0;
    while (CSystem::monotonicMilliseconds() < end && process.poll(code) == 0)
    {
        std::string text;
        if (process.output(text) && text.find("PROCESS_PROBE_READY") != std::string::npos && text.find('\n') != std::string::npos)
        {
            return CSystem::monotonicMilliseconds() < end;
        }
        CSystem::Sleep(1);
    }
    return false;
}

/** Run POSIX ownership checks using real nested processes and independent pipe EOF.
@param [in] executable Current runner absolute path.
@param [in] repository Source root used by the actual batch parser.
@param [in] output Exclusive evidence directory.
@param [in] nodeExecutable Selected absolute Node path; empty skips only the Node-dependent check.
@param [out] results Append stable new checks, without removing existing IDs.
*/
static void PosixProcessChecks(const std::string& executable, const std::string& repository,
    const std::string& output, const std::string& nodeExecutable, std::vector<std::pair<int, bool>>& results)
{
    int32_t code = 0;
    const std::string helper = CSystem::joinPath(CSystem::GetName(executable, 4), "NetTestProcessSupervisor");
    NetTestProcess orphan;
    const bool rootExited = orphan.start(helper, { "--probe-orphan" }, output + "/969.log") &&
        orphan.wait(5000, code) == 1 && code == 0;
    const bool treeStillLive = rootExited && orphan.waitTree(100) == 0;
    const bool reaped = orphan.terminateTree();
    results.push_back(std::make_pair(969, treeStillLive && reaped && orphan.waitTree(0) == 1 &&
        orphan.poll(code) == 1 && code == 0 && orphan.terminateTree()));
    NetTestProcess absent;
    results.push_back(std::make_pair(968, absent.waitTree(0) == -1 && orphan.waitTree(0) == 1));

    int witness[2] = { -1, -1 };
    bool nested = pipe(witness) == 0;
    nested = nested && fcntl(witness[0], F_SETFD, FD_CLOEXEC) == 0 && fcntl(witness[0], F_SETFL, O_NONBLOCK) == 0;
    NetTestProcess owner;
    const std::string chain = output + "/970-chain";
    nested = nested && owner.start(executable, { "--test-process-probe", "chain", "3", chain,
        CStringManager::Format("%d", witness[1]) }, chain + "-3.log");
    if (witness[1] >= 0)
    {
        close(witness[1]);
    }
    nested = nested && ProbeReady(owner);
    std::vector<int> groups;
    for (int depth = 0; nested && depth <= 3; ++depth)
    {
        std::string text;
        int pid = 0, group = 0;
        nested = ReadRunnerText(chain + CStringManager::Format("-%d.log", depth), text) &&
            std::sscanf(text.c_str(), "PROCESS_PROBE_READY pid=%d group=%d", &pid, &group) == 2 && pid > 1 && group == pid &&
            std::find(groups.begin(), groups.end(), group) == groups.end();
        groups.push_back(group);
    }
    // Create the same-image outsider only after the first tree's witness writer
    // is closed in this parent; it cannot accidentally retain that evidence FD.
    int outsideWitness[2] = { -1, -1 };
    bool separate = pipe(outsideWitness) == 0;
    separate = separate && fcntl(outsideWitness[0], F_SETFD, FD_CLOEXEC) == 0 &&
        fcntl(outsideWitness[0], F_SETFL, O_NONBLOCK) == 0;
    NetTestProcess outsider;
    const std::string outside = output + "/971-outsider";
    separate = separate && outsider.start(executable, { "--test-process-probe", "chain", "0", outside,
        CStringManager::Format("%d", outsideWitness[1]) }, outside + "-0.log");
    if (outsideWitness[1] >= 0)
    {
        close(outsideWitness[1]);
    }
    separate = separate && ProbeReady(outsider);
    nested = nested && !WitnessEnded(witness[0], 10);
    const bool cleaned = owner.terminate() && owner.wait(1000, code) == 1 && code < 0 &&
        owner.waitTree(1000) == 1 && witness[0] >= 0 && WitnessEnded(witness[0], 1000);
    results.push_back(std::make_pair(970, nested && cleaned));
    separate = separate && outsider.poll(code) == 0 && !WitnessEnded(outsideWitness[0], 10);
    const int finish = open((outside + ".finish").c_str(), O_CREAT | O_EXCL | O_WRONLY, 0600);
    if (finish >= 0)
    {
        close(finish);
    }
    separate = separate && finish >= 0 && outsider.wait(5000, code) == 1 && code == 0 && outsider.waitTree(1000) == 1 &&
        WitnessEnded(outsideWitness[0], 1000);
    std::string completed;
    results.push_back(std::make_pair(971, separate && outsider.output(completed) && completed.find("PROCESS_PROBE_COMPLETED") != std::string::npos));
    if (witness[0] >= 0)
    {
        close(witness[0]);
    }
    if (outsideWitness[0] >= 0)
    {
        close(outsideWitness[0]);
    }
    results.push_back(std::make_pair(972, NetIsolatedTest::run("--test-process-probe", 5000) == 98));

    const std::string binaries = output + "/973-bin";
    const std::string destination = output + "/973-batch";
    NetTestProcess batch;
    bool rejected = CSystem::createDirectoriesUtf8(binaries) && symlink(helper.c_str(), (binaries + "/NetGatewayTest1.0").c_str()) == 0 &&
        batch.start(executable, { "--batch", "--bin=" + binaries,
            "--module=" + output + "/absent.js", "--node=" + executable, "--repository=" + repository,
            "--output=" + destination, "--only=native" }, output + "/973.log") &&
        batch.wait(15000, code) == 1 && code == 1 && batch.waitTree(1000) == 1;
    std::string report, listing, csv;
    rejected = rejected && ReadRunnerText(destination + "/result.json", report) &&
        report.find("\"state\":\"FAIL\"") != std::string::npos &&
        report.find("Suite did not clean up its process tree") != std::string::npos &&
        ReadRunnerText(destination + "/native-selection.log", listing) && ReadRunnerText(destination + "/native.csv", csv) &&
        NetRunnerSelfTest::nativeReport(listing, csv);
    results.push_back(std::make_pair(973, rejected));
    NetTestProcess node;
    const bool forwarded = nodeExecutable.empty() || (node.start(nodeExecutable,
        { repository + "/src/NetGatewayTest/NetGatewayTest/NetTestProcessHost.js", "--selfcheck", output + "/974-node" },
        output + "/974.log") && node.wait(15000, code) == 1 && code == 0 &&
        node.waitTree(1000) == 1 && node.output(report) && report.find("PROCESS_HOST_SELFCHECK_PASS ancestry=") != std::string::npos);
    results.push_back(std::make_pair(974, forwarded));
    NetTestProcess signals;
    results.push_back(std::make_pair(975, signals.start(executable, { "--test-process-probe", "signals", output + "/975-signal" },
        output + "/975.log") && signals.wait(15000, code) == 1 && code == 0 && signals.waitTree(1000) == 1));
    NetTestProcess streams;
    results.push_back(std::make_pair(976, streams.start(executable, { "--test-process-probe", "closed-streams", output + "/976-echo.log" },
        output + "/976.log") && streams.wait(15000, code) == 1 && code == 0 && streams.waitTree(1000) == 1));
}
#endif

bool NetRunnerSelfTest::reportCatalogChecks(const std::string& repository, const std::string& output,
    const std::string& node)
{
    const std::vector<std::string> selected = NetTestBatch::jsReportNames();
    if (selected.empty() || node.empty())
    {
        return false;
    }
    for (size_t scenario = 0; scenario < 4; ++scenario)
    {
        std::vector<std::string> names = selected;
        if (scenario == 1)
        {
            names.pop_back();
        }
        else if (scenario == 2)
        {
            names.push_back(names.front());
        }
        else if (scenario == 3)
        {
            names.push_back("unregistered-report-fixture");
        }
        std::vector<std::string> command = { repository + "/src/NetGatewayTest/NetGatewayTest/NetTestSuiteReport.js", "--catalog" };
        command.insert(command.end(), names.begin(), names.end());
        NetTestProcess checker;
        int32_t code = -1;
        std::string observed;
        if (!checker.start(node, command, output + "/977-catalog-" + std::to_string(scenario) + ".log") ||
            checker.wait(10000, code) != 1 || checker.waitTree(1000) != 1 || code != (scenario == 0 ? 0 : 1) ||
            !checker.output(observed) || (scenario == 0 && observed != "JS_REPORT_CATALOG_PASS\n"))
        {
            return false;
        }
    }
    return true;
}

void NetRunnerSelfTest::batchChecks(const std::string& executable, const std::string& repository,
    const std::string& output, const std::string& node, std::vector<std::pair<int, bool>>& results)
{
    const std::string selections[] = { "", ",", "unknown", "wasm", "native", "luma-server" };
    for (uint32_t index = 0; index < 6; ++index)
    {
        const std::string id = std::to_string(950 + index);
        const std::string leaf = "Batch-" + id;
        const std::string destination = output + "/" + leaf;
        NetTestProcess child;
        int32_t code = 0;
        bool passed = child.start(executable, { "--batch", "--bin=" + output + "/absent-bin",
            "--module=" + output + "/absent.js", "--node=" + executable, "--repository=" + repository,
            "--output=" + destination, "--only=" + selections[index] }, output + "/" + id + ".log") &&
            child.wait(15000, code) == 1 && code == (index < 3 ? 2 : 1);
        if (index < 3)
        {
            passed = passed && !CSystem::fileExists(CStringManager::Utf8ToUnicode(destination));
        }
        else
        {
            std::string report;
            const bool missing = index != 4;
#ifdef _WIN32
            WIN32_FIND_DATAW entry = {};
            HANDLE search = FindFirstFileW(CStringManager::Utf8ToUnicode(destination).c_str(), &entry);
            passed = search != INVALID_HANDLE_VALUE && CStringManager::Utf8ToUnicode(leaf) == entry.cFileName && passed;
            if (search != INVALID_HANDLE_VALUE) { FindClose(search); }
#endif
            passed = passed && ReadRunnerText(destination + "/result.json", report);
            const std::string prefix = "{\"pass\":false,\"complete\":" + std::string(missing ? "false" : "true") +
                ",\"results\":[{\"suite\":\"" + selections[index] + "\",\"state\":\"" +
                (missing ? "NOT_RUN" : "FAIL") + "\",\"pass\":false,";
            passed = passed && report.compare(0, prefix.size(), prefix) == 0 &&
                report.find("\"suite\":", report.find("\"suite\":") + 1) == std::string::npos &&
                report.size() >= 4 && report.substr(report.size() - 4) == "}]}\n";
        }
        results.push_back(std::make_pair(950 + index, passed));
    }
    // The existing reportChecks retains CSV coverage. This independent JS probe
    // checks JSON contracts and then exercises this executable's actual batch.
    bool reports = false;
    if (!node.empty() && reportCatalogChecks(repository, output, node))
    {
        NetTestProcess child;
        int32_t code = -1;
        std::string actual;
        const std::string expected = "{\"suite\":\"REPORT_SELFCHECK\",\"complete\":true,\"rows\":[{\"id\":1,\"state\":\"PASS\"},{\"id\":2,\"state\":\"PASS\"}]}\n";
        reports = child.start(node, { repository + "/src/NetGatewayTest/NetGatewayTest/test_integrity_test.js",
            "--report-selfcheck", "--batch-executable=" + executable, "--output=" + output + "/977" }, output + "/977.log") &&
            child.wait(30000, code) == 1 && code == 0 && child.waitTree(1000) == 1 && child.output(actual) && actual == expected;
    }
    results.push_back(std::make_pair(977, reports));
}

/** 从真实CLI证明既有报告不被覆盖，且报告拒绝发生在业务执行前
@param [in] executable 当前测试EXE
@param [in] output 本批独占目录
@return 返回3、原文件逐字节不变且未执行用例返回true
*/
static bool RunnerExistingReportCheck(const std::string& executable, const std::string& output)
{
    const std::string path = output + "/944-existing.csv";
    const std::string original = "KEEP,previous evidence\n";
    NetGatewayTestReport fixture;
    if (!fixture.open(path) || !fixture.write(original) || !fixture.close())
    {
        return false;
    }
    NetTestProcess child;
    int32_t code = 0;
    std::string log, retained;
    return child.start(executable, { "--cases=1", "--report=" + path }, output + "/944.log") &&
        child.wait(15000, code) == 1 && code == 3 && child.waitTree(1000) == 1 &&
        child.output(log) && log.find("TOTAL=") == std::string::npos &&
        log.find(" PASS ") == std::string::npos && log.find(" FAIL ") == std::string::npos &&
        ReadRunnerText(path, retained) && retained == original;
}

bool NetRunnerSelfTest::check(const std::string& executable, const std::string& output, int id,
    const std::vector<std::string>& arguments, int expectedCode,
    const std::vector<std::string>& expectedRows, bool listed)
{
    const std::string stem = output + "/" + std::to_string(id);
    // 探针 940 的 CSV 文件名包含系统窄代码页可能无法表示的 Unicode 字符。
    const std::string reportFile = stem + (id == 940 ? "\xf0\x9f\x93\x84.csv" : ".csv");
    std::vector<std::string> command(arguments);
    if (!expectedRows.empty())
    {
        command.push_back("--report=" + reportFile);
    }
    NetTestProcess child;
    int32_t code = 0;
    std::string text;
    if (!child.start(executable, command, stem + ".log") || child.wait(15000, code) != 1 ||
        code != expectedCode || !child.output(text))
    {
        return false;
    }
    if (listed)
    {
        // 清单必须包含当前平台的独立必测集合，不能只与自身结果表互相匹配。
#if !NET_GATEWAY_TEST_DESKTOP
        const NetTestCatalogPlatform platform = NET_TEST_CATALOG_PORTABLE;
#elif defined(_WIN32)
        const NetTestCatalogPlatform platform = NET_TEST_CATALOG_WINDOWS;
#elif defined(__APPLE__)
        const NetTestCatalogPlatform platform = NET_TEST_CATALOG_MACOS;
#else
        const NetTestCatalogPlatform platform = NET_TEST_CATALOG_LINUX;
#endif
        std::string error;
        if (!validatePlatformCatalog(text, platform, error))
        {
            return false;
        }
    }
    if (!expectedRows.empty() && (!ReadRunnerText(reportFile, text) || !reportMatches(text, expectedRows)))
    {
        return false;
    }
    return true;
}

int NetRunnerSelfTest::run(int argc, char** argv)
{
    std::vector<std::string> arguments;
    if (!CSystem::commandArguments(argc, argv, arguments))
    {
        return 2;
    }
    std::string repository;
    std::string output;
    std::string node;
    for (size_t index = 1; index < arguments.size(); ++index)
    {
        const std::string& value = arguments[index];
        if (value.compare(0, 13, "--repository=") == 0 && repository.empty() && value.size() > 13)
        {
            repository = value.substr(13);
        }
        else if (value.compare(0, 9, "--output=") == 0 && output.empty() && value.size() > 9)
        {
            output = value.substr(9);
        }
        else if (value.compare(0, 7, "--node=") == 0 && node.empty() && value.size() > 7)
        {
            node = CSystem::canonicalPathUtf8(value.substr(7), false, true);
            if (node.empty()) { return 2; }
        }
        else
        {
            return 2;
        }
    }
    if (repository.empty() || output.empty() ||
        CSystem::fileExists(CStringManager::Utf8ToUnicode(output)) || !CSystem::createDirectoriesUtf8(output))
    {
        return 2;
    }
    const std::string executable = CSystem::currentExecutablePathUtf8();
    std::vector<std::pair<int, bool>> results;
    results.push_back(std::make_pair(900, contracts(repository)));
    results.push_back(std::make_pair(901, check(executable, output, 901, { "--list" }, 0, {}, true)));
    results.push_back(std::make_pair(902, check(executable, output, 902, { "--cases=63,1,63" }, 0, { "1:PASS", "63:PASS" })));
    const std::vector<std::vector<std::string>> invalid = {
        {}, { "--cases=" }, { "--cases=1," }, { "--cases=1,,2" }, { "--cases=3-1" },
        { "--cases=-1" }, { "--cases=0" }, { "--cases=9999" }, { "--cases=1x" }, { "--cases=1-1000000000" },
        { "--all", "--instant" }, { "--cases=1", "--cases=2" }, { "--list", "--all" },
        { "--runner-probe=cancel", "--all" }, { "--unknown" }, { "--cases=1", "--report=" },
        { "--cases=1", "--report=x", "--report=y" }, { "--runner-probe=fail", "--runner-probe=cancel" }
    };
    for (size_t index = 0; index < invalid.size(); ++index)
    {
        const int id = 910 + static_cast<int>(index);
        results.push_back(std::make_pair(id, check(executable, output, id, invalid[index], 2, {})));
    }
    results.push_back(std::make_pair(940, check(executable, output, 940, { "--runner-probe=fail" }, 1, { "9001:FAIL" })));
    results.push_back(std::make_pair(941, check(executable, output, 941, { "--runner-probe=timeout" }, 1, { "9001:FAIL" })));
    results.push_back(std::make_pair(942, check(executable, output, 942, { "--runner-probe=cancel" }, 1, { "9001:CANCELLED" })));
    results.push_back(std::make_pair(943, check(executable, output, 943,
        { "--cases=1", "--report=" + output + "/absent/report.csv" }, 3, {})));
    results.push_back(std::make_pair(944, RunnerExistingReportCheck(executable, output)));
    results.push_back(std::make_pair(906, RunnerSelectionOrderChecks()));
    results.push_back(std::make_pair(903, reportChecks()));
    results.push_back(std::make_pair(978, platformCatalogChecks()));
    results.push_back(std::make_pair(904, ProcessWaitDeadlineChecks()));
#ifdef _WIN32
    results.push_back(std::make_pair(905, NetGatewayProcessSuite::finalizationProbe(executable, output)));
    results.push_back(std::make_pair(907, NetTestProcessStartTest::run(executable, output)));
#endif
    const std::vector<std::vector<std::string>> invalidBuild = {
        {}, { "--target" }, { "--target=" }, { "--target=protocol", "--target=wasm-tests" },
        { "--unknown=value" }, { "--bits=32", "--bits=64" }, { "--output=" },
        { "--target=protocol", "--bits=32" }
    };
    for (size_t index = 0; index < invalidBuild.size(); ++index)
    {
        const int id = 980 + static_cast<int>(index);
        std::vector<std::string> command(1, "--build-tests");
        command.insert(command.end(), invalidBuild[index].begin(), invalidBuild[index].end());
        results.push_back(std::make_pair(id, check(executable, output, id, command, 2, {})));
    }
    processChecks(executable, output, results);
    batchChecks(executable, repository, output, node, results);
#ifndef _WIN32
    PosixProcessChecks(executable, repository, output, node, results);
#endif
    std::string report("id,state\n");
    bool passed = true;
    size_t notRunCount = 0;
    std::string notRunIds;
    for (size_t index = 0; index < results.size(); ++index)
    {
        const bool notRun = node.empty() && (results[index].first == 974 || results[index].first == 977);
        if (notRun)
        {
            ++notRunCount;
            if (!notRunIds.empty())
            {
                notRunIds += ",";
            }
            notRunIds += std::to_string(results[index].first);
        }
        const char* state = notRun ? "NOT_RUN" : results[index].second ? "PASS" : "FAIL";
        passed = passed && results[index].second;
        report += std::to_string(results[index].first) + "," + state + "\n";
        std::printf("%d %s\n", results[index].first, state);
    }
    if (node.empty())
    {
        std::printf("RUNNER_NOT_RUN=%u ids=%s reason=Provide --node for Node-dependent selfchecks\n",
            static_cast<unsigned int>(notRunCount), notRunIds.c_str());
    }
    else
    {
        std::printf("RUNNER_NOT_RUN=0\n");
    }
    intptr_t file = CSystem::openFileHandle((output + "/runner.csv").c_str(), 2);
    if (file == -1)
    {
        return 3;
    }
    const bool written = CSystem::writeFileHandle(file, 0, reinterpret_cast<const uint8_t*>(report.data()),
        static_cast<uint32_t>(report.size()));
    const bool closed = CSystem::closeFileHandle(&file);
    return !written || !closed ? 3 : passed ? 0 : 1;
}