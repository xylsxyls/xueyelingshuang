#include "BatchPrinter.h"
#include "BatchPrinterAccountPanel.h"
#include "BatchPrinterButton.h"
#include "QtControls/WindowTitleBar.h"
#include "BatchPrinterAccountBridge.h"
#include "LogManager/LogManagerAPI.h"
#include <QVBoxLayout>
#include <QGridLayout>
#include <QLineEdit>
#include <QComboBox>
#include <QSpinBox>
#include <QCheckBox>
#include <QTableWidget>
#include <QHeaderView>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QLabel>
#include <QFileDialog>
#include <QMimeData>
#include <QUrl>
#include <QDropEvent>
#include <QCloseEvent>
#include <QTimer>
#include <QDateTime>
#include <QSet>
#include <QScrollBar>
#include <vector>

static QString FileStatusText(int status)
{
    static const QStringList labels = QStringList() << QStringLiteral("就绪") << QStringLiteral("等待打印")
        << QStringLiteral("正在打印") << QStringLiteral("已提交") << QStringLiteral("失败")
        << QStringLiteral("已停止") << QStringLiteral("提交结果待核对");
    return labels.value(status, QStringLiteral("未知状态"));
}

BatchPrinter::BatchPrinter(QWidget* parent, BatchPrinterAccountBridge* account) :
FramelessMainWindow(parent),
m_account(account),
m_accountDialogId(0),
m_core(nullptr),
m_request(0),
m_command(0),
m_busy(false),
m_closing(false),
m_shutdownDone(false),
m_rebuilding(false),
m_cancelPreview(false),
m_filesRevision(0),
m_previewFile(0)
{
    qRegisterMetaType<BatchPrinterUiEventPtr>("BatchPrinterUiEventPtr");
    connect(this, &BatchPrinter::coreEvent, this, &BatchPrinter::applyEvent, Qt::QueuedConnection);
    buildUi();
    BpcConfig config;
    BpcDefaultConfig(&config);
    const int result = BpcCreate(&config, &BatchPrinter::receive, this, &m_core);
    if (result != 0)
    {
        appendLog(QString::fromUtf8(BpcResultText(result)));
        setBusy(true);
        m_stop->setEnabled(false);
        return;
    }
    QTimer::singleShot(0, this, [this]() { submit(command(BpcRefreshPrinters)); });
}

BatchPrinter::~BatchPrinter()
{
    BatchPrinterAccountDialogs::close(m_accountDialogId);
    BpcDestroy(m_core);
    m_core = nullptr;
}

void BatchPrinter::buildUi()
{
    setWindowTitle(QStringLiteral("批量打印 1.1"));
    resize(1320, 860);
    setMinimumSize(1080, 680);
    setAcceptDrops(true);
    QString style = QStringLiteral("QWidget {font-family:'Microsoft YaHei';font-size:14px;} QMainWindow,QWidget#mainPanel {background:#f4f6f9;color:#283347;} QTableWidget {background:white;alternate-background-color:#f6f8fb;gridline-color:#e4e9f0;border:1px solid #d9e0e9;} QHeaderView::section {background:#eef2f7;border:0;border-bottom:1px solid #d9e0e9;padding:9px;font-weight:bold;} QLineEdit,QComboBox,QSpinBox {min-height:30px;background:white;border:1px solid #cbd4df;border-radius:4px;padding:0 7px;} QPushButton {min-height:30px;border:1px solid #cbd4df;border-radius:4px;background:white;padding:0 14px;} QPushButton:hover {background:#eaf2fe;} QPushButton:disabled {color:#919aa7;background:#eef1f5;} QPushButton#primary {color:white;background:#246de4;border-color:#246de4;} QPlainTextEdit {background:white;border:1px solid #d9e0e9;border-radius:4px;} QProgressBar {border:1px solid #dce3eb;background:#e9eef4;border-radius:4px;text-align:center;min-height:15px;} QProgressBar::chunk {background:#3177e7;}");
#if defined(Q_OS_MAC)
    style.replace(QStringLiteral("Microsoft YaHei"), QStringLiteral("PingFang SC"));
#endif
    setStyleSheet(style);
    WindowTitleBarConfig titleStyle;
    titleStyle.m_background = QColor("#ffffff");
    titleStyle.m_foreground = QColor("#283347");
    titleStyle.m_hover = QColor("#eaf2ff");
    WindowTitleBar* titleBar = new WindowTitleBar(this, titleStyle);
    if (m_account)
    {
        BatchPrinterButton* entry = new BatchPrinterButton(titleBar);
        entry->setObjectName(QStringLiteral("accountEntry"));
        auto updateEntry = [this, entry]()
        {
            const BatchPrinterCoreAccountSnapshot state = m_account->snapshot();
            const QString name = state.m_authenticated ? QString::fromUtf8(state.m_login) : QStringLiteral("登录 / 注册");
            entry->setText(entry->fontMetrics().elidedText(name, Qt::ElideRight, 145));
            entry->setAccessibleName(state.m_authenticated ? QStringLiteral("账号：%1").arg(name) : name);
            entry->setToolTip(entry->accessibleName());
        };
        updateEntry();
        QTimer* timer = new QTimer(entry);
        connect(timer, &QTimer::timeout, entry, updateEntry);
        timer->start(500);
        titleBar->addActionWidget(entry);
        connect(entry, &QPushButton::clicked, this, [this, titleBar]()
        {
            if (m_closing) return;
            m_accountDialogId = BatchPrinterAccountDialogs::open(*titleBar, *m_account);
            if (!m_accountDialogId) appendLog(QStringLiteral("无法打开账号窗口"));
        });
    }
    QWidget* panel = new QWidget(this);
    panel->setObjectName(QStringLiteral("mainPanel"));
    setCentralWidget(panel);
    QVBoxLayout* root = new QVBoxLayout(panel);
    root->setContentsMargins(24, 20, 24, 16);
    root->setSpacing(12);
    m_settings = new QWidget(panel);
    QGridLayout* grid = new QGridLayout(m_settings);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(12);
    m_directory = new QLineEdit(m_settings);
    m_directory->setObjectName(QStringLiteral("directoryEdit"));
    m_directory->setPlaceholderText(QStringLiteral("选择文件夹，或将不同目录的文件拖入下方列表"));
    QPushButton* choose = new BatchPrinterButton(m_settings);
    choose->setText(QStringLiteral("选择文件夹"));
    QPushButton* scanButton = new BatchPrinterButton(m_settings);
    scanButton->setText(QStringLiteral("扫描"));
    m_recursive = new QCheckBox(QStringLiteral("包含子文件夹"), m_settings);
    grid->addWidget(new QLabel(QStringLiteral("文件夹")), 0, 0);
    grid->addWidget(m_directory, 0, 1, 1, 5);
    grid->addWidget(choose, 0, 6);
    grid->addWidget(scanButton, 0, 7);
    grid->addWidget(m_recursive, 0, 8);
    m_printers = new QComboBox(m_settings);
    m_printers->setMinimumWidth(250);
    QPushButton* refresh = new BatchPrinterButton(m_settings);
    refresh->setText(QStringLiteral("刷新"));
    m_duplex = new QComboBox(m_settings);
    m_duplex->addItems(QStringList() << QStringLiteral("单面") << QStringLiteral("双面（长边）") << QStringLiteral("双面（短边）"));
    m_color = new QComboBox(m_settings);
    m_color->addItems(QStringList() << QStringLiteral("黑白") << QStringLiteral("彩色"));
    m_start = new BatchPrinterButton(m_settings);
    m_start->setText(QStringLiteral("开始批量打印"));
    m_start->setObjectName(QStringLiteral("primary"));
    static_cast<BatchPrinterButton*>(m_start)->setPrimary(true);
    grid->addWidget(new QLabel(QStringLiteral("打印机")), 1, 0);
    grid->addWidget(m_printers, 1, 1, 1, 2);
    grid->addWidget(refresh, 1, 3);
    grid->addWidget(new QLabel(QStringLiteral("双面")), 1, 4);
    grid->addWidget(m_duplex, 1, 5);
    grid->addWidget(new QLabel(QStringLiteral("颜色")), 1, 6);
    grid->addWidget(m_color, 1, 7);
    grid->addWidget(m_start, 1, 8);
    m_copies = new QSpinBox(m_settings);
    m_copies->setRange(1, 99);
    m_orientation = new QComboBox(m_settings);
    m_orientation->addItems(QStringList() << QStringLiteral("纵向") << QStringLiteral("横向"));
    m_sort = new QComboBox(m_settings);
    m_sort->addItems(QStringList() << QStringLiteral("文件名") << QStringLiteral("类型 + 文件名") << QStringLiteral("修改时间 + 文件名"));
    grid->addWidget(new QLabel(QStringLiteral("默认份数")), 2, 0);
    grid->addWidget(m_copies, 2, 1);
    grid->addWidget(new QLabel(QStringLiteral("默认方向")), 2, 2);
    grid->addWidget(m_orientation, 2, 3);
    grid->addWidget(new QLabel(QStringLiteral("排序")), 2, 4);
    grid->addWidget(m_sort, 2, 5, 1, 3);
    m_stop = new BatchPrinterButton(panel);
    m_stop->setText(QStringLiteral("停止本批"));
    m_stop->setEnabled(false);
    grid->addWidget(m_stop, 2, 8);
    m_interval = new QSpinBox(m_settings);
    m_interval->setRange(0, 120);
    m_interval->setValue(3);
    m_interval->setSuffix(QStringLiteral(" 秒"));
    QPushButton* apply = new BatchPrinterButton(m_settings);
    apply->setText(QStringLiteral("应用默认设置到所选行（未选行则全部）"));
    grid->addWidget(new QLabel(QStringLiteral("打印间隔")), 3, 0);
    grid->addWidget(m_interval, 3, 1);
    grid->addWidget(apply, 3, 2, 1, 4);
    root->addWidget(m_settings);
    QHBoxLayout* fileTitle = new QHBoxLayout;
    QLabel* title = new QLabel(QStringLiteral("打印文件"));
    title->setStyleSheet(QStringLiteral("font-size:17px;font-weight:bold;"));
    fileTitle->addWidget(title);
    fileTitle->addStretch();

    root->addLayout(fileTitle);
    QLabel* dropHint = new QLabel(QStringLiteral("  将文件拖到此处，追加到打印列表  ·  支持来自不同文件夹的文件，同路径同名自动去重"));
    dropHint->setStyleSheet(QStringLiteral("background:#eaf2ff;color:#4878b4;border:1px dashed #a7c4ed;padding:12px;border-radius:5px;"));
    root->addWidget(dropHint);
    m_files = new QTableWidget(0, 10, panel);
    m_files->setHorizontalHeaderLabels(QStringList() << QStringLiteral("打印") << QStringLiteral("预览") << QStringLiteral("文件名（双击打开修改）") << QStringLiteral("类型") << QStringLiteral("份数") << QStringLiteral("方向") << QStringLiteral("大小") << QStringLiteral("状态") << QStringLiteral("路径") << QStringLiteral("结果"));
    m_files->setColumnHidden(9, true);
    m_files->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_files->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_files->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_files->setAlternatingRowColors(true);
    m_files->verticalHeader()->hide();
    m_files->verticalHeader()->setDefaultSectionSize(42);
    m_files->horizontalHeader()->setStretchLastSection(false);
    const int widths[] = {52, 78, 260, 64, 68, 88, 82, 110, 230};
    for (int col = 0; col < 9; ++col) m_files->setColumnWidth(col, widths[col]);
    m_files->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_files->horizontalHeader()->setSectionResizeMode(8, QHeaderView::Stretch);
    m_files->setAcceptDrops(false);
    root->addWidget(m_files, 1);
    root->addWidget(new QLabel(QStringLiteral("运行日志")));
    m_log = new QPlainTextEdit(panel);
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(2000);
    m_log->setMaximumHeight(130);
    root->addWidget(m_log);
    QHBoxLayout* footer = new QHBoxLayout;
    m_progress = new QProgressBar(panel);
    m_progress->setRange(0, 100);
    m_progress->setValue(0);
    m_status = new QLabel(QStringLiteral("就绪"));
    footer->addWidget(m_progress, 1);
    footer->addWidget(m_status);
    root->addLayout(footer);
    connect(choose, &QPushButton::clicked, this, [this]()
    {
        const QString path = QFileDialog::getExistingDirectory(this, QStringLiteral("选择打印文件夹"), m_directory->text());
        if (!path.isEmpty()) { m_directory->setText(path); scan(); }
    });
    connect(scanButton, &QPushButton::clicked, this, &BatchPrinter::scan);
    connect(refresh, &QPushButton::clicked, this, [this]() { submit(command(BpcRefreshPrinters)); });
    connect(m_start, &QPushButton::clicked, this, [this]() { submit(command(BpcPrint)); });
    connect(m_stop, &QPushButton::clicked, this, [this]()
    {
        if (m_core && m_request)
        {
            if (m_command == BpcPreview)
            {
                cancelPreview();
            }
            else
            {
                BpcCancel(m_core, m_request);
            }
            m_stop->setEnabled(false);
            m_status->setText(QStringLiteral("正在停止并清理…"));
        }
    });
    connect(apply, &QPushButton::clicked, this, [this]()
    {
        std::vector<uint64_t> ids;
        const QModelIndexList rows = m_files->selectionModel()->selectedRows();
        for (int index = 0; index < rows.size(); ++index) ids.push_back(m_files->item(rows[index].row(), 0)->data(Qt::UserRole).toULongLong());
        BpcCommand value = command(BpcApplyOptions);
        value.fileIds = ids.empty() ? nullptr : ids.data();
        value.fileIdCount = static_cast<uint32_t>(ids.size());
        submit(value);
    });
    connect(m_sort, static_cast<void(QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this, [this](int) { if (!m_busy) submit(command(BpcSort)); });
    connect(m_files, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* item)
    {
        if (m_rebuilding || m_busy || item->column() != 0) return;
        const uint64_t id = item->data(Qt::UserRole).toULongLong();
        BpcCommand value = command(BpcSetChecked);
        value.fileIds = &id;
        value.fileIdCount = 1;
        value.flag = item->checkState() == Qt::Checked ? 1 : 0;
        submit(value);
    });
    connect(m_files, &QTableWidget::cellDoubleClicked, this, [this](int row, int col)
    {
        if (col != 2 || m_busy) return;
        BpcCommand value = command(BpcOpenForEditing);
        value.fileId = m_files->item(row, 0)->data(Qt::UserRole).toULongLong();
        submit(value);
    });
}

BpcCommand BatchPrinter::command(int type) const
{
    BpcCommand value;
    BpcDefaultCommand(&value);
    value.type = type;
    value.copies = static_cast<uint32_t>(m_copies->value());
    value.orientation = m_orientation->currentIndex();
    value.duplex = m_duplex->currentIndex();
    value.color = m_color->currentIndex();
    value.intervalMs = static_cast<uint32_t>(m_interval->value() * 1000);
    value.sortMode = m_sort->currentIndex();
    value.flag = m_recursive->isChecked() ? 1 : 0;
    return value;
}

bool BatchPrinter::submit(BpcCommand value)
{
    if (m_closing || m_core == nullptr || m_busy) return false;
    const QByteArray printer = m_printers->currentText().toUtf8();
    value.printer = printer.constData();
    uint64_t request = 0;
    const int result = BpcSubmit(m_core, &value, &request);
    if (result != 0)
    {
        appendLog(QString::fromUtf8(BpcResultText(result)));
        displayFiles(m_fileSnapshot);
        return false;
    }
    m_request = request;
    m_command = value.type;
    setBusy(true);
    return true;
}

void BatchPrinter::setBusy(bool busy)
{
    m_busy = busy;
    if (m_previewDialog)
    {
        m_previewDialog->setNavigationEnabled(!busy && !m_closing);
    }
    const QList<QWidget*> settings = m_settings->findChildren<QWidget*>();
    for (int index = 0; index < settings.size(); ++index) settings[index]->setEnabled(!busy && !m_closing);
    m_files->setEnabled(!busy && !m_closing);
    m_start->setEnabled(!busy && !m_closing && m_files->rowCount() > 0 && m_printers->count() > 0);
    m_stop->setText(!busy || m_command == BpcPrint ? QStringLiteral("停止本批") : QStringLiteral("取消操作"));
    m_stop->setEnabled(busy && !m_closing);
    m_progress->setRange(0, busy ? 0 : 100);
    m_progress->setValue(busy ? 0 : 100);
    m_status->setText(busy ? QStringLiteral("正在处理…") : QStringLiteral("共 %1 个文件").arg(m_files->rowCount()));
}

void BatchPrinter::receive(void* context, const BpcEvent* event)
{
    if (context == nullptr || event == nullptr) return;
    BatchPrinter* window = static_cast<BatchPrinter*>(context);
    try
    {
        const BatchPrinterUiEventPtr copy(new BatchPrinterUiEvent(*event));
        emit window->coreEvent(copy);
    }
    catch (...)
    {
        LOGERROR("BatchPrinter GUI event copy failed request=%llu", event->requestId);
    }
}

void BatchPrinter::applyEvent(const BatchPrinterUiEventPtr& event)
{
    if (event->type == BpcShutdownCompleted)
    {
        m_shutdownDone = true;
        if (m_previewDialog) m_previewDialog->finishAndClose();
        close();
        return;
    }
    if (event->requestId != m_request) return;
    if (event->type == BpcProgress)
    {
        if (event->command == BpcPreview)
        {
            if (!m_cancelPreview && !m_closing)
            {
                m_preview.detail = QStringLiteral("正在排版并生成第 %1 页…").arg(m_preview.pageIndex + 1);
                updatePreview();
            }
            return;
        }
        for (const BatchPrinterUiFile& file : event->files)
        {
            const int row = m_fileRows.value(file.value.id, -1);
            if (row < 0) continue;
            m_files->item(row, 7)->setText(FileStatusText(file.value.status));
            m_files->item(row, 7)->setToolTip(QString::fromUtf8(BpcResultText(file.value.result)));
        }
        m_progress->setRange(0, static_cast<int>(event->total));
        m_progress->setValue(static_cast<int>(event->completed));
        m_status->setText(QStringLiteral("%1 / %2").arg(event->completed).arg(event->total));
        if (event->revision == 0) appendLog(event->message);
        return;
    }
    if (event->revision != m_filesRevision || event->result != 0)
    {
        displayFiles(event->files);
        m_filesRevision = event->revision;
    }
    if (event->command == BpcRefreshPrinters && event->result == 0)
    {
        const QString previous = m_printers->currentText();
        m_printers->clear();
        m_printers->addItems(event->printers);
        int chosen = m_printers->findText(previous);
        if (chosen < 0) chosen = m_printers->findText(event->defaultPrinter);
        if (chosen >= 0) m_printers->setCurrentIndex(chosen);
    }
    m_request = 0;
    setBusy(false);
    if (event->command == BpcPreview)
    {
        m_preview.loading = false;
        m_preview.image = event->image;
        m_preview.pageCount = event->pageCount;
        m_preview.closeNow = m_cancelPreview || m_closing;
        m_preview.detail = event->result == 0 ? QStringLiteral("打印效果预览 · 关闭不会删除文件或改变打印勾选") : QString::fromUtf8(BpcResultText(event->result)) + QStringLiteral("  ") + event->message;
        if (event->result == 0 && !event->message.isEmpty() &&
            event->message != QString::fromUtf8(BpcResultText(0)))
        {
            m_preview.detail += QStringLiteral("\n") + event->message;
        }
        updatePreview();
        if (m_preview.closeNow) m_previewFile = 0;
    }
    if (!event->message.isEmpty()) appendLog(event->message);
    if (event->result != 0) appendLog(QString::fromUtf8(BpcResultText(event->result)));
    LOGINFO("BatchPrinter GUI applied request=%llu command=%d result=%d", event->requestId, event->command, event->result);
}

void BatchPrinter::displayFiles(const QVector<BatchPrinterUiFile>& files)
{
    bool sameRows = m_files->rowCount() == files.size();
    for (int row = 0; row < files.size() && sameRows; ++row)
    {
        sameRows = m_files->item(row, 0) != nullptr &&
            m_files->item(row, 0)->data(Qt::UserRole).toULongLong() == files[row].value.id;
    }
    QSet<quint64> selected;
    const QModelIndexList rows = m_files->selectionModel()->selectedRows();
    for (int index = 0; index < rows.size(); ++index) selected.insert(m_files->item(rows[index].row(), 0)->data(Qt::UserRole).toULongLong());
    const int scroll = m_files->verticalScrollBar()->value();
    m_rebuilding = true;
    m_files->setUpdatesEnabled(false);
    if (!sameRows)
    {
        m_fileRows.clear();
        m_files->clearContents();
        m_files->setRowCount(files.size());
    }
    for (int row = 0; row < files.size(); ++row)
    {
        const BatchPrinterUiFile& file = files[row];
        const uint64_t id = file.value.id;
        if (!sameRows)
        {
            m_fileRows.insert(id, row);
            QTableWidgetItem* checked = new QTableWidgetItem;
            checked->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
            checked->setCheckState(file.value.checked ? Qt::Checked : Qt::Unchecked);
            checked->setData(Qt::UserRole, QVariant::fromValue<qulonglong>(id));
            m_files->setItem(row, 0, checked);
            QPushButton* previewButton = new BatchPrinterButton(m_files);
            previewButton->setText(QStringLiteral("预览"));
            m_files->setCellWidget(row, 1, previewButton);
            connect(previewButton, &QPushButton::clicked, this, [this, id]() { preview(id, 0); });
            m_files->setItem(row, 2, new QTableWidgetItem(file.name));
            m_files->setItem(row, 3, new QTableWidgetItem(file.extension.toUpper()));
            QSpinBox* copies = new QSpinBox(m_files);
            copies->setRange(1, 99);
            copies->setKeyboardTracking(false);
            copies->setValue(static_cast<int>(file.value.copies));
            m_files->setCellWidget(row, 4, copies);
            QComboBox* orientation = new QComboBox(m_files);
            orientation->addItems(QStringList() << QStringLiteral("纵向") << QStringLiteral("横向"));
            orientation->setCurrentIndex(file.value.orientation);
            m_files->setCellWidget(row, 5, orientation);
            connect(copies, static_cast<void(QSpinBox::*)(int)>(&QSpinBox::valueChanged), this, [this, id, orientation](int number)
            {
                if (m_rebuilding || m_busy || m_closing)
                {
                    return;
                }
                BpcCommand value = command(BpcApplyOptions);
                value.copies = static_cast<uint32_t>(number);
                value.orientation = orientation->currentIndex();
                value.fileIds = &id;
                value.fileIdCount = 1;
                submit(value);
            });
            connect(orientation, static_cast<void(QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this, [this, id, copies](int direction)
            {
                if (m_rebuilding || m_busy || m_closing)
                {
                    return;
                }
                BpcCommand value = command(BpcApplyOptions);
                value.copies = static_cast<uint32_t>(copies->value());
                value.orientation = direction;
                value.fileIds = &id;
                value.fileIdCount = 1;
                submit(value);
            });
            m_files->setItem(row, 6, new QTableWidgetItem(QStringLiteral("%1 KB").arg(file.value.sizeBytes / 1024.0, 0, 'f', 1)));
            m_files->setItem(row, 7, new QTableWidgetItem(FileStatusText(file.value.status)));
            m_files->item(row, 7)->setToolTip(QString::fromUtf8(BpcResultText(file.value.result)));
            m_files->setItem(row, 8, new QTableWidgetItem(file.path));
            m_files->item(row, 8)->setToolTip(file.path);
            if (selected.contains(id))
            {
                m_files->selectionModel()->select(m_files->model()->index(row, 0), QItemSelectionModel::Select | QItemSelectionModel::Rows);
            }
        }
        else
        {
            m_files->item(row, 0)->setCheckState(file.value.checked ? Qt::Checked : Qt::Unchecked);
            m_files->item(row, 2)->setText(file.name);
            m_files->item(row, 3)->setText(file.extension.toUpper());
            QSpinBox* copies = static_cast<QSpinBox*>(m_files->cellWidget(row, 4));
            QComboBox* orientation = static_cast<QComboBox*>(m_files->cellWidget(row, 5));
            const bool copiesBlocked = copies->blockSignals(true);
            const bool orientationBlocked = orientation->blockSignals(true);
            copies->setValue(static_cast<int>(file.value.copies));
            orientation->setCurrentIndex(file.value.orientation);
            copies->blockSignals(copiesBlocked);
            orientation->blockSignals(orientationBlocked);
            m_files->item(row, 7)->setText(FileStatusText(file.value.status));
            m_files->item(row, 7)->setToolTip(QString::fromUtf8(BpcResultText(file.value.result)));
            m_files->item(row, 8)->setText(file.path);
            m_files->item(row, 8)->setToolTip(file.path);
        }
    }
    m_files->verticalScrollBar()->setValue(scroll);
    m_files->setUpdatesEnabled(true);
    m_rebuilding = false;
    m_fileSnapshot = files;
}

void BatchPrinter::scan()
{
    const QByteArray directory = m_directory->text().toUtf8();
    BpcCommand value = command(BpcScanDirectory);
    value.directory = directory.constData();
    submit(value);
}

void BatchPrinter::preview(quint64 fileId, uint pageIndex)
{
    const int row = m_fileRows.value(fileId, -1);
    if (m_busy || m_closing || row < 0) return;
    BpcCommand value = command(BpcPreview);
    value.fileId = fileId;
    value.pageIndex = pageIndex;
    if (!submit(value)) return;
    if (m_previewFile != fileId)
    {
        m_preview.pageCount = 0;
    }
    m_previewFile = fileId;
    m_cancelPreview = false;
    m_preview.loading = true;
    m_preview.closeNow = false;
    m_preview.pageIndex = pageIndex;
    m_preview.image = QImage();
    const BatchPrinterUiFile& file = m_fileSnapshot[row];
    m_preview.fileName = file.name;
    m_preview.settings = QStringLiteral("%1 · %2 · %3 份 · %4 · %5")
        .arg(m_printers->currentText().isEmpty() ? QStringLiteral("离线预览（A4）") : m_printers->currentText())
        .arg(file.value.orientation ? QStringLiteral("横向") : QStringLiteral("纵向")).arg(file.value.copies)
        .arg(m_duplex->currentText()).arg(m_color->currentText());
    m_preview.detail = QStringLiteral("正在读取预览纸张尺寸…");
    m_preview.cancel = [this]() { cancelPreview(); };
    m_preview.changePage = [this](uint page) { preview(m_previewFile, page); };
    updatePreview();
}

void BatchPrinter::cancelPreview()
{
    if (m_preview.loading && m_command == BpcPreview && m_request != 0)
    {
        m_cancelPreview = true;
        BpcCancel(m_core, m_request);
        m_preview.detail = QStringLiteral("正在取消并清理预览…");
        updatePreview();
    }
    else m_previewFile = 0;
}

void BatchPrinter::updatePreview()
{
    if (m_preview.closeNow)
    {
        if (m_previewDialog) m_previewDialog->finishAndClose();
        m_previewDialog = nullptr;
        return;
    }
    if (!m_previewDialog || !m_previewDialog->isVisible())
    {
        m_previewDialog = new BatchPrinterPreviewDialog(this);
        m_previewDialog->show();
    }
    m_previewDialog->updatePreview(m_preview);
    m_previewDialog->raise();
}

void BatchPrinter::appendLog(const QString& message)
{
    m_log->appendPlainText(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss  ")) + message);
}

void BatchPrinter::dragEnterEvent(QDragEnterEvent* event)
{
    if (!m_busy && !m_closing && event->mimeData()->hasUrls()) event->acceptProposedAction();
}

void BatchPrinter::dropEvent(QDropEvent* event)
{
    if (m_busy || m_closing) return;
    const QList<QUrl> urls = event->mimeData()->urls();
    QVector<QByteArray> storage;
    std::vector<const char*> paths;
    for (int index = 0; index < urls.size(); ++index)
    {
        if (urls[index].isLocalFile()) storage.append(urls[index].toLocalFile().toUtf8());
        else appendLog(QStringLiteral("忽略非本地文件地址"));
    }
    for (int index = 0; index < storage.size(); ++index) paths.push_back(storage[index].constData());
    if (paths.empty()) return;
    BpcCommand value = command(BpcImportFiles);
    value.paths = paths.data();
    value.pathCount = static_cast<uint32_t>(paths.size());
    if (submit(value)) event->acceptProposedAction();
}

void BatchPrinter::closeEvent(QCloseEvent* event)
{
    if (m_shutdownDone || m_core == nullptr)
    {
        BatchPrinterAccountDialogs::close(m_accountDialogId);
        event->accept();
        return;
    }
    event->ignore();
    if (m_closing) return;
    const bool wasBusy = m_busy;
    m_closing = true;
    setBusy(true);
    m_status->setText(QStringLiteral("正在停止任务并安全退出…"));
    const int result = BpcRequestShutdown(m_core);
    if (result != 0)
    {
        m_closing = false;
        setBusy(wasBusy);
        m_status->setText(QStringLiteral("退出请求失败，可重试关闭"));
        appendLog(QString::fromUtf8(BpcResultText(result)));
    }
}
