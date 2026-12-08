#pragma once
#include <QDialog>
#include <QImage>
#include <functional>

class QLabel;
class QProgressBar;
class QScrollArea;
class QPushButton;
class QSpinBox;

/** 一次单文件预览的展示数据；不持有 Core 页面内存。 */
struct BatchPrinterPreviewParam
{
    BatchPrinterPreviewParam();
    QImage image;
    QString fileName;
    QString settings;
    QString detail;
    bool loading;
    bool closeNow;
    uint pageIndex;
    uint pageCount;
    std::function<void()> cancel;
    std::function<void(uint)> changePage;
};

/** 标准 Qt 非模态预览窗口；窗口关闭仅取消当前预览。 */
class BatchPrinterPreviewDialog : public QDialog
{
public:
    explicit BatchPrinterPreviewDialog(QWidget* parent = nullptr);
    void updatePreview(const BatchPrinterPreviewParam& param);
    void finishAndClose();
    /** 主窗口忙碌时禁止翻页，保持页码与当前图像一致
    @param [in] enabled 主窗口允许发起新的预览请求
    */
    void setNavigationEnabled(bool enabled);
    /** Esc 与窗口关闭使用同一取消流程，加载中等待 Core 清理完成 */
    void reject() override;
protected:
    void closeEvent(QCloseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
private:
    void refreshImage();
    BatchPrinterPreviewParam m_param;
    QLabel* m_image;
    QLabel* m_detail;
    QLabel* m_settings;
    QProgressBar* m_progress;
    QScrollArea* m_scroll;
    QSpinBox* m_page;
    QPushButton* m_close;
    double m_zoom;
    bool m_fit;
    bool m_forceClose;
    // 主窗口操作状态与预览本身的加载状态分别控制页码输入
    bool m_navigationEnabled;
};
