#pragma once

/** CDumpTest 功能测试。用与目标位宽、配置一致的 CDump 和 PlatformTest SDK 构建
1 注册（瞬时）。Windows 和 glibc Linux（含 ARM）先用内嵌 NUL、过长路径和文件充当目录，
预期均失败且允许重试。8 个线程同时注册（6 个有效、2 个无效），恰好一个有效线程成功，重复注册返回 false。Linux 独立查询两个信号的处置。
macOS、Android、iOS 使用应用可写的临时目录做并发注册，向本进程交付 SIGABRT、SIGBUS。预期原三参数和单参数处理器分别收到信号，SIGSEGV 仍按测试预设被忽略。恰有两份独立 .log，各自信号正确并包含非零 PC。Wasm 的默认和指定目录均应返回 false。
2 转储（压力类，单个子进程一次）。原生后端在新进程中注册独占临时目录，目录参数无尾分隔符。
Windows 在有本地 SEH 保护的子进程交付异常；预期过滤器成功返回、子进程正常退出、恰有一个 .dmp 和一个 .log。
Windows 用例 2、3 在注册后切换到独立的空目录，再尝试将转储目录改为当前目录。预期重复注册返回 false，新目录始终为空。
核对 MDMP 签名、版本、异常流的线程 ID 与异常码，并将日志中的首帧地址与转储中该线程的指令指针逐值比较。日志应记录相同异常码和写盘成功标志。
Linux 用例 2 在不同子进程禁用内核 core 文件，分别投递 SIGABRT 和 SIGSEGV。ARM64 另向自身投递原因为 SEGV_MTEAERR 的 SIGSEGV，模拟异步通知。预期各子进程按所投信号退出，各有一份日志，信号原因正确，均不含访存地址。核对信号、1～128 个连续编号的非零栈地址，以及首帧所属的可执行内存映射。在 20 秒内完成并清理临时目录。
3 工作线程（Windows 压力类，独立子进程一次）。在含空格及非 BMP 字符的工作目录中，让有效线程分别选择两个带尾分隔符的相对目录，然后切换到竞争失败者的目录。
工作线程交付受控异常。预期文件仍在注册时选定的位置，异常流记录真正的工作线程，文本与转储同名并记录同一异常。
4 报告优先（Windows 白盒）。在隔离的实现副本中让可选 dump 写入器先打开报告核对异常码，再返回失败。预期报告在调用 dump 前已经可读，失败标记正确且未留下残缺的 .dmp。
Apple、Android、Wasm 只登记 1。每次启动是一个新批次，可用 --cases 1、--instant、--stress 或 --all。
Windows 先运行 version_release.sh 32 或 64，再用同一 SDK 构建 CDumpTest.sln 的 Release Win32 或 x64，
执行 CDumpTest.exe --all。Debug 选择 version_debug.sh 和同位宽的 Debug 工程，运行 CDumpTestd.exe。
Linux、macOS 和移动端用内层 CMakeLists 配置对应 SDK_ROOT、BIT 和工具链，按 SDK 配置构建后运行 CTest。
Wasm 先用 version_release.sh wasm32 或 wasm64 准备 SDK，用 Emscripten 工具链配置内层 CMakeLists，
BIT 与 SDK 位宽一致，SDK_ROOT 指向该 SDK，CMAKE_CROSSCOMPILING_EMULATOR 指向支持该位宽的 Node，再构建并运行 CTest。
2026-12-05：Windows VS2013 的 Win32 Release 静态、x64 Release 静态、x64 Release DLL、x64 Debug 静态四种构建分别运行 --all，覆盖用例 1～4。各配置另用 100 个新进程重复用例 1、5 个新进程重复用例 3。
生产与测试翻译单元交叉编译：glibc Linux x86_64、ARM32、ARM64；macOS x86_64 和 arm64；iOS arm64 及 x86_64/arm64 模拟器；Android API 21 的 armeabi-v7a、arm64-v8a、x86 和 x86_64（NDK r27c 头文件和链接库，四个 ABI 均已链接 libCDump.so 和 CDumpTest）。Apple 编译使用 Zig 0.13 的 Darwin 头文件。目标文件编译不涵盖 Xcode 链接、签名安装、系统崩溃报告及 Android tombstone 的真机交付。本轮只在 Windows 执行测试，其他目标未在系统或模拟器中运行；Wasm 未复测。
2026-12-12：Linux x86、x86_64、ARM32 硬浮点和 AArch64 的 CDump.cpp 与 CDumpTest.cpp 均已在本机交叉编译为目标文件。VS2013 Win32、x64 预处理对比确认生产实现一致，测试仅有诊断行号变化。本轮未运行目标程序。
性能：本次不做性能测试。注册每进程一次，无需吞吐基准；单次注册延迟和故障转储耗时均缺少性能测试数据。
子进程的 20 秒是挂起保护；CTest 的整例耗时含启动、文件检查与清理，不能用作接口耗时。
*/
enum CDumpTestId
{
    // 检查参数、重试和重复注册
    kRegisterOnce = 1,
    // 检查独立进程生成的诊断文件
    kDumpFiles = 2,
    // 检查工作线程身份及相对目录的生命周期
    kWorkerDump = 3,
    // 可选转储失败时仍应保留已提交的异常报告
    kReportFirst = 4
};