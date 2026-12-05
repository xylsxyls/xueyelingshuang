#include "NetTestBuild.h"
#include "NetTestProcess.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include <cstdio>
#include <map>
#include <set>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#endif

bool NetTestBuild::compile(const std::string& executable, const std::vector<std::string>& arguments, const std::string& log)
{
    NetTestProcess process;
    int32_t code = -1;
    const bool finished = process.start(executable, arguments, log) && process.wait(180000, code) == 1 && code == 0;
    return finished && process.waitTree(1000) == 1;
}

int NetTestBuild::run(int argc, char** argv)
{
    std::vector<std::string> raw;
    if (!CSystem::commandArguments(argc, argv, raw) || raw.empty() || raw[0] != "--build-tests")
    {
        return 2;
    }
    const std::set<std::string> keys = { "--target", "--bits", "--config", "--sdk", "--headers", "--emscripten",
        "--cmake", "--make", "--generator", "--fixtures", "--openssl", "--repository", "--output" };
    std::map<std::string, std::string> options;
    for (size_t index = 1; index < raw.size(); ++index)
    {
        const size_t split = raw[index].find('=');
        if (split == std::string::npos || split + 1 == raw[index].size())
        {
            return 2;
        }
        const std::string key = raw[index].substr(0, split), value = raw[index].substr(split + 1);
        if (!keys.count(key) || options.count(key))
        {
            return 2;
        }
        options[key] = key == "--target" || key == "--bits" || key == "--config" || key == "--generator" ?
            value : CSystem::canonicalPathUtf8(value, false, true);
        if (options[key].empty())
        {
            return 2;
        }
    }
    if (!options.count("--config"))
    {
        options["--config"] = "Release";
    }
    if ((options["--config"] != "Debug" && options["--config"] != "Release") || options.size() != keys.size() || (options["--target"] != "protocol" &&
        options["--target"] != "wasm-tests" && options["--target"] != "peer-api") ||
        (options["--bits"] != "32" && options["--bits"] != "64") ||
        (options["--generator"] != "Ninja" && options["--generator"] != "NMake Makefiles" &&
        options["--generator"] != "Unix Makefiles"))
    {
        return 2;
    }
    const std::string source = options["--repository"] + "/src/NetGatewayTest/NetGatewayTest";
    const std::string output = options["--output"];
    const std::string toolchain = options["--emscripten"] + "/cmake/Modules/Platform/Emscripten.cmake";
    for (const std::string& file : { options["--cmake"], options["--make"], options["--openssl"], toolchain,
        source + "/CMakeLists.txt", options["--headers"] + "/NetInterface/NetInterfaceAPI.h" })
    {
        if (!CSystem::fileExists(CStringManager::Utf8ToUnicode(file)))
        {
            return 2;
        }
    }
#ifdef _WIN32
    if (!CreateDirectoryW(CStringManager::Utf8ToUnicode(output).c_str(), nullptr))
    {
        return 2;
    }
#else
    if (mkdir(output.c_str(), 0700) != 0)
    {
        return 2;
    }
#endif
    // 与直接 CMake 构建共用源清单、独立根和 Memory64 转换规则，避免两套构建失配。
    const std::vector<std::string> configure = { "-S", source, "-B", output, "-G", options["--generator"],
        "-DCMAKE_BUILD_TYPE=" + options["--config"], "-DCMAKE_MAKE_PROGRAM=" + options["--make"], "-DCMAKE_TOOLCHAIN_FILE=" + toolchain,
        "-DBIT=wasm" + options["--bits"], "-DSDK_ROOT=" + options["--sdk"], "-DTEST_HEADERS=" + options["--headers"],
        "-DNET_GATEWAY_FIXTURE_DIR=" + options["--fixtures"], "-DNET_GATEWAY_TEST_OPENSSL=" + options["--openssl"] };
    if (!compile(options["--cmake"], configure, output + "/configure.log"))
    {
        return 1;
    }
    const std::string target = options["--target"] == "protocol" ? "NetProtocolTest" :
        options["--target"] == "peer-api" ? "NetPeerAPI" : "NetGatewayWasmTest";
    const std::vector<std::string> build = { "--build", output, "--target", target, "--parallel", "2" };
    if (!compile(options["--cmake"], build, output + "/build.log"))
    {
        return 1;
    }
    std::printf("TEST_BUILD_PASS %s bits=%s\n", target.c_str(), options["--bits"].c_str());
    return 0;
}