#pragma once
#include <QString>
#define g_config Config::instance()

/** 应用路径和启动默认值，不承担文件和打印业务 */
class Config
{
public:
    /** 取得进程配置
    @return 唯一配置引用
    */
    static Config& instance();
    /** 在QApplication建立后初始化可写日志路径
    @return 目录是否可用
    */
    bool init();
    /** 日志目录
    @return 用户可写的绝对目录
    */
    QString logPath() const;
private:
    /** 设置安全默认值 */
    Config();
    QString m_logPath;
};