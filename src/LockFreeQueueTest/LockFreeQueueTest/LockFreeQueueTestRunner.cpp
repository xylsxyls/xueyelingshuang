#include "LockFreeQueueTestRunner.h"
#include "LockFreeQueueTestEnvironment.h"
#include "LockFreeQueueTestResults.h"
#include "LockFreeQueueTestWhitebox.h"
#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <sstream>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#endif

LockFreeQueueTestRunner::LockFreeQueueTestRunner(const LockFreeQueueTestTool& tool) :
m_tool(&tool), m_batch(tool.batch()), m_plan(Json::arrayValue), m_commands(Json::arrayValue),
m_inheritedAffinity(LockFreeQueueTestTool::affinity())
{

}

bool LockFreeQueueTestRunner::core(int32_t id)
{
    return id >= 1 && id <= LockFreeQueueTestConfiguration && g_lockFreeQueueCases[id - 1].core;
}

bool LockFreeQueueTestRunner::pressure(int32_t id)
{
    return LockFreeQueuePressure(id);
}

std::set<int32_t> LockFreeQueueTestRunner::select(const std::string& text, bool* retired)
{
    if (retired)
    {
        *retired = false;
    }
    if (!LockFreeQueueRegistryValid())
    {
        throw std::runtime_error("Invalid test registry");
    }
    std::set<int32_t> result;
    if (text == "all" || text == "instant" || text == "stress")
    {
        for (int32_t i = 1; i <= LockFreeQueueTestConfiguration; ++i)
        {
            if (i != LockFreeQueueTestRetired24 && (text == "all" || (text == "stress" ? pressure(i) : !pressure(i))))
            {
                result.insert(i);
            }
        }
        return result;
    }
    result = LockFreeQueueSelectCases(text, retired);
    if (result.empty())
    {
        throw std::runtime_error("Invalid case list or no active cases in 1..50");
    }
    return result;
}

std::vector<std::string> LockFreeQueueTestRunner::validatedList(const std::string& option, const std::string& defaults, const std::string& allowed) const
{
    std::vector<std::string> values = m_tool->list(option, defaults), choices = LockFreeQueueTestTool::split(allowed, ',');
    for (size_t i = 0; i < values.size(); ++i)
    {
        if (std::find(choices.begin(), choices.end(), values[i]) == choices.end())
        {
            throw std::runtime_error("Invalid " + option + ": " + values[i]);
        }
    }
    return values;
}

std::vector<std::string> LockFreeQueueTestRunner::arches(const std::string& fallback) const
{
    std::string value = m_tool->option("arch", fallback);
    if (value == "both")
    {
        return std::vector<std::string>({"x64", "Win32"});
    }
    if (value != "x64" && value != "Win32")
    {
        throw std::runtime_error("Expected --arch both|x64|Win32");
    }
    return std::vector<std::string>(1, value);
}

uint64_t LockFreeQueueTestRunner::cpuMask(const std::string& text)
{
    if (text.empty() || text.find_first_not_of("0123456789abcdefABCDEFxX") != std::string::npos)
    {
        throw std::runtime_error("Invalid CPU mask");
    }
    size_t used = 0;
    const bool hexadecimal = text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X');
    const uint64_t value = std::stoull(text, &used, hexadecimal ? 16 : 10);
    if (!value || used != text.size())
    {
        throw std::runtime_error("Invalid CPU mask");
    }
    return value;
}

std::string LockFreeQueueTestRunner::buildDirectory(const std::string& arch, const std::string& version) const
{
    return LockFreeQueueTestTool::join(m_batch, "build/" + arch + "/" + version);
}

std::string LockFreeQueueTestRunner::input(const std::string& version, const std::string& file) const
{
    return LockFreeQueueTestTool::join(m_batch, "input/" + version + "/" + file);
}

void LockFreeQueueTestRunner::freeze(const std::string& file, const std::string& bytes)
{
    typedef LockFreeQueueTestTool IO;
    IO::inside(file, m_batch);
    std::string relative = file.substr(m_batch.size() + 1), hash = IO::digest(bytes);
    if (m_hashes.isMember(relative) && m_hashes[relative].asString() != hash)
    {
        throw std::runtime_error("Frozen input changed: " + file);
    }
    if (IO::exists(file))
    {
        if (IO::read(file) != bytes)
        {
            throw std::runtime_error("Existing evidence changed: " + file);
        }
    }
    else
    {
        IO::write(file, bytes);
    }
    m_hashes[relative] = hash;
}


void LockFreeQueueTestRunner::snapshot(const std::string& version, const std::string& directory)
{
    typedef LockFreeQueueTestTool IO;
    if (!IO::exists(IO::join(directory, "LockFreeQueue.h")))
    {
        throw std::runtime_error("Missing Queue input: " + directory);
    }
    std::vector<std::string> files = IO::sources(directory), tests = IO::sources(m_tool->tests());
    files.insert(files.end(), tests.begin(), tests.end());
    for (size_t i = 0; i < files.size(); ++i)
    {
        freeze(input(version, IO::name(files[i])), IO::compiled(IO::read(files[i])));
    }
}

std::vector<std::string> LockFreeQueueTestRunner::flags(const std::string& configuration) const
{
    bool debug = configuration == "Debug";
    if (!debug && configuration != "Release")
    {
        throw std::runtime_error("Expected Debug or Release");
    }
    std::vector<std::string> result = {"cl", "/nologo", "/EHsc", "/W4", debug ? "/MDd" : "/MD", debug ? "/Od" : "/O2", "/Zi"};
    if (debug)
    {
        result.push_back("/D_DEBUG");
    }
    else
    {
        result.push_back("/DNDEBUG");
    }
    return result;
}

void LockFreeQueueTestRunner::build(const std::string& arch, const std::string& config, const std::string& version,
    const std::string& target, const std::vector<std::vector<std::string>>& commands)
{
    typedef LockFreeQueueTestTool IO;
    std::string folder = buildDirectory(arch, version), script = "@echo off\r\nchcp 65001 >nul\r\nsetlocal DisableDelayedExpansion\r\ncall ";
    script += IO::quote(m_tool->option("vcvars", "C:/Program Files (x86)/Microsoft Visual Studio 12.0/VC/vcvarsall.bat"));
    script += arch == "x64" ? " amd64\r\n" : " x86\r\n";
    // 批处理的 if errorlevel 1 只覆盖正值，编译器异常退出也必须中止本次构建。
    script += "if not \"%errorlevel%\"==\"0\" exit /b 2\r\ncd /d " + IO::quote(folder) + "\r\nif not \"%errorlevel%\"==\"0\" exit /b 2\r\n";
    if (target == "platform")
    {
        // 用快照中的 PlatformTest 为本位宽和运行库生成私有归档，避免覆盖公共 SDK。
        const std::string platform = IO::join(m_tool->root(), "src/PlatformTest/PlatformTest/src");
        const char* sources[] = {"PlatformTest.cpp", "PlatformTestAPI.h", "PlatformTest.h", "PlatformTest.inl", "PlatformTestMacroLib.h"};
        for (size_t i = 0; i < sizeof(sources) / sizeof(sources[0]); ++i)
        {
            freeze(input("platform/PlatformTest", i == 4 ? "PlatformTestMacro.h" : sources[i]),
                IO::compiled(IO::read(IO::join(platform, sources[i]))));
        }
        const bool debug = config == "Debug";
        script += std::string("cl /nologo /c /EHsc ") + (debug ? "/MDd /Od " : "/MD /O2 ") +
            IO::quote(input("platform/PlatformTest", "PlatformTest.cpp")) + "\r\nif not \"%errorlevel%\"==\"0\" exit /b 1\r\n";
        script += std::string("lib /nologo /OUT:PlatformTest") + (debug ? "d" : "") +
            ".lib PlatformTest.obj\r\nif not \"%errorlevel%\"==\"0\" exit /b 1\r\n";
    }
    if ((target == "bench" && version != "current") || target == "tests" || target == "pool-current")
    {
        script += "set \"INCLUDE=" + input("platform", "") + ";%INCLUDE%\"\r\n";
    }
    for (size_t i = 0; i < commands.size(); ++i)
    {
        for (size_t j = 0; j < commands[i].size(); ++j)
        {
            if (j)
            {
                script += ' ';
            }
            script += IO::quote(commands[i][j]);
        }
        script += "\r\nif not \"%errorlevel%\"==\"0\" exit /b 1\r\n";
    }
    script += "exit /b 0\r\n";
    std::string path = IO::join(folder, "build-" + target + ".cmd");
    freeze(path, script);
    Json::Value meta;
    meta["kind"] = "build";
    meta["arch"] = arch;
    meta["configuration"] = config;
    if (target.compare(0, 8, "project-") == 0)
    {
        const std::string stem = config == "Debug" ? "LockFreeQueued" : "LockFreeQueue";
        meta["binary"] = IO::join(IO::join(folder, target), target == "project-test" ?
            "LockFreeQueueTest.exe" : stem + (target == "project-dll" ? ".dll" : ".lib"));
    }
    else
    {
        meta["binary"] = IO::join(folder, target == "platform" ?
            (config == "Debug" ? "PlatformTestd.lib" : "PlatformTest.lib") : target + ".exe");
    }
    if (target == "consumer-dll")
    {
        meta["provider"] = IO::join(folder, "provider.dll");
    }
    add("build/" + arch + "/" + version + "/" + target,
        std::vector<std::string>({IO::join(m_batch, "host/LockFreeQueueTestTool.exe"), "run-script", path}), folder, meta);
}

void LockFreeQueueTestRunner::add(const std::string& label, const std::vector<std::string>& command, const std::string& cwd,
    const Json::Value& meta, int32_t timeout)
{
    Json::Value row;
    row["label"] = label;
    row["cwd"] = cwd;
    row["meta"] = meta;
    const std::string kind = meta["kind"].asString();
    if (kind == "core" || kind == "performance" || kind == "shared-ptr" || kind == "scheduling")
    {
        row["meta"]["require_target"] = true;
        row["meta"]["configuration"] = meta.get("configuration", "Release");
        if (kind == "scheduling")
        {
            const uint64_t mask = cpuMask(meta["mask"].asString());
            if ((mask & m_inheritedAffinity) != mask)
            {
                throw std::runtime_error("Unavailable scheduling CPU mask");
            }
            row["meta"]["expected_mask"] = std::to_string(mask);
        }
    }
    // 计量程序在解析参数前先绑核，非法参数探针也必须确认计划，不能用绑核失败冒充拒绝参数。
    if (kind == "performance" || kind == "shared-ptr" || (kind == "core" && meta.isMember("version")) ||
        meta.get("benchmark_cli", false).asBool())
    {
        const char* plan = std::getenv("LOCK_FREE_QUEUE_TEST_CPU_PLAN");
        if (plan && *plan)
        {
            row["meta"]["expected_cpu_plan"] = plan;
        }
    }
    row["timeout_seconds"] = timeout;
    for (size_t i = 0; i < command.size(); ++i)
    {
        row["command"].append(command[i]);
    }
    if (!m_labels.insert(label).second)
    {
        throw std::runtime_error("Duplicate plan label: " + label);
    }
    m_plan.append(row);
}

void LockFreeQueueTestRunner::functional()
{
    typedef LockFreeQueueTestTool IO;
    bool retired = false;
    const std::set<int32_t> selected = select(m_tool->option("cases", "all"), &retired);
    if (retired)
    {
        std::cerr << "SKIP retired id=24" << std::endl;
    }
    const int32_t repeat = m_tool->number("repeat", 3, 1, 1000);
    const int32_t seconds = m_tool->option("stress-seconds").empty() ? 0 : m_tool->number("stress-seconds", 0, 1, 86400);
    if (seconds && !selected.count(25) && !selected.count(36))
    {
        throw std::runtime_error("--stress-seconds requires case 25 or 36");
    }
    if (m_tool->flag("consumers") || std::any_of(selected.begin(), selected.end(), [](int32_t id) { return !core(id); }))
    {
        snapshot("current", m_tool->source());
    }
    if (selected.count(9) || selected.count(23))
    {
        const char* libraries[] = {"LockFreeMap", "LockFreeHashMap", "Semaphore"};
        for (size_t i = 0; i < 3; ++i)
        {
            std::string source = m_tool->option("peer-snapshot-dir").empty() ? IO::join(m_tool->root(), std::string("src/") + libraries[i] + "/" + libraries[i] + "/src") : IO::join(m_tool->option("peer-snapshot-dir"), libraries[i]);
            std::vector<std::string> files = IO::sources(source);
            for (size_t j = 0; j < files.size(); ++j)
            {
                freeze(input(std::string("peers/") + libraries[i], IO::name(files[j])), IO::compiled(IO::read(files[j])));
            }
        }
    }
    const bool hasCore = std::any_of(selected.begin(), selected.end(), core);
    const std::string whitebox = IO::join(m_batch, "whitebox");
    if (hasCore || m_tool->flag("projects"))
    {
        for (const auto& file : IO::sources(m_tool->source()))
        {
            freeze(input("library", IO::name(file)), IO::read(file));
        }
    }
    if (m_tool->flag("projects"))
    {
        // MSBuild 需要原工程目录解析相对路径。每次规划与续跑都核对直接工程及其子工程。
        const std::string library = IO::join(m_tool->root(), "src/LockFreeQueue/LockFreeQueue/vcxproj");
        for (const std::string& project : {IO::join(library, "LockFreeQueue.vcxproj"),
            IO::join(library, "LockFreeQueue_lib.vcxproj"), IO::join(m_tool->tests(), "LockFreeQueueTest.vcxproj"),
            IO::join(m_tool->tests(), "LockFreeQueueTestTool.vcxproj")})
        {
            freeze(input("projects", IO::name(project)), IO::read(project));
        }
    }
    if (hasCore)
    {
        for (const auto& file : IO::sources(m_tool->tests()))
        {
            freeze(input("core", IO::name(file)), IO::compiled(IO::read(file)));
        }
        LockFreeQueueTestWhitebox::prepare(*m_tool, input("library", ""), whitebox);
        for (const auto& file : IO::sources(whitebox))
        {
            freeze(file, IO::read(file));
        }
    }
    std::vector<std::string> platforms = m_tool->flag("matrix") ? std::vector<std::string>({"Win32", "x64"}) : arches("x64");
    std::vector<std::string> configs = m_tool->flag("matrix") ? std::vector<std::string>({"Debug", "Release"}) : std::vector<std::string>(1, m_tool->option("configuration", "Release"));
    for (size_t a = 0; a < platforms.size(); ++a)
    {
        for (size_t c = 0; c < configs.size(); ++c)
        {
            std::string arch = platforms[a], config = configs[c], version = "tests-" + config;
            std::string folder = buildDirectory(arch, version);
            const Json::Value::UInt firstCommand = m_plan.size();
            // 同一位宽和配置只构建一份归档。独立构建记录也能在恢复批次时校验归档。
            if (hasCore || selected.count(38) || selected.count(40) || m_tool->flag("projects"))
            {
                build(arch, config, version, "platform", std::vector<std::vector<std::string>>());
            }
            std::vector<std::string> base = flags(config);
            if (hasCore)
            {
                std::vector<std::string> coreCommand = base;
                coreCommand.insert(coreCommand.end(), {"/DLOCK_FREE_QUEUE_TESTING", "/I" + whitebox, "/I" + input("core", ""), "/Fetests.exe", input("core", "LockFreeQueueTest.cpp")});
                std::vector<std::string> retryCommand = base;
                retryCommand.insert(retryCommand.end(), {"/DLOCK_FREE_QUEUE_TESTING", "/I" + whitebox,
                    "/I" + input("core", ""), "/c", "/Foretry-contract.obj", input("core", "LockFreeQueueRetryContract.cpp")});
                coreCommand.push_back("retry-contract.obj");
                std::vector<std::vector<std::string>> commands;
                commands.push_back(retryCommand);
                commands.push_back(coreCommand);
                build(arch, config, version, "tests", commands);
                if (selected.count(47))
                {
                    const std::string demo = input("core", "usage-demo.cpp");
                    freeze(demo, IO::compiled(IO::usageDemo(IO::read(IO::join(m_tool->root(), "src/LockFreeQueue/LockFreeQueue/src/LockFreeQueue.cpp")))));
                    std::vector<std::string> demoCommand = base;
                    demoCommand.insert(demoCommand.end(), {"/I" + input("library", ""), "/Feusage-demo.exe", demo});
                    build(arch, config, version, "usage-demo", std::vector<std::vector<std::string>>(1, demoCommand));
                    Json::Value demoMeta;
                    demoMeta["kind"] = "demo";
                    add(arch + "/" + config + "/usage-demo", {IO::join(folder, "usage-demo.exe")}, folder, demoMeta);
                }
            }
            // 每个编号独立执行，单项失败、超时或中断不污染其他项的结果。
            for (std::set<int32_t>::const_iterator id = selected.begin(); id != selected.end(); ++id)
            {
                if (!core(*id) || (seconds && (*id == 25 || *id == 36)))
                {
                    continue;
                }
                Json::Value meta;
                meta["kind"] = "core";
                meta["arch"] = arch;
                meta["configuration"] = config;
                meta["ids"].append(*id);
                if (*id == 47)
                {
                    meta["required_demo"] = arch + "/" + config + "/usage-demo";
                }
                meta["require_summary"] = true;
                add(arch + "/" + config + "/core-" + IO::integer(*id),
                    {IO::join(folder, "tests.exe"), IO::integer(*id)}, folder, meta);
            }
            if (seconds)
            {
                for (int32_t id = 25; id <= 36; id += 11)
                {
                    if (!selected.count(id))
                    {
                        continue;
                    }
                    Json::Value meta;
                    meta["steady_seconds"] = seconds;
                    meta["kind"] = "core";
                    meta["arch"] = arch;
                    meta["configuration"] = config;
                    meta["ids"].append(id);
                    add(arch + "/" + config + "/steady-" + IO::integer(id), {IO::join(folder, "tests.exe"), IO::integer(id), IO::integer(seconds)}, folder, meta, seconds + 30);
                }
            }
            if (selected.count(9) || selected.count(23))
            {
                std::vector<std::string> peers = IO::sources(input("peers/Semaphore", ""));
                std::vector<std::vector<std::string>> commands;
                std::vector<std::string> link = {"link", "/nologo", "/OUT:integration.exe"};
                peers.insert(peers.begin(), input("current", "LockFreeQueueIntegration.cpp"));
                for (size_t i = 0; i < peers.size(); ++i)
                {
                    std::string file = IO::name(peers[i]);
                    if (file.size() < 4 || file.substr(file.size() - 4) != ".cpp")
                    {
                        continue;
                    }
                    std::vector<std::string> command = base;
                    command.insert(command.end(), {"/DSTATIC_LIB", "/DNOMINMAX", "/I" + input("current", ""), "/I" + input("peers", ""), "/c", peers[i]});
                    commands.push_back(command);
                    link.push_back(file.substr(0, file.size() - 4) + ".obj");
                }
                commands.push_back(link);
                build(arch, config, version, "integration", commands);
                for (int32_t id = 9; id <= 23; id += 14)
                {
                    if (selected.count(id))
                    {
                        Json::Value meta;
                        meta["kind"] = "core";
                        meta["arch"] = arch;
                        meta["configuration"] = config;
                        meta["ids"].append(id);
                        add(arch + "/" + config + "/case-" + IO::integer(id), {IO::join(folder, "integration.exe"), IO::integer(id)}, folder, meta);
                    }
                }
            }
            const std::string implementation = "current";
            for (int32_t pools = 0; pools < 2; ++pools)
            {
                std::set<int32_t> cases = pools ? std::set<int32_t>({38, 40}) : std::set<int32_t>({5, 22, 33, 35});
                std::vector<int32_t> chosen;
                std::set_intersection(cases.begin(), cases.end(), selected.begin(), selected.end(), std::back_inserter(chosen));
                if (chosen.empty())
                {
                    continue;
                }
                std::string target = (pools ? "pool-" : "measure-") + implementation;
                std::vector<std::string> command = base;
                if (pools)
                {
                    command.push_back("/DLOCK_FREE_QUEUE_BENCH_VARIANT=1");
                }
                command.insert(command.end(), {"/Fe" + target + ".exe", input(implementation, pools ? "LockFreeQueuePerformance.cpp" : "LockFreeQueueMeasurements.cpp"), "/link", "Psapi.lib"});
                build(arch, config, version, target, std::vector<std::vector<std::string>>(1, command));
                for (int32_t r = 1; r <= (config == "Debug" ? 1 : repeat); ++r)
                {
                    for (size_t i = 0; i < chosen.size(); ++i)
                    {
                        Json::Value meta;
                        meta["kind"] = "core";
                        meta["ids"].append(chosen[i]);
                        meta["arch"] = arch;
                        meta["configuration"] = config;
                        meta["version"] = implementation;
                        std::vector<std::string> args = {IO::join(folder, target + ".exe"), IO::integer(chosen[i])};
                        if (pools)
                        {
                            args.push_back("--no-allocation-count");
                            meta["kind"] = "performance";
                            meta["suite"] = IO::integer(chosen[i]);
                            meta["profile"] = "default";
                            meta["expected_profile"] = 2;
                            meta["expected_variant"] = 1;
                            meta["counted"] = false;
                        }
                        const std::string label = arch + "/" + config + "/case-" + IO::integer(chosen[i]) + "-" + implementation + "-" + IO::integer(r);
                        meta["round"] = r;
                        // 单独保留分配核验轮，正式计时不在分配路径更新共享计数器。
                        const bool tracked = chosen[i] == 5 || chosen[i] == 33 || chosen[i] == 35;
                        const size_t passes = tracked && r == 1 ? 2 : 1;
                        for (size_t pass = 0; pass < passes; ++pass)
                        {
                            Json::Value run = meta;
                            std::vector<std::string> commandLine = args;
                            std::string name = label;
                            if (tracked)
                            {
                                run["counted"] = pass != 0;
                                if (pass == 0)
                                {
                                    commandLine.push_back("--no-allocation-count");
                                }
                                else
                                {
                                    name += "-allocation";
                                }
                            }
                            add(name, commandLine, folder, run);
                            if (chosen[i] == 5)
                            {
                                run["preallocated"] = true;
                                commandLine.push_back("--preallocated");
                                add(name + "-preallocated", commandLine, folder, run);
                            }
                        }
                    }
                }
            }
            if (selected.count(46))
            {
                std::vector<std::string> command = base;
                command.insert(command.end(), {"/Feshared.exe", input("current", "LockFreeQueueSharedPtrBenchmark.cpp"), "/link", "Psapi.lib"});
                build(arch, config, version, "shared", std::vector<std::vector<std::string>>(1, command));
                const int32_t producers[] = {1, 4, 8, 16};
                for (size_t i = 0; i < 4; ++i)
                {
                    for (int32_t r = 1; r <= repeat; ++r)
                    {
                        Json::Value meta;
                        meta["kind"] = "shared-ptr";
                        meta["ids"].append(46);
                        meta["items"] = 20000000.0;
                        meta["producers"] = double(producers[i]);
                        meta["arch"] = arch;
                        meta["version"] = "current";
                        meta["configuration"] = config;
                        meta["mode"] = "plain";
                        meta["round"] = r;
                        add(arch + "/" + config + "/case-46-p" + IO::integer(producers[i]) + "-" + IO::integer(r),
                        {IO::join(folder, "shared.exe"), "46", IO::integer(producers[i]), "20000000", "0", "0", "0"}, folder, meta, 300);
                        meta["mode"] = "bound";
                        add(arch + "/" + config + "/case-46-bound-p" + IO::integer(producers[i]) + "-" + IO::integer(r),
                        {IO::join(folder, "shared.exe"), "46", IO::integer(producers[i]), "20000000", "1", "0", "0"}, folder, meta, 300);
                    }
                }
            }
            if (m_tool->flag("consumers"))
            {
                for (int32_t staticLink = 0; staticLink < 2; ++staticLink)
                {
                    std::string target = staticLink ? "consumer-lib" : "consumer-dll", file = input("current", "LockFreeQueueConsumer.cpp");
                    std::vector<std::string> common = base;
                    if (staticLink)
                    {
                        common.push_back("/DLOCK_FREE_QUEUE_TEST_STATIC");
                    }
                    std::vector<std::string> provider = common, consumer = common;
                    provider.insert(provider.end(), {"/DLOCK_FREE_QUEUE_TEST_PROVIDER", "/c", "/Foprovider.obj", file});
                    consumer.insert(consumer.end(), {file, "/Fe" + target + ".exe", staticLink ? "provider-static.lib" : "provider.lib"});
                    std::vector<std::string> link = staticLink ? std::vector<std::string>({"lib", "/nologo", "provider.obj", "/OUT:provider-static.lib"}) :
                    std::vector<std::string>({"link", "/nologo", "/DLL", "provider.obj", "/OUT:provider.dll", "/IMPLIB:provider.lib"});
                    build(arch, config, version, target, {provider, link, consumer});
                    Json::Value meta;
                    meta["kind"] = "module";
                    meta["pointer_bytes"] = arch == "x64" ? 8 : 4;
                    add(arch + "/" + config + "/" + target, {IO::join(folder, target + ".exe")}, folder, meta);
                }
            }
            if (m_tool->flag("projects"))
            {
                const char* kinds[] = {"dll", "lib", "test"};
                for (size_t i = 0; i < 3; ++i)
                {
                    std::string project = i == 2 ? IO::join(m_tool->tests(), "LockFreeQueueTest.vcxproj") : IO::join(m_tool->root(), std::string("src/LockFreeQueue/LockFreeQueue/vcxproj/LockFreeQueue") + (i == 1 ? "_lib" : "") + ".vcxproj");
                    std::string output = IO::join(folder, std::string("project-") + kinds[i]);
                    // 先由适配器确认已加入本次作业，再允许 MSBuild 创建编译器和链接器。
                    build(arch, config, version, std::string("project-") + kinds[i], {{"C:/Program Files (x86)/MSBuild/12.0/Bin/MSBuild.exe", project,
                        "/nologo", "/t:Rebuild", "/p:Configuration=" + config, "/p:Platform=" + arch, "/p:OutDir=" + output + "/", "/p:IntDir=" + output + "/obj/",
                        "/p:QueueTestHeaders=" + input("library", ""), "/p:QueueTestPlatformInclude=" + input("platform", ""), "/p:QueueTestPlatformLib=" + folder}});
                    if (i == 2)
                    {
                        Json::Value check;
                        check["kind"] = "core";
                        check["arch"] = arch;
                        check["configuration"] = config;
                        const int32_t ids[] = {1, 11, 16, 17, 20, 21, 39};
                        check["require_summary"] = true;
                        for (size_t j = 0; j < sizeof(ids) / sizeof(ids[0]); ++j)
                        {
                            if (selected.count(ids[j]))
                            {
                                check["ids"] = Json::Value(Json::arrayValue);
                                check["ids"].append(ids[j]);
                                add(arch + "/" + config + "/project-test-" + IO::integer(ids[j]),
                                    {IO::join(output, "LockFreeQueueTest.exe"), IO::integer(ids[j])}, folder, check);
                            }
                        }
                    }
                }
            }
            // 先保持依赖项的相对次序。全量按类型分组，指定编号在各配置内稳定升序。
            const bool all = m_tool->option("cases", "all") == "all";
            std::set<int32_t> planned;
            std::multimap<int32_t, Json::Value> ordered;
            for (Json::Value::UInt i = firstCommand; i < m_plan.size(); ++i)
            {
                const Json::Value& meta = m_plan[i]["meta"];
                const int32_t id = meta.isMember("ids") ? meta["ids"][0u].asInt() : 0;
                if (id)
                {
                    planned.insert(id);
                }
                ordered.emplace(id + (all && id && pressure(id) ? 100 : 0), m_plan[i]);
            }
            if (planned != selected)
            {
                throw std::runtime_error("Test plan does not cover the selected cases");
            }
            m_plan.resize(firstCommand);
            for (const auto& item : ordered)
            {
                m_plan.append(item.second);
            }
        }
    }
    // 保留本批次的跳过计数，续跑时核对计划。
    if (m_plan.size())
    {
        m_plan[0u]["meta"]["retired_skipped"] = retired ? 1 : 0;
    }
}

void LockFreeQueueTestRunner::performance()
{
    typedef LockFreeQueueTestTool IO;
    const std::vector<std::string> profiles = {"fixed", "dynamic", "default", "positive", "finite_positive", "grown_reuse"};
    const std::vector<std::string> selectedSuites = validatedList("suite", "35,extra,38,40", "35,extra,38,40");
    const std::vector<std::string> selectedProfiles = validatedList("profiles", "fixed,dynamic,default,positive,finite_positive,grown_reuse", "fixed,dynamic,default,positive,finite_positive,grown_reuse");
    std::vector<std::string> versions = validatedList("calls", "push,tryPush,producer_tryPush,producer_push", "push,tryPush,producer_tryPush,producer_push,std_list_mutex");
    const std::map<std::string, int32_t> variants = {{"push", 1}, {"tryPush", 2}, {"producer_tryPush", 3}, {"producer_push", 4}, {"std_list_mutex", 0}};
    const int32_t rounds = m_tool->number("rounds", 5, 1, 1000);
    const int32_t allocation = m_tool->number("allocation-rounds", 1, 1, 1000);
    if (selectedSuites.size() == 1 && selectedSuites[0] == "40")
    {
        versions.erase(std::remove_if(versions.begin(), versions.end(), [&](const std::string& name)
        {
            return variants.at(name) > 1;
        }), versions.end());
        if (versions.empty())
        {
            throw std::runtime_error("Wave requires push or std_list_mutex");
        }
    }
    snapshot("current", m_tool->source());
    std::vector<std::string> platforms = arches();
    for (size_t a = 0; a < platforms.size(); ++a)
    {
        build(platforms[a], "Release", "common", "platform", std::vector<std::vector<std::string>>());
        for (size_t v = 0; v < versions.size(); ++v)
        {
            std::vector<std::string> command = flags("Release");
            command.push_back("/DLOCK_FREE_QUEUE_BENCH_VARIANT=" + IO::integer(variants.at(versions[v])));
            if (versions[v] == "std_list_mutex")
            {
                command.push_back("/DLOCK_FREE_QUEUE_LIST_MUTEX");
            }
            command.insert(command.end(), {"/Febench.exe", input("current", "LockFreeQueuePerformance.cpp"), "/link", "/LIBPATH:" + buildDirectory(platforms[a], "common"), "Psapi.lib"});
            build(platforms[a], "Release", versions[v], "bench", std::vector<std::vector<std::string>>(1, command));
            Json::Value meta;
            meta["kind"] = "cli";
            meta["benchmark_cli"] = true;
            meta["expected_exit"] = 2;
            std::string folder = buildDirectory(platforms[a], versions[v]);
            add("cli/" + platforms[a] + "-" + versions[v], {IO::join(folder, "bench.exe"), "invalid"}, folder, meta);
        }
    }
    // One plan lists every timing/counter run; summary verifies this exact complete plan.
    std::set<std::string> missing(selectedSuites.begin(), selectedSuites.end());
    const std::vector<std::string> phases = {"main", "allocation"};
    for (size_t ph = 0; ph < phases.size(); ++ph)
    {
        std::string phase = phases[ph];
        const int32_t count = phase == "main" ? rounds : allocation;
        for (size_t a = 0; a < platforms.size(); ++a)
        {
            for (int32_t turn = 1; turn <= count; ++turn)
            {
                std::vector<std::string> order = versions;
                std::rotate(order.begin(), order.begin() + (turn - 1) % order.size(), order.end());
                const char* suites[] = {"35", "extra", "38", "40"};
                for (size_t s = 0; s < 4; ++s)
                {
                    std::string suite = suites[s];
                    if (std::find(selectedSuites.begin(), selectedSuites.end(), suite) == selectedSuites.end())
                    {
                        continue;
                    }
                    for (size_t p = 0; p < profiles.size(); ++p)
                    {
                        if (std::find(selectedProfiles.begin(), selectedProfiles.end(), profiles[p]) == selectedProfiles.end())
                        {
                            continue;
                        }
                        if (s >= 2 && p != 2)
                        {
                            continue;
                        }
                        if (s == 1 && (p >= 3))
                        {
                            continue;
                        }
                        for (size_t v = 0; v < order.size(); ++v)
                        {
                            if (s == 3 && variants.at(order[v]) > 1)
                            {
                                continue;
                            }
                            std::string folder = buildDirectory(platforms[a], order[v]);
                            Json::Value meta;
                            meta["kind"] = "performance";
                            meta["phase_group"] = phase;
                            meta["arch"] = platforms[a];
                            meta["version"] = order[v];
                            meta["profile"] = profiles[p];
                            meta["expected_profile"] = static_cast<int32_t>(p);
                            meta["expected_variant"] = variants.at(order[v]);
                            missing.erase(suite);
                            meta["suite"] = suite;
                            if (suite != "extra")
                            {
                                meta["ids"].append(std::atoi(suite.c_str()));
                            }
                            meta["round"] = turn;
                            meta["counted"] = phase == "allocation";
                            meta["reference"] = order[v] == "std_list_mutex";
                            std::vector<std::string> args = {IO::join(folder, "bench.exe"), suite};
                            if (phase != "allocation")
                            {
                                args.push_back("--no-allocation-count");
                            }
                            add(phase + "/" + platforms[a] + "-" + profiles[p] + "-" + suite + "-" + order[v] + "-" + IO::integer(turn), args, folder, meta, 240);
                        }
                    }
                }
            }
        }
    }
    if (!missing.empty() && !m_tool->option("suite").empty())
    {
        throw std::runtime_error("No compatible profile/call for requested suite " + *missing.begin());
    }
}

void LockFreeQueueTestRunner::sharedPtr()
{
    typedef LockFreeQueueTestTool IO;
    int32_t items = m_tool->number("items", 20000000, 16, 20000000), rounds = m_tool->number("rounds", 5, 1, 1000);
    if (items % 16)
    {
        throw std::runtime_error("Item count must be divisible by 16");
    }
    const std::string version = "current";
    snapshot(version, m_tool->source());
    std::vector<std::string> platforms = arches(), producers = validatedList("producers", "1,4,8,16", "1,4,8,16");
    std::vector<std::string> modes = validatedList("modes", "plain,bound", "plain,bound,prefix,distributed,reserved,distributed_pop");
    std::map<std::string, std::vector<std::string>> switches = {{"plain", {"0", "0", "0"}}, {"bound", {"1", "0", "0"}},
    {"prefix", {"1", "1", "0"}}, {"distributed", {"1", "1", "1"}}, {"reserved", {"1", "1", "1", "1"}}, {"distributed_pop", {"1", "0", "1"}}};
    for (size_t a = 0; a < platforms.size(); ++a)
    {
        std::vector<std::string> command = flags("Release");
        command.insert(command.end(), {"/Febench.exe", input(version, "LockFreeQueueSharedPtrBenchmark.cpp"), "/link", "Psapi.lib"});
        build(platforms[a], "Release", version, "bench", std::vector<std::vector<std::string>>(1, command));
    }
    for (size_t a = 0; a < platforms.size(); ++a)
    {
        for (int32_t turn = 1; turn <= rounds; ++turn)
        {
            if (turn > 1)
            {
                std::rotate(modes.begin(), modes.begin() + 1, modes.end());
            }
            for (size_t p = 0; p < producers.size(); ++p)
            {
                for (size_t m = 0; m < modes.size(); ++m)
                {
                    const std::string folder = buildDirectory(platforms[a], version);
                    std::vector<std::string> command = {IO::join(folder, "bench.exe"), "46", producers[p], IO::integer(items)};
                    command.insert(command.end(), switches[modes[m]].begin(), switches[modes[m]].end());
                    Json::Value meta;
                    meta["kind"] = "shared-ptr";
                    meta["arch"] = platforms[a];
                    meta["version"] = version;
                    meta["mode"] = modes[m];
                    meta["round"] = turn;
                    meta["items"] = double(items);
                    meta["producers"] = std::strtod(producers[p].c_str(), nullptr);
                    meta["acceptance_workload"] = items == 20000000;
                    meta["ids"].append(46);
                    add("runs/" + platforms[a] + "-" + version + "-" + modes[m] + "-p" + producers[p] + "-r" + IO::integer(turn), command, folder, meta, 300);
                }
            }
        }
    }
}

void LockFreeQueueTestRunner::scheduling()
{
    typedef LockFreeQueueTestTool IO;
    const std::string version = "current";
    snapshot(version, m_tool->source());
    int32_t duration = m_tool->number("duration-ms", 2000, 100, 60000), rounds = m_tool->number("rounds", 2, 1, 1000);
    std::vector<std::string> platforms = arches(), masks = m_tool->list("masks", "1,3");
    std::vector<std::string> modes = validatedList("modes", "0,1,2,3,4,5", "0,1,2,3,4,5,6,7,8,9");
    std::vector<std::string> capacities = validatedList("capacities", "65536", "256,65536,1048576,20000000");
    std::vector<std::string> producers = validatedList("producers", "1,4,8,16", "1,4,8,16");
    // 每项调度计划仅固定键、标签和命令参数就超过 256 字节。先排除必然超限
    // 的笛卡尔积，避免生成数百万个对象。写文件时还要按实际序列化长度核查。
    const size_t maxMasks = IO::kMaxFileBytes / 256 / rounds / platforms.size() /
        producers.size() / modes.size() / 2 / capacities.size();
    if (masks.size() > maxMasks)
    {
        throw std::runtime_error("Scheduling plan exceeds 256 MiB. Split by masks, modes or rounds.");
    }
    for (size_t a = 0; a < platforms.size(); ++a)
    {
        std::vector<std::string> command = flags("Release");
        command.insert(command.end(), {"/Fescheduling.exe", input(version, "LockFreeQueueScheduling.cpp")});
        build(platforms[a], "Release", version, "scheduling", std::vector<std::vector<std::string>>(1, command));
        const std::vector<std::vector<std::string>> invalidArguments = {
            {"1junk", "100", "0", "0", "256"},
            {"99999999999999999999", "100", "0", "0", "256"},
            {"1", "100junk", "0", "0", "256"},
            {"1", "100", "0junk", "0", "256"},
            {"1", "100", "10", "0", "256"},
            {"1", "100", "0", "0junk", "256"},
            {"1", "100", "0", "0", "256junk"},
            {"1", "100", "0", "0", "257"},
            {"1", "100", "0", "0", "256", "unknown-control"},
            {"1", "100", "0", "0", "256", "stall-consumer"},
            {"1", "499", "0", "0", "256", "stall-producer"},
            {"0", "100", "0", "0", "256"},
            {"1", "99", "0", "0", "256"}
        };
        for (size_t i = 0; i < invalidArguments.size(); ++i)
        {
            Json::Value meta;
            meta["kind"] = "cli";
            meta["expected_exit"] = 2;
            const std::string folder = buildDirectory(platforms[a], version);
            std::vector<std::string> arguments = invalidArguments[i];
            arguments.insert(arguments.begin(), IO::join(folder, "scheduling.exe"));
            add("cli/scheduling-" + platforms[a] + "-" + IO::integer(i), arguments, folder, meta, 10);
        }
        const char* controls[] = {"stall-producer", "stall-consumer"};
        for (size_t i = 0; i < 2; ++i)
        {
            Json::Value meta;
            meta["kind"] = "scheduling";
            meta["version"] = "current";
            meta["arch"] = platforms[a];
            meta["mask"] = masks[0];
            meta["producers"] = 4.0;
            meta["negative_control"] = true;
            meta["stalled_lane"] = i == 0 ? 0 : 4;
            meta["mode"] = 0;
            meta["capacity"] = 65536;
            meta["cancelable"] = 0;
            meta["duration_ms"] = 2000;
            meta["phase_group"] = "preflight";
            const std::string folder = buildDirectory(platforms[a], version);
            add("oracle/" + platforms[a] + "-" + controls[i],
                {IO::join(folder, "scheduling.exe"), "4", "2000", "0", "0", "65536", controls[i]}, folder, meta, 45);
        }
    }
    for (int32_t turn = 1; turn <= rounds; ++turn)
    {
        for (size_t a = 0; a < platforms.size(); ++a)
        {
            for (size_t k = 0; k < masks.size(); ++k)
            {
                for (size_t p = 0; p < producers.size(); ++p)
                {
                    for (size_t m = 0; m < modes.size(); ++m)
                    {
                        for (int32_t cancel = 0; cancel < 2; ++cancel)
                        {
                            for (size_t c = 0; c < capacities.size(); ++c)
                            {
                                const std::string folder = buildDirectory(platforms[a], version);
                                Json::Value meta;
                                meta["kind"] = "scheduling";
                                meta["duration_ms"] = duration;
                                meta["arch"] = platforms[a];
                                meta["version"] = version;
                                meta["mask"] = masks[k];
                                meta["producers"] = std::strtod(producers[p].c_str(), nullptr);
                                meta["mode"] = std::atoi(modes[m].c_str());
                                meta["cancelable"] = cancel;
                                meta["capacity"] = std::atoi(capacities[c].c_str());
                                meta["round"] = turn;
                                add("scheduling/" + platforms[a] + "-cpu" + masks[k] + "-p" + producers[p] + "-m" + modes[m] + "-c" + IO::integer(cancel) + "-n" + capacities[c] + "-r" + IO::integer(turn) + "-" + version,
                                {IO::join(folder, "scheduling.exe"), producers[p], IO::integer(duration), modes[m], IO::integer(cancel), capacities[c]}, folder, meta, duration / 1000 + 45);
                            }
                        }
                    }
                }
            }
        }
    }
}

void LockFreeQueueTestRunner::reportCases() const
{
    typedef LockFreeQueueTestTool IO;
    Json::Value cases(Json::arrayValue);
    size_t counts[2][3] = {};
    std::map<int32_t, int> verdicts;
    std::set<std::string> passedDemos;
    for (Json::Value::UInt i = 0; i < m_commands.size(); ++i)
    {
        const Json::Value& record = m_commands[i];
        const Json::Value& meta = record["meta"];
        if (meta["kind"].asString() == "demo" && !record.isMember("not_run") && record["validated_exit"].asInt() == 0)
        {
            passedDemos.insert(record["label"].asString());
        }
        if (!meta.isMember("ids"))
        {
            continue;
        }
        const bool demoFailed = meta.isMember("required_demo") && !passedDemos.count(meta["required_demo"].asString());
        const bool valid = !demoFailed && record["validated_exit"].asInt() == 0;
        const bool skipped = record.isMember("not_run");
        // 异常退出时以原始记录确定哪些核心用例实际开始，未开始的单列。
        const bool partial = !valid && !skipped && meta.get("require_summary", false).asBool();
        const std::string raw = partial ? IO::plain(IO::read(IO::join(m_batch, record["relative_log"].asString()))) : "";
        for (Json::Value::UInt j = 0; j < meta["ids"].size(); ++j)
        {
            const int32_t id = meta["ids"][j].asInt();
            const bool stress = pressure(id);
            const std::string marker = " id=" + IO::integer(id) + " ";
            const bool missing = skipped || (partial && raw.find("BEGIN" + marker) == std::string::npos);
            const bool unverified = partial && !demoFailed && !missing && raw.find("PASS" + marker) != std::string::npos;
            const int state = missing ? 2 : (valid ? 0 : 1);
            ++counts[stress ? 1 : 0][state];
            // 同一编号可能跨位宽、组合和轮次。任一失败优先，未跑齐不能算通过。
            int& verdict = verdicts[id];
            if (state == 1 || (state == 2 && verdict == 0))
            {
                verdict = state;
            }
            Json::Value item;
            item["label"] = record["label"];
            item["case_id"] = id;
            const LockFreeQueueTestCase& info = g_lockFreeQueueCases[id - 1];
            item["name"] = info.name;
            item["scenario"] = info.scenario;
            item["expected"] = info.expected;
            item["type"] = stress ? "stress" : "instant";
            item["result"] = missing ? "NOT_RUN" : (valid ? "PASS" : (unverified ? "INVALID_BATCH" : "FAIL"));
            if (!valid)
            {
                item["reason"] = skipped ? record["not_run"] : record["validation_error"];
                if (demoFailed)
                {
                    item["required_demo_failed"] = meta["required_demo"];
                    if (item["reason"].isNull())
                    {
                        item["reason"] = "Required usage demo missing or failed";
                    }
                }
            }
            cases.append(item);
        }
    }
    if (cases.empty())
    {
        return;
    }
    const bool retired = m_plan[0u]["meta"].get("retired_skipped", 0).asInt() != 0;
    Json::Value report;
    report["cases"] = cases;
    const char* results[] = {"PASS", "FAIL", "NOT_RUN"};
    size_t totals[3] = {};
    for (std::map<int32_t, int>::const_iterator it = verdicts.begin(); it != verdicts.end(); ++it)
    {
        report["by_id"][IO::integer(it->first)] = results[it->second];
        ++totals[it->second];
    }
    report["distinct"]["count"] = double(verdicts.size());
    report["distinct"]["passed"] = double(totals[0]);
    report["distinct"]["failed_or_invalid"] = double(totals[1]);
    report["distinct"]["not_run"] = double(totals[2]);
    report["retired_skipped"] = retired ? 1 : 0;
    for (int type = 0; type < 2; ++type)
    {
        const std::string name = type ? "stress" : "instant";
        report[name]["passed"] = double(counts[type][0]);
        report[name]["failed_or_invalid"] = double(counts[type][1]);
        report[name]["not_run"] = double(counts[type][2]);
        std::cout << "CASE_STATUS type=" << name << " passed=" << counts[type][0]
                  << " failed_or_invalid=" << counts[type][1] << " not_run=" << counts[type][2] << std::endl;
    }
    IO::save(IO::join(m_batch, "case-status.json"), report);
}

void LockFreeQueueTestRunner::execute()
{
    typedef LockFreeQueueTestTool IO;
    bool failed = false;
    std::set<std::string> unavailable;
    for (Json::Value::UInt i = 0; i < m_plan.size(); ++i)
    {
        const Json::Value& planned = m_plan[i];
        // 每项独立落盘，中途退出时只复核已完成的记录和原始日志。
        const std::string relative = planned["label"].asString() + ".raw.log";
        const std::string receipt = IO::join(m_batch, planned["label"].asString() + ".done.json");
        IO::inside(receipt, m_batch);
        if (IO::exists(receipt))
        {
            const Json::Value completed = IO::load(receipt);
            if (completed["validated_exit"] != Json::Value(0) || completed["label"] != planned["label"] ||
                completed["command"] != planned["command"] || completed["meta"] != planned["meta"] ||
                completed["relative_log"] != relative)
            {
                throw std::runtime_error("Failed or changed evidence cannot be resumed");
            }
            const std::string log = IO::join(m_batch, relative);
            IO::inside(log, m_batch);
            if (IO::digest(IO::read(log)) != completed["sha256"].asString())
            {
                throw std::runtime_error("Completed log changed");
            }
            m_commands.append(completed);
            continue;
        }
        std::string kind = planned["meta"]["kind"].asString();
        bool preparation = kind == "build" || kind == "cli";
        if (m_tool->flag("build-only") && kind != "build")
        {
            continue;
        }
        if (m_tool->flag("prepare-only") && !preparation)
        {
            continue;
        }
        if (m_tool->flag("measure-only") && preparation)
        {
            throw std::runtime_error("Preparation incomplete; run --prepare-only first");
        }
        std::vector<std::string> args;
        for (Json::Value::UInt j = 0; j < planned["command"].size(); ++j)
        {
            args.push_back(planned["command"][j].asString());
        }
        // 构建或入口自检失败只阻断依赖该程序的任务，其他程序仍独立执行。
        if (unavailable.count(args.front()))
        {
            Json::Value skipped = planned;
            skipped["validated_exit"] = 1;
            skipped["not_run"] = "Program failed preparation";
            m_commands.append(skipped);
            IO::save(receipt, skipped);
            std::cout << "NOT_RUN " << planned["label"].asString() << " dependency=" << args.front() << std::endl;
            continue;
        }
        const std::string log = IO::join(m_batch, relative);
        IO::inside(log, m_batch);
        if (IO::exists(log))
        {
            throw std::runtime_error("Unrecorded log from an interrupted command is preserved: " + log +
                "; use a fresh --batch instead of overwriting incomplete evidence");
        }
        IO::directory(planned["cwd"].asString());
        uint64_t previous = 0;
        if (kind == "scheduling")
        {
            previous = IO::affinity();
            IO::affinity(cpuMask(planned["meta"]["mask"].asString()));
        }
#ifdef _WIN32
        if (kind == "performance")
        {
            const std::string profile = planned["meta"]["profile"].asString();
            if (!SetEnvironmentVariableA("LFQ_BENCH_PROFILE", profile.c_str()))
            {
                throw std::runtime_error("Cannot configure benchmark pool profile");
            }
        }
#endif
        Json::Value record;
        try
        {
            record = IO::process(args, planned["cwd"].asString(), log, planned["timeout_seconds"].asInt());
        }
        catch (...)
        {
            if (kind == "scheduling")
            {
                IO::affinity(previous);
            }
            throw;
        }
        if (kind == "scheduling")
        {
            IO::affinity(previous);
        }
        record["label"] = planned["label"];
        record["relative_log"] = relative;
        record["meta"] = planned["meta"];
        const std::string raw = record.isMember("not_run") ? "" : IO::read(log);
        record["validated_exit"] = 0;
        try
        {
            if (record.isMember("not_run"))
            {
                record["command"] = planned["command"];
                throw std::runtime_error(record["not_run"].asString());
            }
            record["sha256"] = IO::digest(raw);
            const Json::Value parsed = LockFreeQueueTestResults::parse(raw, planned["meta"], record["exit"].asInt());
            record["parsed_sha256"] = IO::digest(Json::FastWriter().write(parsed));
            if (kind == "build" && planned["meta"].isMember("binary"))
            {
                const char* artifacts[] = {"binary", "provider"};
                for (size_t index = 0; index < sizeof(artifacts) / sizeof(artifacts[0]); ++index)
                {
                    if (planned["meta"].isMember(artifacts[index]))
                    {
                        const std::string file = planned["meta"][artifacts[index]].asString();
                        m_hashes[file.substr(m_batch.size() + 1)] = IO::digest(IO::read(file));
                    }
                }
                IO::save(IO::join(m_batch, "frozen-hashes.json"), m_hashes);
            }
        }
        catch (const std::exception& error)
        {
            record["validated_exit"] = 1;
            record["validation_error"] = error.what();
            failed = true;
        }
        m_commands.append(record);
        IO::save(receipt, record);
        const bool rejected = record["validated_exit"].asInt() != 0;
        std::cout << (rejected ? "FAIL " : "PASS ") << planned["label"].asString() << " " << record["seconds"].asDouble() << "s" << std::endl;
        if (rejected)
        {
            if (kind == "build" && planned["meta"].isMember("binary"))
            {
                unavailable.insert(planned["meta"]["binary"].asString());
            }
            else if (kind == "cli")
            {
                unavailable.insert(args.front());
            }
            std::cerr << "Failure retained: " << log << " " << record["validation_error"].asString() << std::endl;
        }
    }
    IO::save(IO::join(m_batch, "commands.json"), m_commands);
    reportCases();
    if (failed)
    {
        throw std::runtime_error("One or more commands failed; see commands.json");
    }
}

int32_t LockFreeQueueTestRunner::run(const std::string& command)
{
    typedef LockFreeQueueTestTool IO;
    if (command == "summarize")
    {
        LockFreeQueueTestResults::summarize(m_batch);
        return 0;
    }
    if (command != "tests" && command != "performance" && command != "shared-ptr" && command != "scheduling")
    {
        throw std::runtime_error("Unknown host command: " + command);
    }
    bool resume = m_tool->flag("resume") || m_tool->flag("measure-only");
    if (int32_t(m_tool->flag("prepare-only")) + int32_t(m_tool->flag("build-only")) + int32_t(m_tool->flag("measure-only")) > 1)
    {
        throw std::runtime_error("Choose only one of --build-only, --prepare-only and --measure-only");
    }
    if (IO::exists(m_batch) && !resume)
    {
        throw std::runtime_error("Use a fresh --batch, or --resume for unchanged successful evidence");
    }
    IO::directory(m_batch);
    if (resume)
    {
        m_hashes = IO::load(IO::join(m_batch, "frozen-hashes.json"));
        LockFreeQueueTestResults::verifyFrozen(m_batch, m_hashes);
    }
    freeze(IO::join(m_batch, "host/LockFreeQueueTestTool.exe"), IO::read(IO::executable()));
    if (!m_tool->option("affinity").empty())
    {
        uint64_t mask = cpuMask(m_tool->option("affinity"));
        if ((mask & m_inheritedAffinity) != mask)
        {
            throw std::runtime_error("Unavailable CPU mask");
        }
        IO::affinity(mask);
    }
    try
    {
        if (command == "tests")
        {
            functional();
        }
        else if (command == "shared-ptr")
        {
            sharedPtr();
        }
        else if (command == "scheduling")
        {
            scheduling();
        }
        else
        {
            performance();
        }
        m_labels.clear();
        bool workloads = false;
        for (Json::Value::UInt i = 0; i < m_plan.size(); ++i)
        {
            workloads = workloads || (m_plan[i]["meta"]["kind"].asString() != "build" && m_plan[i]["meta"]["kind"].asString() != "cli");
        }
        if (!workloads)
        {
            throw std::runtime_error("Selected filters contain no executable workloads; check suite, calls and pool profiles");
        }
        std::string planFile = IO::join(m_batch, "plan.json");
        if (resume && IO::load(planFile) != m_plan)
        {
            throw std::runtime_error("Run configuration differs from frozen matrix");
        }
        IO::save(planFile, m_plan);
        IO::save(IO::join(m_batch, "frozen-hashes.json"), m_hashes);
        Json::Value environment;
        std::ostringstream affinityText;
        affinityText << "0x" << std::hex << IO::affinity();
        environment["command"] = command;
        environment["affinity"] = affinityText.str();
        environment["independent_exclusive_host"] = false;
        environment["scope"] = "Queue tests only; peer smoke is not four-library or system acceptance";
        environment["compiler"] = "VS2013; workload flags recorded in frozen build scripts";
        environment["format"] = 3;
        environment["planned_commands"] = static_cast<int32_t>(m_plan.size());
        environment["profiles_filter"] = m_tool->option("profiles", "all");
        environment["suite_filter"] = m_tool->option("suite", "all");
        const char* processor = std::getenv("PROCESSOR_IDENTIFIER");
        environment["cpu"] = processor ? processor : "not available";
        const char* cpuPlan = std::getenv("LOCK_FREE_QUEUE_TEST_CPU_PLAN");
        environment["benchmark_cpu_plan"] = cpuPlan ? cpuPlan : "";
        environment["host_pointer_bits"] = int32_t(sizeof(void*) * 8);
        std::time_t timestamp = std::time(nullptr);
        char utc[32] = {};
        std::tm* time = std::gmtime(&timestamp);
        if (time)
        {
            std::strftime(utc, sizeof(utc), "%Y-%m-%dT%H:%M:%SZ", time);
        }
        environment["utc"] = utc;
        std::string environmentFile = IO::join(m_batch, "environment.json");
        if (resume)
        {
            Json::Value previous = IO::load(environmentFile);
            if (previous["affinity"] != environment["affinity"] || previous["command"] != environment["command"] ||
                previous["benchmark_cpu_plan"] != environment["benchmark_cpu_plan"])
            {
                throw std::runtime_error("Execution affinity/CPU plan/command changed during resume");
            }
        }
        else
        {
            IO::save(environmentFile, environment);
        }
        if (m_tool->flag("plan"))
        {
            std::cout << "PLAN " << m_plan.size() << " commands; no compilation or measurements" << std::endl;
        }
        else
        {
            execute();
            if (m_tool->flag("build-only") || m_tool->flag("prepare-only"))
            {
                LockFreeQueueTestResults::verifyFrozen(m_batch, m_hashes);
                std::cout << "PREPARED; full workload remains pending" << std::endl;
            }
            else
            {
                // 汇总将重新读取并核验磁盘证据，避免同时保留两份计划和两份命令树。
                const Json::Value::UInt completed = m_commands.size();
                m_plan.clear();
                m_commands.clear();
                LockFreeQueueTestResults::summarize(m_batch, &m_hashes);
                std::cout << "COMPLETE " << completed << " commands; see raw logs and reports under " << m_batch << std::endl;
            }
        }
    }
    catch (...)
    {
        if (m_inheritedAffinity)
        {
            IO::affinity(m_inheritedAffinity);
        }
        throw;
    }
    if (m_inheritedAffinity)
    {
        IO::affinity(m_inheritedAffinity);
    }
    return 0;
}