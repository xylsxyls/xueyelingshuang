#pragma once
#include "BatchPrinterUiEvent.h"
#include "BatchPrinterPreview.h"
#include "QtControls/FramelessMainWindow.h"
#include <QHash>
#include <QPointer>
class BatchPrinterAccountBridge;
class QLineEdit;
class QComboBox;
class QSpinBox;
class QCheckBox;
class QTableWidget;
class QTableWidgetItem;
class QPlainTextEdit;
class QProgressBar;
class QLabel;
class QPushButton;

/** 批量打印桌面视图；文件和打印业务通过Core接口执行 */
class BatchPrinter : public FramelessMainWindow
{
    Q_OBJECT
public:
    /** 建立窗口并异步连接Core
    @param [in] parent Qt父窗口，可空
    */
    explicit BatchPrinter(QWidget* parent = nullptr, BatchPrinterAccountBridge* account = nullptr);
    /** 在退出回调后释放Core */
    ~BatchPrinter();
    /** 将操作结果或启动诊断显示在主窗口日志区。 */
    void appendLog(const QString& message);
Q_SIGNALS:
    /** 将已复制的Core事件排队到GUI
    @param [in] event 自有展示数据
    */
    void coreEvent(const BatchPrinterUiEventPtr& event);
protected:
    /** 接受系统文件拖入
    @param [in] event 拖入事件
    */
    void dragEnterEvent(QDragEnterEvent* event);
    /** 提交文件路径；是否有效由Core判断
    @param [in] event 放下事件
    */
    void dropEvent(QDropEvent* event);
    /** 异步停止，清理完成前保持窗口存活
    @param [in] event 关闭事件
    */
    void closeEvent(QCloseEvent* event);
private:
    /** 复制回调数据，不直接操作控件
    @param [in] context 当前窗口，存活至Core退出
    @param [in] event 回调期间有效
    */
    static void receive(void* context, const BpcEvent* event);
    /** 创建已确认的产品界面 */
    void buildUi();
    /** 应用实际完成事件
    @param [in] event GUI自有数据
    */
    void applyEvent(const BatchPrinterUiEventPtr& event);
    /** 填充界面设置到命令
    @param [in] type 命令种类
    @return 不含短期字符串指针的命令
    */
    BpcCommand command(int type) const;
    /** 提交命令并锁定编辑，返回后输入可释放
    @param [in] value 完整参数
    @return 是否已接受
    */
    bool submit(BpcCommand value);
    /** 同序条目复用控件，结构改变时重建并保留按身份选择的行
    @param [in] files 文件快照
    */
    void displayFiles(const QVector<BatchPrinterUiFile>& files);
    /** 锁定或解锁交互
    @param [in] busy 操作正在执行
    */
    void setBusy(bool busy);
    /** 打开或翻动当前文件的预览
    @param [in] fileId Core文件身份
    @param [in] pageIndex 0基页号
    */
    void preview(quint64 fileId, uint pageIndex);
    /** 取消预览，只在Core结束后关闭 */
    void cancelPreview();
    /** 应用预览参数到托管窗口 */
    void updatePreview();
    /** 提交目录追加扫描 */
    void scan();
    BatchPrinterAccountBridge* m_account;
    quint64 m_accountDialogId;
    BpcHandle m_core;
    quint64 m_request;
    int m_command;
    bool m_busy;
    bool m_closing;
    bool m_shutdownDone;
    bool m_rebuilding;
    bool m_cancelPreview;
    // 已显示的清单版本，避免翻页和刷新打印机时重建全部行
    quint64 m_filesRevision;
    // 上一次 Core 快照，用于拒绝提交后恢复界面数值
    QVector<BatchPrinterUiFile> m_fileSnapshot;
    QHash<quint64, int> m_fileRows;
    quint64 m_previewFile;
    BatchPrinterPreviewParam m_preview;
    QPointer<BatchPrinterPreviewDialog> m_previewDialog;
    QWidget* m_settings;
    QLineEdit* m_directory;
    QCheckBox* m_recursive;
    QComboBox* m_printers;
    QComboBox* m_duplex;
    QComboBox* m_color;
    QSpinBox* m_copies;
    QComboBox* m_orientation;
    QComboBox* m_sort;
    QSpinBox* m_interval;
    QPushButton* m_start;
    QPushButton* m_stop;
    QTableWidget* m_files;
    QPlainTextEdit* m_log;
    QProgressBar* m_progress;
    QLabel* m_status;
};
