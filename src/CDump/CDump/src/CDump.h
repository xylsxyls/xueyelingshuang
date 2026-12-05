#pragma once
#include "CDumpMacro.h"
#include <string>

/** 为宿主进程安装诊断处理器。由宿主统一注册，处理器所属模块须驻留至进程退出
*/
class CDumpAPI CDump
{
public:
    /** 同步安装本机异常或信号处理器，失败后可重试
    @param [in] dumpFileDir 已存在的输出目录，路径仅在调用期间借用。Windows 按系统 ANSI 代码页解码。
    Windows 和 glibc Linux 的空串选择可执行文件目录。Apple 和 Android 优先使用 TMPDIR，
    未设置时 Apple 尝试 /tmp，Android 尝试当前目录。手机应用宜显式传入可写的应用私有目录
    @return 首次成功安装返回 true。参数无效、后端不可用、安装失败、另一调用正在提交或已安装时返回 false。
    并发调用不等待其他安装者。true 仅确认安装，故障时先尝试写基本报告，再做可选转储
    */
    static bool declareDumpFile(const std::string& dumpFileDir = "");
};