#pragma once
#include <QString>
#include <QStringList>
#include <QUuid>
#define g_config Config::instance()

/** 应用路径和启动默认值，不承担文件和打印业务 */
class Config
{
public:
    /** 取得进程配置
    @return 唯一配置引用
    */
    static Config& instance();
    /** 启动参数中的独立 debug 开关，忽略大小写。 */
    static bool debugLoggingEnabled(const QStringList& arguments);
    /** 运行数据的绝对目录，由宿主程序位置确定。 */
    QString runtimeDirectory() const;
    /** 读取或原子创建目录里的设备标识。无法持久化时返回空 UUID。 */
    static QUuid loadDeviceId(const QString& directory);
private:
    /** 设置安全默认值 */
    Config();
};
