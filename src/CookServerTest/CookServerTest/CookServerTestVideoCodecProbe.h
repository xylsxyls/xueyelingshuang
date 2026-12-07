#pragma once
#include <string>

/** 独立媒体文件的实际解码与反复定位检查，不依赖服务端就绪状态 */
class CookServerTestVideoCodecProbe
{
public:
    /** 验证已经生成的播放文件
    @param [in] path UTF8文件路径，调用者负责提供隔离测试文件
    @return 全部检查通过返回0，格式或解码失败返回1
    */
    static int verify(const std::string& path);
};