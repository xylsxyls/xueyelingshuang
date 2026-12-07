#pragma once
#include <QString>
#include <string>

/** 产品设备文件的原子初始化；仅由后台入口调用，不改账户规则或共享其他产品device
*/
class SplitViewerDeviceHelper
{
public:
    /** 多进程原子首次创建并读取稳定设备ID，失败保留原文件及输出
    @param [in] fileName 产品专用绝对INI路径
    @param [out] device 成功回填32位小写十六进制标识
    @param [out] error 失败原因，无密码或令牌
    @return 成功读到或原子创建持久标识为true
    */
    static bool loadOrCreate(const QString& fileName, std::string& device, QString& error);
};