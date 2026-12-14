#pragma once
#include "Config.h"
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
QT_BEGIN_NAMESPACE
class QSettings;
class QUuid;
QT_END_NAMESPACE
#endif

/** 桌面宿主适配：设备标识及工具进程启动，不包含登录或权益规则
*/
class PdfReaderAccountPlatformHelper
{
public:
    /** 取出命令行中独立的 debug 开关，保留程序名及 -- 之后的文件名
    @param [in,out] arguments QApplication 返回的完整参数列表
    @return 是否显式请求输出文件日志
    */
    static bool takeDebugArgument(QStringList& arguments);
    /** 解析启动参数，在初始化账号之前应用独占网关或离线选项；返回待打开的PDF路径
    */
    static QString startup(const QStringList& arguments, bool& startAccount);
    /** 复制启动配置并取得本机持久设备标识；在QApplication之后调用
    */
    static PdfReaderCoreAccountConfig configuration();

#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
private:
    /** 在账号设置旁保存设备标识。多个进程首次启动时只采用成功发布的同一个标识。 */
    static QUuid linuxDeviceId(const QSettings& settings, const QString& key);
#endif
};