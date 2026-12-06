#pragma once
#include <QString>
#include <cstdint>

// 产品内持久设备标识；不是密码、会话nonce或硬件身份凭据
class LumaPlayerAccountDevice
{
public:
    /** 在产品专用INI中读取或首次生成16字节非零标识；同路径初始化串行
    @param [in] filePath 当前用户可写的产品专用绝对路径，不得与其他产品共用
    @param [out] device 仅完整读取/持久化成功后写入，失败保持原值
    @return 成功true；锁忙、非法旧值、随机源或设置读写失败为false，不降级为临时身份
    */
    static bool load(const QString& filePath, uint8_t (&device)[16]);
private:
    /** 静态工具不允许构造
    */
    LumaPlayerAccountDevice();
};