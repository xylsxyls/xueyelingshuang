#include "BatchPrinterButton.h"
#include <QPainter>
#include <QPaintEvent>
#include <QFontMetrics>
#include <QFont>

BatchPrinterButton::BatchPrinterButton(QWidget* parent) :
QPushButton(parent),
m_primary(false)
{
    setMinimumHeight(32);
    QFont typeface = font();
#if defined(Q_OS_MAC)
    typeface.setFamily(QStringLiteral("PingFang SC"));
#else
    typeface.setFamily(QStringLiteral("Microsoft YaHei"));
#endif
    typeface.setPointSize(10);
    setFont(typeface);
    setPrimary(false);
}

void BatchPrinterButton::setPrimary(bool primary)
{
    m_primary = primary;
    setStyleSheet(primary
        ? QStringLiteral("QPushButton {background-color:#246de4;color:#ffffff;border:1px solid #246de4;border-radius:4px;padding:2px 12px;} QPushButton:hover {background-color:#3580f3;} QPushButton:pressed {background-color:#1559c8;} QPushButton:disabled {background-color:#eef1f5;color:#929cab;border-color:#dce3eb;}")
        : QStringLiteral("QPushButton {background-color:#ffffff;color:#283347;border:1px solid #cbd4df;border-radius:4px;padding:2px 12px;} QPushButton:hover {background-color:#eaf2ff;border-color:#98b5da;} QPushButton:pressed {background-color:#dae8fc;border-color:#82a4d4;} QPushButton:disabled {background-color:#eef1f5;color:#929cab;border-color:#dce3eb;}"));
}

QSize BatchPrinterButton::sizeHint() const
{
    const QFontMetrics metrics(font());
#if QT_VERSION >= QT_VERSION_CHECK(5, 11, 0)
    const int textWidth = metrics.horizontalAdvance(text());
#else
#if QT_VERSION >= QT_VERSION_CHECK(5, 11, 0)
    const int textWidth = metrics.horizontalAdvance(text());
#else
    const int textWidth = metrics.width(text());
#endif
#endif
    return QSize(qMax(48, textWidth + 28), qMax(32, metrics.height() + 8));
}

QSize BatchPrinterButton::minimumSizeHint() const
{
    return sizeHint();
}

void BatchPrinterButton::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    QColor background;
    QColor border;
    QColor textColor;
    if (!isEnabled())
    {
        background = QColor("#eef1f5");
        border = QColor("#dce3eb");
        textColor = QColor("#929cab");
    }
    else if (isDown())
    {
        background = m_primary ? QColor("#1559c8") : QColor("#dae8fc");
        border = m_primary ? QColor("#1559c8") : QColor("#82a4d4");
        textColor = m_primary ? QColor("#ffffff") : QColor("#283347");
    }
    else if (underMouse())
    {
        background = m_primary ? QColor("#3580f3") : QColor("#eaf2ff");
        border = m_primary ? QColor("#3580f3") : QColor("#98b5da");
        textColor = m_primary ? QColor("#ffffff") : QColor("#283347");
    }
    else
    {
        background = m_primary ? QColor("#246de4") : QColor("#ffffff");
        border = m_primary ? QColor("#246de4") : QColor("#cbd4df");
        textColor = m_primary ? QColor("#ffffff") : QColor("#283347");
    }
    const QRectF rect = QRectF(0.5, 0.5, width() - 1.0, height() - 1.0);
    painter.setBrush(background);
    painter.setPen(QPen(border, 1.0));
    painter.drawRoundedRect(rect, 4.0, 4.0);
    painter.setPen(textColor);
    painter.setFont(font());
    painter.drawText(rect.adjusted(12.0, 2.0, -12.0, -2.0), Qt::AlignCenter, text());
}