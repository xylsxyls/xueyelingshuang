#pragma once
#include <cstdio>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#else
#include <unistd.h>
#endif

/** 将独立测试进程的输出流切到只读管道端或没有读者的写端
@param [in] stream 已打开的标准输出或标准错误
@param [in] brokenPipe 为 true 使用无读者的写端，为 false 使用只读端
@return 刷新原流、创建管道和替换描述符成功时返回 true
*/
static bool RedirectServerTestOutput(FILE* stream, bool brokenPipe);
#include "NetServerTestOutput.inl"