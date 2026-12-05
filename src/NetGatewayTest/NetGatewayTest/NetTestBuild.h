#pragma once
#include <string>
#include <vector>

// 构建测试 Wasm，使用已准备 SDK 和独立夹具凭据；不发布或改写生产库。
class NetTestBuild
{
public:
    /** 用正式 CMake 入口和官方 Emscripten 构建单个测试模块
    @param [in] argc --build-tests 与 target、bits、sdk、headers、emscripten、cmake、make、
        generator、fixtures、openssl、repository、output 参数。可选 config=Debug/Release，默认 Release。输出目录必须全新
    @param [in] argv 原始参数，Windows 由 CSystem 读取 UTF8
    @return 0构建成功，1编译或证据失败，2参数或输入错误
    */
    static int run(int argc, char** argv);

private:
    /** 执行有期限的构建步骤并等待整个自有进程树退出
    @param [in] executable CMake 可执行文件绝对路径
    @param [in] arguments 独立命令行参数，不经过 shell
    @param [in] log 不存在的日志路径
    @return 正常零码退出且无遗留后代返回true
    */
    static bool compile(const std::string& executable, const std::vector<std::string>& arguments, const std::string& log);
};