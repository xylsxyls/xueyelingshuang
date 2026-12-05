#pragma once

#include "CSystem/CSystemAPI.h"
#ifndef _WIN32
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#ifndef _WIN32
/** 移除本测试进程释放的租约文件，核对用户、普通文件类型、独占锁及目录项身份
@param [in] path 由当前 PID 和测试角色生成的系统临时路径
@return 文件属于本用例且成功移除、关闭时返回 true
*/
static bool RemoveServerTestLeaseFile(const std::string& path);
#endif

/** 释放由测试角色及本进程 PID 隔离的租约，并清理其两个 POSIX 文件
@param [in] role 本用例专用的角色名
@param [in,out] state 使用当前 PID 的十进制字符串作为隔离后缀取得的租约
@return 租约及本轮系统临时文件都已回收时返回 true
*/
static bool ReleaseServerTestLease(const std::string& role, std::vector<uint64_t>& state);
#include "NetServerTestLeaseFiles.inl"