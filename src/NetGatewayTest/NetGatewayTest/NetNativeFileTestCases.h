#pragma once

#include <string>
#include <stdint.h>

// 原生异步文件后端的真实文件、容量和失败清理用例，全部属于测试工程。
class NetNativeFileTestCases
{
public:
    /** 验证临时文件所有权、发布、错配源路径和停止清理，含三个提前退出路径的实际目录回收
    */
    static void temporary();

    /** 在独立子进程验证低内存、反复停止、关闭唤醒、结果容量、字节预算与失败出口回收
    */
    static void cleanup();

    /** 子进程执行文件故障注入，全部原有容量、分配失败和回收检查共用此实现
    @param [in] failureMode 0正常；1目录创建后返回，2句柄打开后返回，3异步打开完成后抛出
    @param [out] directoryObserved 可空，保存排他目录用于外层失败清理核验
    @param [out] failureInjected 可空；入口清为 false，仅到达指定失败出口时置为 true
    @return 所有独立断言符合预期时 true，否则 false
    */
    static bool cleanupAudit(uint32_t failureMode = 0, std::string* directoryObserved = nullptr,
        bool* failureInjected = nullptr);

    /** 在工作目录内排他创建本次原生文件测试的随机目录，不接管既有目录
    @return 成功时为独占目录的绝对 UTF8 路径，失败为空
    */
    static std::string createDirectory();

    /** 仅删除本次测试已清空的独占目录，不递归处理文件
    @param [in] path createDirectory 返回的本次自有目录
    @return 目录已删除时 true，失败时保留现场
    */
    static bool removeDirectory(const std::string& path);
};