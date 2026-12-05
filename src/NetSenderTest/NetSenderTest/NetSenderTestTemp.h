#pragma once
#include <string>

/** 取得测试临时文件及私有租约目录的父目录，使用者须独占创建并回收
@return Windows 系统临时目录或 POSIX TMPDIR（默认 /tmp）的绝对路径，失败返回空串
*/
inline std::string SenderTestTempDirectory();

#include "NetSenderTestTemp.inl"