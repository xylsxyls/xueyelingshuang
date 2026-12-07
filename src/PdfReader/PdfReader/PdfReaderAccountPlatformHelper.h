#pragma once
#include "Config.h"

/** 桌面宿主适配：设备标识及工具进程启动，不包含登录或权益规则
*/
class PdfReaderAccountPlatformHelper
{
public:
    /** 解析启动参数，在初始化账号之前应用独占网关或离线选项；返回待打开的PDF路径
    */
    static QString startup(const QStringList& arguments, bool& startAccount);
    /** 复制启动配置并取得本机持久设备标识；在QApplication之后调用
    */
    static PdfReaderCoreAccountConfig configuration();
};