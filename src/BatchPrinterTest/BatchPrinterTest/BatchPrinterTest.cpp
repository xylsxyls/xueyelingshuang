#include "BatchPrinterTest.h"
#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

namespace
{
class RunnerThread : public QThread
{
public:
    std::function<void()> work;

protected:
    void run()
    {
        work();
    }
};
}

BatchPrinterTest::BatchPrinterTest(QWidget* parent) :
QMainWindow(parent),
m_releaseDir(nullptr),
m_reportDir(nullptr),
m_selectedIds(nullptr),
m_output(nullptr),
m_progress(nullptr),
m_status(nullptr),
m_selected(nullptr),
m_instant(nullptr),
m_stress(nullptr),
m_all(nullptr),
m_thread(nullptr)
{
    setWindowTitle(QStringLiteral("批量打印核心与界面测试"));
    resize(900, 620);
    QWidget* center = new QWidget(this);
    QVBoxLayout* root = new QVBoxLayout(center);
    QFormLayout* paths = new QFormLayout;
    const QString application = QCoreApplication::applicationDirPath();
    m_releaseDir = new QLineEdit(application, center);
    m_reportDir = new QLineEdit(QDir(application).absoluteFilePath("../common/BatchPrinterTest"), center);
    m_selectedIds = new QLineEdit(QStringLiteral("1,3,8-12"), center);
    m_selectedIds->setPlaceholderText(QStringLiteral("例如 1,3,8-12"));
    paths->addRow(QStringLiteral("Release 运行目录"), m_releaseDir);
    paths->addRow(QStringLiteral("报告根目录"), m_reportDir);
    paths->addRow(QStringLiteral("指定测试 ID"), m_selectedIds);
    root->addLayout(paths);

    QHBoxLayout* buttons = new QHBoxLayout;
    m_selected = new QPushButton(QStringLiteral("指定测试"), center);
    m_instant = new QPushButton(QStringLiteral("瞬时测试"), center);
    m_stress = new QPushButton(QStringLiteral("压力测试"), center);
    m_all = new QPushButton(QStringLiteral("全量测试"), center);
    buttons->addWidget(m_selected);
    buttons->addWidget(m_instant);
    buttons->addWidget(m_stress);
    buttons->addWidget(m_all);
    root->addLayout(buttons);

    m_progress = new QProgressBar(center);
    root->addWidget(m_progress);
    m_status = new QLabel(QStringLiteral("未执行"), center);
    root->addWidget(m_status);
    m_output = new QPlainTextEdit(center);
    m_output->setReadOnly(true);
    root->addWidget(m_output, 1);
    setCentralWidget(center);

    connect(m_selected, SIGNAL(clicked()), this, SLOT(runSelected()));
    connect(m_instant, SIGNAL(clicked()), this, SLOT(runInstant()));
    connect(m_stress, SIGNAL(clicked()), this, SLOT(runStress()));
    connect(m_all, SIGNAL(clicked()), this, SLOT(runAll()));
    connect(this, SIGNAL(progressLine(QString,int)), this, SLOT(onProgress(QString,int)), Qt::QueuedConnection);
    connect(this, SIGNAL(finishedLine(QString,bool)), this, SLOT(onFinished(QString,bool)), Qt::QueuedConnection);
}

BatchPrinterTest::~BatchPrinterTest()
{
    if (m_thread != nullptr)
    {
        // 工作线程还会发信号到本窗口；先等待它停止，避免析构后访问this。
        m_thread->wait();
        delete m_thread;
        m_thread = nullptr;
    }
}

void BatchPrinterTest::start(const std::string& mode)
{
    if (m_thread != nullptr)
    {
        m_status->setText(QStringLiteral("测试正在运行"));
        return;
    }
    m_output->clear();
    m_progress->setValue(0);
    m_status->setText(QStringLiteral("运行中"));
    const std::string release = m_releaseDir->text().toUtf8().constData();
    const std::string report = m_reportDir->text().toUtf8().constData();
    const std::string selection = m_selectedIds->text().toUtf8().constData();
    RunnerThread* worker = new RunnerThread;
    worker->work = [this, mode, release, report, selection]()
    {
        BatchPrinterTestRunner runner;
        runner.setProgress([this](const TestProgress& progress)
        {
            const int percent = progress.total == 0 ? 0 :
                static_cast<int>(progress.completed * 100 / progress.total);
            emit progressLine(QString::fromUtf8(progress.line.c_str()), percent);
        });
        const TestSummary summary = runner.run(mode, release, report, selection);
        emit finishedLine(QString::fromUtf8(summary.message.c_str()),
            summary.failed == 0 && summary.passed > 0);
    };
    m_thread = worker;
    m_selected->setEnabled(false);
    m_instant->setEnabled(false);
    m_stress->setEnabled(false);
    m_all->setEnabled(false);
    worker->start();
}

void BatchPrinterTest::runSelected()
{
    start("selected");
}

void BatchPrinterTest::runInstant()
{
    start("instant");
}

void BatchPrinterTest::runStress()
{
    start("stress");
}

void BatchPrinterTest::runAll()
{
    start("all");
}

void BatchPrinterTest::onProgress(const QString& line, int value)
{
    m_progress->setValue(value);
    m_output->appendPlainText(line);
}

void BatchPrinterTest::onFinished(const QString& message, bool passed)
{
    if (m_thread != nullptr)
    {
        m_thread->wait();
        delete m_thread;
        m_thread = nullptr;
    }
    m_output->appendPlainText(message);
    m_status->setText(passed ? QStringLiteral("通过") : QStringLiteral("失败"));
    m_progress->setValue(100);
    m_selected->setEnabled(true);
    m_instant->setEnabled(true);
    m_stress->setEnabled(true);
    m_all->setEnabled(true);
}