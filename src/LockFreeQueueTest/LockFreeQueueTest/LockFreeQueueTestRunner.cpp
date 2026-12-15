#include "LockFreeQueueTestRunner.h"
#include "LockFreeQueueTestEnvironment.h"
#include "LockFreeQueueTestResults.h"
#include "LockFreeQueueTestWhitebox.h"
#include <algorithm>
#include <cstdlib>
#include <chrono>
#include <ctime>
#include <iostream>
#include <sstream>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#endif

LockFreeQueueTestRunner::LockFreeQueueTestRunner(const LockFreeQueueTestTool& tool) :
m_tool(&tool), m_batch(tool.batch()), m_plan(Json::arrayValue), m_commands(Json::arrayValue),
m_receiptBudget(LockFreeQueueTestTool::kMaxFileBytes - 4), m_inheritedAffinity(LockFreeQueueTestTool::affinity())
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
    if (retired && *retired)
    {
        std::cerr << "SKIP retired id=24" << std::endl;
    }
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
    if (!m_hashes.isMember(relative) && (m_tool->flag("resume") || m_tool->flag("measure-only")))
    {
        throw std::runtime_error("Unexpected input during resume: " + file);
    }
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
    const bool benchmark = target == "bench" && version != "current";
    const bool usePlatform = benchmark || target == "tests" || target == "pool-current";
    if (usePlatform)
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
    // 自建库失败时禁止链接环境中的同名库。实建测试工程通过自己的属性表设置包含路径。
    if (usePlatform || target == "project-test")
    {
        meta["platform_archive"] = IO::join(benchmark ? buildDirectory(arch, "common") : folder,
            config == "Debug" ? "PlatformTestd.lib" : "PlatformTest.lib");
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
            if (meta["arch"].asString() == "Win32" && mask > UINT32_MAX)
            {
                throw std::runtime_error("Win32 scheduling requires a low 32-bit CPU mask. Use --arch x64 for higher CPUs.");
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
    // 不等工作负载全部执行完才检查 commands.json。按实际路径和元数据估算
    // 正常回执，另预留秒数精度、数组缩进、分隔符和首条记录的退役计数。
    Json::Value receipt = row;
    receipt.removeMember("timeout_seconds");
    receipt["exit"] = meta.get("expected_exit", 0);
    receipt["validated_exit"] = 0;
    receipt["seconds"] = 0.0;
    receipt["timeout"] = false;
    receipt["sha256"] = std::string(64, '0');
    receipt["parsed_sha256"] = std::string(64, '0');
    receipt["relative_log"] = label + ".raw.log";
    receipt["log"] = LockFreeQueueTestTool::join(m_batch, label + ".raw.log");
    receipt["launch_cwd"] = LockFreeQueueTestTool::parent(command.front());
    const std::string data = Json::StyledWriter().write(receipt);
    const size_t estimate = data.size() + 3 * std::count(data.begin(), data.end(), '\n') +
        (m_plan.empty() ? 96 : 32);
    if (estimate > m_receiptBudget)
    {
        throw std::runtime_error("Estimated receipts exceed 256 MiB. Split by configuration, modes or rounds.");
    }
    m_receiptBudget -= estimate;
    m_plan.append(row);
}

std::string LockFreeQueueTestRunner::projectInput(const std::string& path)
{
    const std::string content = LockFreeQueueTestTool::read(path);
    if (m_tool->flag("projects"))
    {
        m_projectInputs[path] = LockFreeQueueTestTool::digest(content);
    }
    return content;
}

void LockFreeQueueTestRunner::verifyProjects() const
{
    typedef LockFreeQueueTestTool IO;
    for (const auto& item : m_projectInputs)
    {
        if (IO::digest(IO::read(item.first)) != item.second)
        {
            throw std::runtime_error("Workspace changed during project build: " + item.first);
        }
    }
}

void LockFreeQueueTestRunner::functional()
{
    typedef LockFreeQueueTestTool IO;
    bool retired = false;
    const std::set<int32_t> selected = select(m_tool->option("cases", "all"), &retired);
    const int32_t repeat = m_tool->number("repeat", 3, 1, 1000);
    const int32_t seconds = m_tool->option("stress-seconds").empty() ? 0 : m_tool->number("stress-seconds", 0, 1, 86400);
    if (seconds && !selected.count(25) && !selected.count(36))
    {
        throw std::runtime_error("--stress-seconds requires case 25 or 36");
    }
    // 只冻结一份测试源。白盒和正式目标分别选择头文件，源文件目录不放生产头。
    for (const auto& file : IO::sources(m_tool->tests()))
    {
        freeze(input("core", IO::name(file)), IO::compiled(projectInput(file)));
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
    for (const auto& file : IO::sources(m_tool->source()))
    {
        freeze(input("library", IO::name(file)), projectInput(file));
    }
    if (m_tool->flag("projects"))
    {
        freeze(input("projects", "whitebox-patches.json"), projectInput(IO::join(m_tool->tests(), "whitebox-patches.json")));
        // 外部头目录不包含生产工程按相对路径读取的本地编译单元和宏文件。
        const std::string local = IO::join(m_tool->root(), "src/LockFreeQueue/LockFreeQueue/src");
        if (m_tool->source() != local)
        {
            for (const auto& file : IO::sources(local))
            {
                freeze(input("projects/library", IO::name(file)), projectInput(file));
            }
        }
        // 嵌套工具工程直接编译宿主依赖，连同源目录内使用的头文件一起核验。
        for (const char* relative : {"CSystem/CSystem/src", "JsonCpp/JsonCpp/src", "JsonCpp/JsonCpp/src/json"})
        {
            const std::string folder = std::string("src/") + relative;
            for (const auto& file : IO::sources(IO::join(m_tool->root(), folder)))
            {
                freeze(input("projects/" + folder, IO::name(file)), projectInput(file));
            }
        }
        // MSBuild 需要原工程目录解析相对路径。每次规划与续跑都核对直接工程及其子工程。
        const std::string library = IO::join(m_tool->root(), "src/LockFreeQueue/LockFreeQueue/vcxproj");
        for (const std::string& project : {IO::join(library, "LockFreeQueue.vcxproj"),
            IO::join(library, "LockFreeQueue_lib.vcxproj"), IO::join(m_tool->tests(), "LockFreeQueueTest.vcxproj"),
            IO::join(m_tool->tests(), "LockFreeQueueTestTool.vcxproj")})
        {
            freeze(input("projects", IO::name(project)), projectInput(project));
        }
    }
    if (hasCore)
    {
        std::map<std::string, std::string> files;
        const Json::Value manifest = LockFreeQueueTestWhitebox::prepare(*m_tool, input("library", ""), whitebox, &files);
        for (const auto& file : files)
        {
            freeze(IO::join(whitebox, file.first), file.second);
        }
        std::cout << "WHITEBOX " << manifest["files"].size() << " source files; stripping hooks reproduces production exactly" << std::endl;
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
            base.push_back("/I" + input("library", ""));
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
                    // 另计两次句柄对照各 8 秒、就绪和排空各 10 秒，以及进程启动和收尾。
                    // 业务观察时长仍只由传给子进程的 seconds 决定。
                    add(arch + "/" + config + "/steady-" + IO::integer(id), {IO::join(folder, "tests.exe"), IO::integer(id), IO::integer(seconds)}, folder, meta, seconds + 45);
                }
            }
            if (selected.count(9) || selected.count(23))
            {
                std::vector<std::string> peers = IO::sources(input("peers/Semaphore", ""));
                std::vector<std::vector<std::string>> commands;
                std::vector<std::string> link = {"link", "/nologo", "/OUT:integration.exe"};
                peers.insert(peers.begin(), input("core", "LockFreeQueueIntegration.cpp"));
                for (size_t i = 0; i < peers.size(); ++i)
                {
                    std::string file = IO::name(peers[i]);
                    if (file.size() < 4 || file.substr(file.size() - 4) != ".cpp")
                    {
                        continue;
                    }
                    std::vector<std::string> command = base;
                    command.insert(command.end(), {"/DSTATIC_LIB", "/DNOMINMAX", "/I" + input("peers", ""), "/c", peers[i]});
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
                command.insert(command.end(), {"/Fe" + target + ".exe", input("core", pools ? "LockFreeQueuePerformance.cpp" : "LockFreeQueueMeasurements.cpp"), "/link", "Psapi.lib"});
                build(arch, config, version, target, std::vector<std::vector<std::string>>(1, command));
                for (int32_t r = 1; r <= repeat; ++r)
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
                command.insert(command.end(), {"/Feshared.exe", input("core", "LockFreeQueueSharedPtrBenchmark.cpp"), "/link", "/LARGEADDRESSAWARE", "Psapi.lib"});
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
                        meta["round"] = r;
                        // 每轮交换两种接入方式的执行次序，保持各自的命令和标签稳定。
                        for (int32_t step = 0; step < 2; ++step)
                        {
                            const bool bound = (r + step) % 2 == 0;
                            meta["mode"] = bound ? "bound" : "plain";
                            add(arch + "/" + config + (bound ? "/case-46-bound-p" : "/case-46-p") +
                                IO::integer(producers[i]) + "-" + IO::integer(r),
                                {IO::join(folder, "shared.exe"), "46", IO::integer(producers[i]), "20000000",
                                bound ? "1" : "0", "0", "0"}, folder, meta, 300);
                        }
                    }
                }
            }
            if (m_tool->flag("consumers"))
            {
                for (int32_t staticLink = 0; staticLink < 2; ++staticLink)
                {
                    std::string target = staticLink ? "consumer-lib" : "consumer-dll", file = input("core", "LockFreeQueueConsumer.cpp");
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
            std::multimap<int32_t, Json::Value::UInt> ordered;
            for (Json::Value::UInt i = firstCommand; i < m_plan.size(); ++i)
            {
                const Json::Value& meta = m_plan[i]["meta"];
                const int32_t id = meta.isMember("ids") ? meta["ids"][0u].asInt() : 0;
                if (id)
                {
                    planned.insert(id);
                }
                ordered.emplace(id + (all && id && pressure(id) ? 100 : 0), i);
            }
            if (planned != selected)
            {
                throw std::runtime_error("Test plan does not cover the selected cases");
            }
            // 只排序索引。先移出本组全部命令，再按顺序放回，避免覆盖尚未读取的命令。
            std::vector<Json::Value> commands(ordered.size());
            size_t index = 0;
            for (const auto& item : ordered)
            {
                commands[index++].swap(m_plan[item.second]);
            }
            for (Json::Value::UInt i = firstCommand; i < m_plan.size(); ++i)
            {
                commands[i - firstCommand].swap(m_plan[i]);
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
    std::vector<std::string> waveVersions;
    if (std::find(selectedSuites.begin(), selectedSuites.end(), "40") != selectedSuites.end())
    {
        for (const auto& name : versions)
        {
            if (variants.at(name) <= 1)
            {
                waveVersions.push_back(name);
            }
            else
            {
                std::cerr << "NOT_RUN suite=40 call=" << name << " requires push or std_list_mutex" << std::endl;
            }
        }
        if (selectedSuites.size() == 1)
        {
            versions = waveVersions;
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
            meta["require_target"] = true;
            meta["configuration"] = "Release";
            meta["arch"] = platforms[a];
            meta["expected_variant"] = variants.at(versions[v]);
            meta["profile"] = "default";
            meta["expected_profile"] = 2;
            meta["expected_exit"] = 2;
            std::string folder = buildDirectory(platforms[a], versions[v]);
            add("cli/" + platforms[a] + "-" + versions[v], {IO::join(folder, "bench.exe"), "invalid"}, folder, meta);
        }
    }
    // One plan lists every timing/counter run; summary verifies this exact complete plan.
    std::set<std::string> missing(selectedSuites.begin(), selectedSuites.end());
    std::set<std::string> unusedProfiles(selectedProfiles.begin(), selectedProfiles.end());
    const std::vector<std::string> phases = {"main", "allocation"};
    for (size_t ph = 0; ph < phases.size(); ++ph)
    {
        std::string phase = phases[ph];
        const int32_t count = phase == "main" ? rounds : allocation;
        for (size_t a = 0; a < platforms.size(); ++a)
        {
            for (int32_t turn = 1; turn <= count; ++turn)
            {
                const char* suites[] = {"35", "extra", "38", "40"};
                for (size_t s = 0; s < 4; ++s)
                {
                    std::string suite = suites[s];
                    if (std::find(selectedSuites.begin(), selectedSuites.end(), suite) == selectedSuites.end())
                    {
                        continue;
                    }
                    // 先过滤再轮换，保证峰谷用例的有效入口同样轮流先跑。
                    std::vector<std::string> order = suite == "40" ? waveVersions : versions;
                    if (order.empty())
                    {
                        // 隐式全选允许跳过不适用的套件，点名指定的缺项由末尾统一报错。
                        continue;
                    }
                    std::rotate(order.begin(), order.begin() + (turn - 1) % order.size(), order.end());
                    bool scheduledRejection[2][2] = {};
                    bool scheduledProbes[2] = {};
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
                        bool scheduledCommon = false;
                        for (size_t v = 0; v < order.size(); ++v)
                        {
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
                            unusedProfiles.erase(profiles[p]);
                            meta["suite"] = suite;
                            if (suite != "extra")
                            {
                                meta["ids"].append(std::atoi(suite.c_str()));
                            }
                            meta["round"] = turn;
                            meta["counted"] = phase == "allocation";
                            meta["reference"] = order[v] == "std_list_mutex";
                            std::vector<std::string> args = {IO::join(folder, "bench.exe"), suite};
                            // 同轮各队列变体共享与调用方式无关的负载。加锁参照保留自己的完整测量。
                            if (suite == "extra" && !meta["reference"].asBool())
                            {
                                meta["include_common"] = !scheduledCommon;
                                // 四个变体只会调用两种非阻塞拒绝入口，按实际调用每轮各测一次。
                                const size_t bound = variants.at(order[v]) >= 3 ? 1 : 0;
                                // dynamic 和 default 都使用阈值 1 的两节点固定池，只保留一次真实观测。
                                bool& alreadyMeasured = scheduledRejection[p == 0 ? 0 : 1][bound];
                                meta["include_rejection"] = !alreadyMeasured;
                                args[1] = scheduledCommon ? (alreadyMeasured ? "extra-payload" : "extra-variant") :
                                    (alreadyMeasured ? "extra-common" : "extra");
                                alreadyMeasured = true;
                                scheduledCommon = true;
                            }
                            if (suite == "extra" && meta.get("include_common", true).asBool())
                            {
                                // 固定的池路径及析构探针无配置差异。队列、链表各保留一份。
                                bool& scheduled = scheduledProbes[meta["reference"].asBool() ? 1 : 0];
                                meta["include_probes"] = !scheduled && phase == "main";
                                meta["include_constructor"] = !scheduled;
                                if (scheduled || phase != "main")
                                {
                                    args.push_back(scheduled ? "--skip-independent" : "--skip-probes");
                                }
                                scheduled = true;
                            }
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
    if (!m_tool->option("profiles").empty())
    {
        for (const auto& profile : unusedProfiles)
        {
            std::cerr << "NOT_RUN profile=" << profile << " no compatible selected suite and call" << std::endl;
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
        command.insert(command.end(), {"/Febench.exe", input(version, "LockFreeQueueSharedPtrBenchmark.cpp"), "/link", "/LARGEADDRESSAWARE", "Psapi.lib"});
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
    // 全局亲和性可能比启动宿主时更窄，默认和显式调度组都不得越界。
    const uint64_t allowed = IO::affinity();
    for (const auto& value : masks)
    {
        const uint64_t mask = cpuMask(value);
        if ((mask & allowed) != mask)
        {
            throw std::runtime_error("Scheduling mask exceeds effective affinity");
        }
    }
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

void LockFreeQueueTestRunner::reportCases(const std::set<std::string>& reused, double seconds) const
{
    typedef LockFreeQueueTestTool IO;
    Json::Value cases(Json::arrayValue), diagnostics(Json::arrayValue);
    size_t counts[2][4] = {};
    size_t reusedCases = 0;
    double childSeconds = 0;
    std::map<int32_t, int> verdicts;
    std::set<int32_t> passedIds;
    std::set<std::string> passedDemos;
    for (Json::Value::UInt i = 0; i < m_commands.size(); ++i)
    {
        const Json::Value& record = m_commands[i];
        const Json::Value& meta = record["meta"];
        childSeconds += record.get("seconds", 0.0).asDouble();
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
        // 加锁参照和缩量运行仍保留样本及失败信息，不占正式队列用例的通过数。
        if (LockFreeQueueTestResults::diagnostic(meta))
        {
            Json::Value sample = meta;
            sample["label"] = record["label"];
            sample["result"] = skipped ? "NOT_RUN" : (valid ? "VALID_SAMPLE" : "FAIL");
            if (!valid)
            {
                sample["reason"] = skipped ? record["not_run"] : record["validation_error"];
            }
            diagnostics.append(sample);
            continue;
        }
        // 异常退出时以原始记录确定哪些核心用例实际开始，未开始的单列。
        const bool partial = !valid && !skipped &&
            (meta.isMember("steady_seconds") || meta.get("require_summary", false).asBool());
        const std::string raw = partial ? IO::plain(IO::read(IO::join(m_batch, record["relative_log"].asString()))) : "";
        for (Json::Value::UInt j = 0; j < meta["ids"].size(); ++j)
        {
            const int32_t id = meta["ids"][j].asInt();
            const bool stress = pressure(id);
            const std::string marker = " id=" + IO::integer(id) + " ";
            const bool missing = skipped || (partial && raw.find("BEGIN" + marker) == std::string::npos);
            const bool unverified = partial && !demoFailed && !missing && raw.find("PASS" + marker) != std::string::npos;
            const int state = record.isMember("cancelled") ? 3 : (missing ? 2 : (valid ? 0 : 1));
            ++counts[stress ? 1 : 0][state];
            if (state == 0)
            {
                passedIds.insert(id);
            }
            // 同一编号可能跨位宽、组合和轮次。任一失败优先，未跑齐不能算通过。
            int& verdict = verdicts[id];
            if (state == 1 || (state == 3 && verdict != 1) || (state == 2 && verdict == 0))
            {
                verdict = state;
            }
            Json::Value item;
            item["label"] = record["label"];
            item["case_id"] = id;
            const bool previous = reused.count(record["label"].asString()) != 0;
            item["reused"] = previous;
            if (previous)
            {
                ++reusedCases;
            }
            const LockFreeQueueTestCase& info = g_lockFreeQueueCases[id - 1];
            item["name"] = info.name;
            item["scenario"] = info.scenario;
            item["expected"] = info.expected;
            item["type"] = stress ? "stress" : "instant";
            item["result"] = state == 3 ? "CANCELLED" :
                missing ? "NOT_RUN" : (valid ? "PASS" : (unverified ? "INVALID_BATCH" : "FAIL"));
            if (!valid)
            {
                item["reason"] = state == 3 ? record["cancelled"] : skipped ? record["not_run"] : record["validation_error"];
                if (demoFailed && !skipped)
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
    if (cases.empty() && diagnostics.empty())
    {
        return;
    }
    const bool retired = m_plan[0u]["meta"].get("retired_skipped", 0).asInt() != 0;
    Json::Value report;
    report["cases"] = cases;
    report["diagnostics"] = diagnostics;
    const char* results[] = {"PASS", "FAIL", "NOT_RUN", "CANCELLED"};
    size_t totals[5] = {};
    for (std::map<int32_t, int>::const_iterator it = verdicts.begin(); it != verdicts.end(); ++it)
    {
        const bool partial = it->second == 2 && passedIds.count(it->first);
        report["by_id"][IO::integer(it->first)] = partial ? "PARTIAL" : results[it->second];
        ++totals[partial ? 4 : it->second];
    }
    report["distinct"]["count"] = double(verdicts.size());
    report["distinct"]["passed"] = double(totals[0]);
    report["distinct"]["failed_or_invalid"] = double(totals[1]);
    report["distinct"]["not_run"] = double(totals[2]);
    report["distinct"]["cancelled"] = double(totals[3]);
    report["distinct"]["partial"] = double(totals[4]);
    const std::string path = IO::join(m_batch, "case-status.json");
    report["batch"] = m_batch;
    report["report"] = path;
    report["invocation_seconds"] = seconds;
    report["batch_child_seconds"] = childSeconds;
    report["retired_skipped"] = retired ? 1 : 0;
    size_t executed = 0;
    for (int type = 0; type < 2; ++type)
    {
        const std::string name = type ? "stress" : "instant";
        const size_t attempts = counts[type][0] + counts[type][1] + counts[type][3];
        executed += attempts;
        report[name]["executed"] = double(attempts);
        report[name]["passed"] = double(counts[type][0]);
        report[name]["failed_or_invalid"] = double(counts[type][1]);
        report[name]["not_run"] = double(counts[type][2]);
        report[name]["cancelled"] = double(counts[type][3]);
        std::cout << "CASE_STATUS type=" << name << " unit=executions passed=" << counts[type][0]
                  << " failed_or_invalid=" << counts[type][1] << " not_run=" << counts[type][2] << " cancelled=" << counts[type][3] << std::endl;
    }
    report["executed"] = double(executed);
    report["reused"] = double(reusedCases);
    report["new_executions"] = double(executed - reusedCases);
    IO::save(path, report);
    std::cout << "CASE_TOTAL executed=" << executed << " reused=" << reusedCases
              << " retired_skipped=" << (retired ? 1 : 0) << " batch_child_seconds=" << childSeconds
              << " invocation_seconds=" << seconds << " report=" << path << std::endl;
}

bool LockFreeQueueTestRunner::execute()
{
    typedef LockFreeQueueTestTool IO;
    const auto begin = std::chrono::steady_clock::now();
    std::set<std::string> reused;
    bool failed = false, cancelled = false;
    const std::string cancelPath = IO::join(m_batch, "cancel.request");
    std::set<std::string> unavailable;
    // 先检查整个准备矩阵。不能先执行靠前的计时项，才发现后续工程还没准备好。
    std::map<Json::Value::UInt, Json::Value> prepared;
    if (m_tool->flag("measure-only"))
    {
        for (Json::Value::UInt i = 0; i < m_plan.size(); ++i)
        {
            const Json::Value& planned = m_plan[i];
            const std::string kind = planned["meta"]["kind"].asString();
            if (kind != "build" && kind != "cli")
            {
                continue;
            }
            const std::string receipt = IO::join(m_batch, planned["label"].asString() + ".done.json");
            IO::inside(receipt, m_batch);
            if (!IO::exists(receipt))
            {
                throw std::runtime_error("Preparation incomplete; run --prepare-only first");
            }
            prepared[i] = IO::load(receipt);
            LockFreeQueueTestResults::verifyReceipt(m_batch, prepared[i], planned, m_hashes);
        }
    }
    for (Json::Value::UInt i = 0; i < m_plan.size(); ++i)
    {
        const Json::Value& planned = m_plan[i];
        const std::string kind = planned["meta"]["kind"].asString();
        const bool preparation = kind == "build" || kind == "cli";
        if (m_tool->flag("build-only") && kind != "build")
        {
            continue;
        }
        if (m_tool->flag("prepare-only") && !preparation)
        {
            continue;
        }
        const auto ready = prepared.find(i);
        if (ready != prepared.end())
        {
            m_commands.append(ready->second);
            prepared.erase(ready);
            continue;
        }
        // 每项独立落盘，中途退出时只复核已完成的记录和原始日志。
        const std::string relative = planned["label"].asString() + ".raw.log";
        const std::string receipt = IO::join(m_batch, planned["label"].asString() + ".done.json");
        IO::inside(receipt, m_batch);
        if (IO::exists(receipt))
        {
            const Json::Value completed = IO::load(receipt);
            LockFreeQueueTestResults::verifyReceipt(m_batch, completed, planned, m_hashes);
            reused.insert(planned["label"].asString());
            m_commands.append(completed);
            continue;
        }
        if (cancelled || IO::exists(cancelPath))
        {
            cancelled = true;
            Json::Value skipped = planned;
            skipped["validated_exit"] = 3;
            skipped["not_run"] = "Cancelled before launch";
            m_commands.append(skipped);
            continue;
        }
        std::vector<std::string> args;
        for (Json::Value::UInt j = 0; j < planned["command"].size(); ++j)
        {
            args.push_back(planned["command"][j].asString());
        }
        // 构建或入口自检失败只阻断依赖该程序的任务，其他程序仍独立执行。
        const std::string dependency = planned["meta"].get("platform_archive", args.front()).asString();
        if (unavailable.count(dependency))
        {
            if (kind == "build")
            {
                unavailable.insert(planned["meta"]["binary"].asString());
            }
            Json::Value skipped = planned;
            skipped["validated_exit"] = 1;
            skipped["not_run"] = "Program failed preparation";
            m_commands.append(skipped);
            IO::save(receipt, skipped);
            std::cout << "NOT_RUN " << planned["label"].asString() << " dependency=" << dependency << std::endl;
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
        if (planned["meta"].isMember("steady_seconds"))
        {
            const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, cancelPath.c_str(), -1, nullptr, 0);
            std::vector<wchar_t> path(length);
            if (!length || !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, cancelPath.c_str(), -1, path.data(), length) ||
                !SetEnvironmentVariableW(L"LFQ_STRESS_CANCEL_PATH", path.data()))
            {
                throw std::runtime_error("Cannot set stress cancellation path");
            }
        }
        if (kind == "performance" || planned["meta"].get("benchmark_cli", false).asBool())
        {
            const std::string profile = planned["meta"]["profile"].asString();
            if (!SetEnvironmentVariableA("LFQ_BENCH_PROFILE", profile.c_str()))
            {
                throw std::runtime_error("Cannot configure benchmark pool profile");
            }
        }
#endif
        const bool realProject = kind == "build" && planned["label"].asString().find("/project-") != std::string::npos;
        if (realProject)
        {
            verifyProjects();
        }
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
            if (realProject)
            {
                verifyProjects();
            }
            record["sha256"] = IO::digest(raw);
            // 子进程已经锁存请求，排空期间删除请求文件不应把取消改判为成功。
            if (planned["meta"].isMember("steady_seconds") && !record["timeout"].asBool() &&
                record["exit"] == Json::Value(3))
            {
                LockFreeQueueTestResults::parse(raw, planned["meta"], 3, record["seconds"].asDouble());
                cancelled = true;
                record["validated_exit"] = 3;
                record["cancelled"] = "Stopped and drained";
                m_commands.append(record);
                IO::save(receipt, record);
                std::cout << "CANCELLED " << planned["label"].asString() << std::endl;
                continue;
            }
            const Json::Value parsed = LockFreeQueueTestResults::parse(raw, planned["meta"],
                record["exit"].asInt(), record["seconds"].asDouble());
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
    // 准备阶段可在已有运行结果后重放，不覆盖完整批次和逐项结论。
    const bool preparing = m_tool->flag("build-only") || m_tool->flag("prepare-only");
    const char* commandLog = preparing ? "preparation.json" : "commands.json";
    IO::save(IO::join(m_batch, commandLog), m_commands);
    if (!preparing)
    {
        reportCases(reused, std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count());
    }
    if (cancelled && !failed)
    {
        std::cout << "CANCELLED batch; see " << commandLog << std::endl;
        return false;
    }
    if (failed)
    {
        throw std::runtime_error(std::string("One or more commands failed; see ") + commandLog);
    }
    return true;
}

int32_t LockFreeQueueTestRunner::run(const std::string& command)
{
    typedef LockFreeQueueTestTool IO;
    if (command == "summarize")
    {
        LockFreeQueueTestResults::summarize(m_batch);
        return 0;
    }
    const bool resume = m_tool->flag("resume") || m_tool->flag("measure-only");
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
        // 计划也属于冻结输入，单独汇总时必须能识别计划和回执同时缺项。
        freeze(IO::join(m_batch, "plan.json"), Json::StyledWriter().write(m_plan));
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
            if (previous["cpu"] != environment["cpu"] || previous["affinity"] != environment["affinity"] || previous["command"] != environment["command"] ||
                previous["benchmark_cpu_plan"] != environment["benchmark_cpu_plan"])
            {
                throw std::runtime_error("Execution CPU/affinity/CPU plan/command changed during resume");
            }
        }
        else
        {
            freeze(environmentFile, Json::StyledWriter().write(environment));
            IO::save(IO::join(m_batch, "frozen-hashes.json"), m_hashes);
        }
        if (m_tool->flag("plan"))
        {
            std::cout << "PLAN " << m_plan.size() << " commands; no compilation or measurements" << std::endl;
        }
        else
        {
            if (!execute())
            {
                IO::affinity(m_inheritedAffinity);
                return 3;
            }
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