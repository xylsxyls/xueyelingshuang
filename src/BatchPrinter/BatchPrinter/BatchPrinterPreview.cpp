#include "BatchPrinterPreview.h"
#include "BatchPrinterButton.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QScrollArea>
#include <QSpinBox>
#include <QCloseEvent>
#include <QResizeEvent>

BatchPrinterPreviewParam::BatchPrinterPreviewParam() :
loading(false), closeNow(false), pageIndex(0), pageCount(0)
{
}

BatchPrinterPreviewDialog::BatchPrinterPreviewDialog(QWidget* parent) :
QDialog(parent),
m_zoom(1.0),
m_fit(true),
m_forceClose(false),
m_navigationEnabled(true)
{
    setWindowTitle(QStringLiteral("打印预览"));
    setWindowFlags(Qt::Window | Qt::WindowTitleHint | Qt::WindowSystemMenuHint | Qt::WindowCloseButtonHint);
    setAttribute(Qt::WA_DeleteOnClose);
    resize(940, 820);
    setMinimumSize(540, 420);
    setStyleSheet(QStringLiteral("QWidget {font-size:14px;color:#283347;}"));
    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(18, 18, 18, 18);
    QHBoxLayout* toolbar = new QHBoxLayout;
    QPushButton* minus = new BatchPrinterButton(this);
    minus->setAutoDefault(false);
    minus->setText(QStringLiteral("缩小 −"));
    QPushButton* plus = new BatchPrinterButton(this);
    plus->setAutoDefault(false);
    plus->setText(QStringLiteral("放大 +"));
    QPushButton* fit = new BatchPrinterButton(this);
    fit->setAutoDefault(false);
    fit->setText(QStringLiteral("适合宽度"));
    m_page = new QSpinBox(this);
    m_page->setKeyboardTracking(false);
    m_page->setPrefix(QStringLiteral("第 "));
    toolbar->addWidget(minus);
    toolbar->addWidget(plus);
    toolbar->addWidget(fit);
    toolbar->addStretch();
    toolbar->addWidget(m_page);
    layout->addLayout(toolbar);
    m_settings = new QLabel(this);
    m_settings->setTextFormat(Qt::PlainText);
    m_settings->setWordWrap(true);
    layout->addWidget(m_settings);
    m_detail = new QLabel(this);
    m_detail->setTextFormat(Qt::PlainText);
    m_detail->setWordWrap(true);
    layout->addWidget(m_detail);
    m_progress = new QProgressBar(this);
    m_progress->setRange(0, 0);
    layout->addWidget(m_progress);
    m_scroll = new QScrollArea(this);
    m_scroll->setAlignment(Qt::AlignCenter);
    m_scroll->setStyleSheet(QStringLiteral("QScrollArea {background:#dfe3e8;border:1px solid #c9d1db;}"));
    m_image = new QLabel;
    m_image->setAlignment(Qt::AlignCenter);
    m_scroll->setWidget(m_image);
    layout->addWidget(m_scroll, 1);
    m_close = new BatchPrinterButton(this);
    m_close->setAutoDefault(false);
    m_close->setMinimumWidth(112);
    layout->addWidget(m_close, 0, Qt::AlignRight);
    connect(minus, &QPushButton::clicked, this, [this]() { m_fit = false; m_zoom = qMax(0.1, m_zoom / 1.25); refreshImage(); });
    connect(plus, &QPushButton::clicked, this, [this]() { m_fit = false; m_zoom = qMin(4.0, m_zoom * 1.25); refreshImage(); });
    connect(fit, &QPushButton::clicked, this, [this]() { m_fit = true; refreshImage(); });
    connect(m_close, &QPushButton::clicked, this, &BatchPrinterPreviewDialog::close);
    connect(m_page, static_cast<void(QSpinBox::*)(int)>(&QSpinBox::valueChanged), this, [this](int value)
    {
        if (m_navigationEnabled && !m_param.loading && m_param.changePage)
        {
            m_param.changePage(static_cast<uint>(value - 1));
        }
    });
}

void BatchPrinterPreviewDialog::updatePreview(const BatchPrinterPreviewParam& param)
{
    m_param = param;
    if (m_param.closeNow) { finishAndClose(); return; }
    setWindowTitle(m_param.fileName.isEmpty() ? QStringLiteral("打印预览") :
        QStringLiteral("打印预览 · %1").arg(m_param.fileName));
    m_settings->setText(m_param.settings);
    m_detail->setText(m_param.detail);
    m_progress->setVisible(m_param.loading);
    m_close->setText(m_param.loading ? QStringLiteral("取消预览") : QStringLiteral("关闭"));
    m_page->blockSignals(true);
    m_page->setRange(1, static_cast<int>(qMax(1u, m_param.pageCount)));
    m_page->setValue(static_cast<int>(m_param.pageIndex + 1));
    m_page->setSuffix(QStringLiteral(" / %1 页").arg(m_param.pageCount));
    m_page->setVisible(m_param.pageCount != 0);
    m_page->setEnabled(m_navigationEnabled && !m_param.loading && m_param.pageCount > 1);
    m_page->blockSignals(false);
    refreshImage();
}

void BatchPrinterPreviewDialog::finishAndClose()
{
    m_forceClose = true;
    close();
}

void BatchPrinterPreviewDialog::setNavigationEnabled(bool enabled)
{
    m_navigationEnabled = enabled;
    m_page->setEnabled(enabled && !m_param.loading && m_param.pageCount > 1);
    if (!enabled)
    {
        // 失去焦点可能提交尚未完成的输入；忙碌期间恢复已显示页面的页码。
        const bool blocked = m_page->blockSignals(true);
        m_page->setValue(static_cast<int>(m_param.pageIndex + 1));
        m_page->blockSignals(blocked);
    }
}

void BatchPrinterPreviewDialog::closeEvent(QCloseEvent* event)
{
    if (!m_forceClose && m_param.loading)
    {
        reject();
        event->ignore();
        return;
    }
    QDialog::closeEvent(event);
}

void BatchPrinterPreviewDialog::reject()
{
    if (!m_forceClose && m_param.cancel)
    {
        m_param.cancel();
    }
    if (!m_forceClose && m_param.loading)
    {
        return;
    }
    QDialog::reject();
}

void BatchPrinterPreviewDialog::refreshImage()
{
    if (m_param.image.isNull())
    {
        m_image->clear();
        m_image->resize(1, 1);
        return;
    }
    if (m_fit) m_zoom = qMax(0.1, (m_scroll->viewport()->width() - 28.0) / m_param.image.width());
    const QSize size(qMax(1, int(m_param.image.width() * m_zoom)),
        qMax(1, int(m_param.image.height() * m_zoom)));
    m_image->setPixmap(QPixmap::fromImage(m_param.image).scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    m_image->resize(size);
}

void BatchPrinterPreviewDialog::resizeEvent(QResizeEvent* event)
{
    QDialog::resizeEvent(event);
    refreshImage();
}
