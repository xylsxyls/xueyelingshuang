#pragma once
#include <QtCore/QString>

/** Test主界面真实控件和异步批次收尾回归
*/
class SplitViewerHarnessTests
{
public:
    /** 点击主界面运行194，核对防重入、响应和关闭等待
    @param [in] directory 本项报告和截图目录
    @return 窗口、子进程及报告后置条件全部满足
    */
    static bool run(const QString& directory);
};
#ifdef Q_OS_WIN
#include <QDir>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <QProcess>
#include <memory>

/** 单次 Windows 隔离联测的进程、环境和输出目录。 */
class SplitViewerGatewayFixture
{
public:
    /** 运行账户、运输或人工试运行模式。返回 0 成功、1 失败、2 参数错误。 */
    static int run(const QStringList& arguments);

private:
    SplitViewerGatewayFixture(const QString& binary, const QString& output, const QString& mode);
    /** 核验隔离角色，启动回环服务端网关。 */
    void prepare();
    /** 执行指定 PID 或自动冷启动的运输回归。 */
    void transport();
    /** 通过独占数据库和真实服务核对产品 VIP 及接口耗时。 */
    void account();
    /** 打开试运行主窗口，结束时按值恢复文件关联。 */
    void trial();
    /** 通知本批服务退出并回收全部子进程，记录各自退出码。 */
    void finish();
    /** 创建带独占日志的子进程并保留所有权。 */
    QProcess& launch(const QString& name, const QString& exe, const QStringList& args);
    /** 等待指定进程自己的就绪日志，返回第一个捕获组。 */
    QString ready(const QString& name, const QString& pattern, int timeout = 20000);
    /** 运行限时短命令，成功时返回标准输出。 */
    QByteArray command(const QString& exe, const QStringList& args, int timeout = 10000) const;
    /** 启动本轮业务服务并等候端点就绪。 */
    void startService(const QString& name);
    /** 启动客户端网关宿主，记录测试程序需要的 PID。 */
    void startClient();
    /** 执行角色自检，拒绝使用非隔离的宿主。 */
    void verify(const QString& exe, const QString& role) const;
    /** 生成本次运行专用的进程退出通知路径。 */
    QString stopFile(const QString& name) const;
    /** 定位本机 MySQL 工具。 */
    QString mysqlProgram(const QString& name) const;
    /** 在本轮临时数据库内执行 SQL。 */
    QByteArray sql(const QString& statement) const;
    /** 采样本轮子进程的内存、句柄、线程及 CPU 用量。 */
    void sampleResources();
    /** 读取测试报告，文件尚未生成时返回空内容。 */
    static QByteArray read(const QString& file);
    /** 写入并刷新控制文件或报告。 */
    static void write(const QString& file, const QByteArray& bytes);
    /** 检查前置条件或测试结果，失败时交由入口统一收尾。 */
    static void require(bool condition, const QString& message);
    /** 检查子进程是否正常退出且退出码为 0。 */
    static bool succeeded(QProcess& process);

    QDir m_bin;
    QDir m_output;
    QDir m_hosts;
    QString m_mode;
    QString m_nodePort;
    QString m_nodePid;
    QString m_stack;
    QString m_account;
    QString m_mysqlPort;
    QString m_password;
    QProcessEnvironment m_env;
    QProcessEnvironment m_mysqlEnv;
    QMap<QString, std::shared_ptr<QProcess>> m_children;
    QStringList m_launchOrder;
    QJsonArray m_ownedProcesses; // 启动时记录 PID，进程退出后仍保留其标识。
    QJsonObject m_result;
    QElapsedTimer m_clock;
    bool m_coldStarted;
};
#endif
