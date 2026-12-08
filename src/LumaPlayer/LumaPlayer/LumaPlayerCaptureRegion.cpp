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
LumaPlayerDesktopRegion::LumaPlayerDesktopRegion(QWidget* owner) :
Widget(owner),
m_edges(-1)
{
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setMouseTracking(true);
    setObjectName(QStringLiteral("desktopCaptureRegion"));
}

void LumaPlayerDesktopRegion::edit(const QRect& screen, const QSize& pixels)
{
    if (screen != m_screen || pixels != m_pixels)
    {
        m_screen = screen;
        m_pixels = pixels;
        setGeometry(screen);
        m_box = QRect(screen.width() / 4, screen.height() / 10,
            screen.width() / 2, screen.height() / 2);
    }
    updateMask();
    show();
    update();
}

QRect LumaPlayerDesktopRegion::selection() const
{
    return m_box;
}

QRect LumaPlayerDesktopRegion::badge() const
{
    return QRect(qBound(0, m_box.left() - 6, qMax(0, width() - 136)),
        m_box.top() >= 40 ? m_box.top() - 40 : m_box.top() + 8, 136, 30);
}

void LumaPlayerDesktopRegion::updateMask()
{
    QRegion shape(m_box.adjusted(-7, -7, 7, 7));
    shape += badge();
    const QRect panel = parentWidget()->window()->frameGeometry();
    shape -= panel.translated(-m_screen.topLeft());
    // 空的QRegion会清除窗口掩码；完全被面板遮住时使用屏幕外的占位。
    setMask(shape.isEmpty() ? QRegion(-2, -2, 1, 1) : shape);
}

int LumaPlayerDesktopRegion::edgesAt(const QPoint& position) const
{
    int edges = 0;
    if (qAbs(position.x() - m_box.left()) <= 7)
    {
        edges |= 1;
    }
    else if (qAbs(position.x() - m_box.right()) <= 7)
    {
        edges |= 2;
    }
    if (qAbs(position.y() - m_box.top()) <= 7)
    {
        edges |= 4;
    }
    else if (qAbs(position.y() - m_box.bottom()) <= 7)
    {
        edges |= 8;
    }
    return edges;
}

void LumaPlayerDesktopRegion::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setBrush(QColor(0, 0, 0, 1));
    painter.setPen(QPen(QColor(0, 220, 255), 3));
    painter.drawRect(m_box);
    painter.setPen(QPen(QColor(45, 79, 255), 2));
    painter.setBrush(Qt::white);
    const int xs[] = { m_box.left(), m_box.center().x(), m_box.right() };
    const int ys[] = { m_box.top(), m_box.center().y(), m_box.bottom() };
    for (int y = 0; y < 3; ++y)
    {
        for (int x = 0; x < 3; ++x)
        {
            if (x != 1 || y != 1)
            {
                painter.drawRect(QRect(xs[x] - 6, ys[y] - 6, 12, 12));
            }
        }
    }
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QColor(114, 119, 131));
    painter.setBrush(QColor(29, 33, 44, 238));
    painter.drawRoundedRect(badge(), 6, 6);
    QFont label(g_config.m_fontFamily);
    label.setPixelSize(19);
    painter.setFont(label);
    painter.setPen(Qt::white);
    const int px = static_cast<int>(qint64(m_box.width()) * m_pixels.width() / m_screen.width()) & ~1;
    const int py = static_cast<int>(qint64(m_box.height()) * m_pixels.height() / m_screen.height()) & ~1;
    painter.drawText(badge(), Qt::AlignCenter, QString::number(px) + QChar(0xd7) + QString::number(py));
}

void LumaPlayerDesktopRegion::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton)
    {
        m_edges = edgesAt(event->pos());
        m_origin = event->globalPos();
        m_original = m_box;
        event->accept();
    }
}

void LumaPlayerDesktopRegion::mouseMoveEvent(QMouseEvent* event)
{
    const int edges = m_edges < 0 ? edgesAt(event->pos()) : m_edges;
    const Qt::CursorShape shape = edges == 5 || edges == 10 ? Qt::SizeFDiagCursor :
        edges == 6 || edges == 9 ? Qt::SizeBDiagCursor : edges & 3 ? Qt::SizeHorCursor :
        edges & 12 ? Qt::SizeVerCursor : Qt::SizeAllCursor;
    setCursor(shape);
    if (m_edges < 0)
    {
        return;
    }
    const QPoint delta = event->globalPos() - m_origin;
    QRect next = m_original;
    if (edges == 0)
    {
        next.moveTo(qBound(0, next.x() + delta.x(), width() - next.width()),
            qBound(0, next.y() + delta.y(), height() - next.height()));
    }
    const int minWidth = qMin(32, m_original.width());
    const int minHeight = qMin(32, m_original.height());
    if (edges & 1)
    {
        next.setLeft(qBound(0, next.left() + delta.x(), next.right() - minWidth + 1));
    }
    if (edges & 2)
    {
        next.setRight(qBound(next.left() + minWidth - 1, next.right() + delta.x(), width() - 1));
    }
    if (edges & 4)
    {
        next.setTop(qBound(0, next.top() + delta.y(), next.bottom() - minHeight + 1));
    }
    if (edges & 8)
    {
        next.setBottom(qBound(next.top() + minHeight - 1, next.bottom() + delta.y(), height() - 1));
    }
    m_box = next;
    updateMask();
    update();
}

void LumaPlayerDesktopRegion::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton)
    {
        m_edges = -1;
        event->accept();
    }
}
