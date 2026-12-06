#include "LumaPlayerCaptureRegion.h"
#include "Config.h"
#include <QPainter>
#include <QMouseEvent>
#include <algorithm>

LumaPlayerCaptureRegion::LumaPlayerCaptureRegion(QWidget* parent) :
Widget(parent),
m_drag(0),
m_editable(false)
{
    setMinimumSize(g_config.m_capturePreviewMinimum);
    setMouseTracking(true);
}

void LumaPlayerCaptureRegion::setImage(const QImage& image, bool editable)
{
    m_image = image;
    m_selection = image.rect();
    m_editable = editable;
    m_drag = 0;
    update();
}

QRect LumaPlayerCaptureRegion::imageRect() const
{
    if (m_image.isNull() || size().isEmpty())
    {
        return QRect();
    }
    const QSize size = m_image.size().scaled(this->size(), Qt::KeepAspectRatio);
    return QRect(QPoint((width() - size.width()) / 2, (height() - size.height()) / 2), size);
}

QPoint LumaPlayerCaptureRegion::sourcePoint(const QPoint& point) const
{
    const QRect display = imageRect();
    if (display.isEmpty())
    {
        return QPoint();
    }
    return QPoint((std::max)(0, (std::min)(m_image.width() - 1,
        (point.x() - display.left()) * m_image.width() / display.width())),
        (std::max)(0, (std::min)(m_image.height() - 1,
        (point.y() - display.top()) * m_image.height() / display.height())));
}

QRect LumaPlayerCaptureRegion::selection() const
{
    QRect result = m_selection.normalized().intersected(m_image.rect());
    result.setWidth(result.width() & ~1);
    result.setHeight(result.height() & ~1);
    return result.width() >= 2 && result.height() >= 2 ? result : QRect();
}

void LumaPlayerCaptureRegion::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.fillRect(rect(), g_config.m_captureBackground);
    if (m_image.isNull())
    {
        return;
    }
    const QRect display = imageRect();
    painter.drawImage(display, m_image);
    const QRect region(display.x() + m_selection.x() * display.width() / m_image.width(),
        display.y() + m_selection.y() * display.height() / m_image.height(),
        m_selection.width() * display.width() / m_image.width(),
        m_selection.height() * display.height() / m_image.height());
    painter.setPen(QPen(g_config.m_themeColor, 2));
    painter.drawRect(region.adjusted(1, 1, -1, -1));
    if (m_editable)
    {
        painter.setBrush(g_config.m_themeColor);
        const QPoint points[] = {region.topLeft(), region.topRight(), region.bottomLeft(), region.bottomRight()};
        for (int index = 0; index < 4; ++index)
        {
            painter.drawRect(QRect(points[index] - QPoint(g_config.m_captureHandleSize / 2, g_config.m_captureHandleSize / 2),
                QSize(g_config.m_captureHandleSize, g_config.m_captureHandleSize)));
        }
    }
}

void LumaPlayerCaptureRegion::mousePressEvent(QMouseEvent* event)
{
    if (!m_editable || event->button() != Qt::LeftButton || !imageRect().contains(event->pos()))
    {
        return;
    }
    m_pressedPoint = sourcePoint(event->pos());
    m_pressedSelection = m_selection;
    const int tolerance = (std::max)(4, g_config.m_captureHandleTolerance * m_image.width() / (std::max)(1, imageRect().width()));
    const QPoint corners[] = {m_selection.topLeft(), m_selection.topRight(), m_selection.bottomLeft(), m_selection.bottomRight()};
    for (int index = 0; index < 4; ++index)
    {
        if ((corners[index] - m_pressedPoint).manhattanLength() <= tolerance)
        {
            m_anchor = corners[3 - index];
            m_drag = 2;
            return;
        }
    }
    if (m_selection.contains(m_pressedPoint))
    {
        m_drag = 1;
    }
    else
    {
        m_anchor = m_pressedPoint;
        m_selection = QRect(m_anchor, m_anchor);
        m_drag = 2;
    }
    update();
}

void LumaPlayerCaptureRegion::mouseMoveEvent(QMouseEvent* event)
{
    if (m_drag == 0 || !(event->buttons() & Qt::LeftButton))
    {
        return;
    }
    const QPoint point = sourcePoint(event->pos());
    if (m_drag == 1)
    {
        const QPoint delta = point - m_pressedPoint;
        m_selection = m_pressedSelection.translated(delta);
        m_selection.moveLeft((std::max)(0, (std::min)(m_image.width() - m_selection.width(), m_selection.left())));
        m_selection.moveTop((std::max)(0, (std::min)(m_image.height() - m_selection.height(), m_selection.top())));
    }
    else
    {
        m_selection = QRect(m_anchor, point).normalized().intersected(m_image.rect());
    }
    update();
}

void LumaPlayerCaptureRegion::mouseReleaseEvent(QMouseEvent*)
{
    m_drag = 0;
}