#include "PdfReaderWindowFrameHelper.h"
#include "Config.h"
#include <QApplication>
#include <QMouseEvent>
#include <QCursor>

PdfReaderWindowFrameHelper::PdfReaderWindowFrameHelper(QWidget* window) : QObject(window), m_window(window), m_edges(0)
{
    qApp->installEventFilter(this);
    window->setMouseTracking(true);
}

Qt::Edges PdfReaderWindowFrameHelper::edges(const QPoint& global) const
{
    if (m_window.isNull() || m_window->isMaximized() || m_window->isFullScreen())
    {
        return Qt::Edges();
    }
    const QPoint point = m_window->mapFromGlobal(global);
    Qt::Edges value;
    if (!m_window->rect().contains(point))
    {
        return value;
    }
    if (point.x() < g_config.m_mainFrameWidth)
    {
        value |= Qt::LeftEdge;
    }
    if (point.x() >= m_window->width() - g_config.m_mainFrameWidth)
    {
        value |= Qt::RightEdge;
    }
    if (point.y() < g_config.m_mainFrameWidth)
    {
        value |= Qt::TopEdge;
    }
    if (point.y() >= m_window->height() - g_config.m_mainFrameWidth)
    {
        value |= Qt::BottomEdge;
    }
    return value;
}

void PdfReaderWindowFrameHelper::cursor(Qt::Edges value)
{
    if ((value.testFlag(Qt::LeftEdge) && value.testFlag(Qt::TopEdge)) ||
        (value.testFlag(Qt::RightEdge) && value.testFlag(Qt::BottomEdge)))
    {
        m_window->setCursor(Qt::SizeFDiagCursor);
    }
    else if ((value.testFlag(Qt::RightEdge) && value.testFlag(Qt::TopEdge)) ||
             (value.testFlag(Qt::LeftEdge) && value.testFlag(Qt::BottomEdge)))
    {
        m_window->setCursor(Qt::SizeBDiagCursor);
    }
    else if (value.testFlag(Qt::LeftEdge) || value.testFlag(Qt::RightEdge))
    {
        m_window->setCursor(Qt::SizeHorCursor);
    }
    else if (value)
    {
        m_window->setCursor(Qt::SizeVerCursor);
    }
    else
    {
        m_window->unsetCursor();
    }
}

bool PdfReaderWindowFrameHelper::eventFilter(QObject* watched, QEvent* event)
{
    if (m_window.isNull())
    {
        return false;
    }
    const QEvent::Type type = event->type();
    if (type != QEvent::MouseButtonPress && type != QEvent::MouseMove && type != QEvent::MouseButtonRelease &&
        type != QEvent::WindowDeactivate && type != QEvent::Hide && type != QEvent::WindowStateChange &&
        type != QEvent::UngrabMouse)
    {
        return false;
    }
    QWidget* widget = qobject_cast<QWidget*>(watched);
    if (!widget || widget->window() != m_window.data())
    {
        return false;
    }
    if (event->type() == QEvent::MouseButtonPress)
    {
        QMouseEvent* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() == Qt::LeftButton && (m_edges = edges(mouse->globalPos())))
        {
            m_pressed = mouse->globalPos();
            m_original = m_window->geometry();
            m_window->grabMouse();
            return true;
        }
    }
    else if (event->type() == QEvent::MouseMove)
    {
        QMouseEvent* mouse = static_cast<QMouseEvent*>(event);
        if (m_edges && !(mouse->buttons() & Qt::LeftButton))
        {
            m_edges = Qt::Edges();
            if (QWidget::mouseGrabber() == m_window.data())
            {
                m_window->releaseMouse();
            }
            m_window->unsetCursor();
        }
        if (m_edges)
        {
            const QPoint delta = mouse->globalPos() - m_pressed;
            QRect geometry = m_original;
            if (m_edges.testFlag(Qt::LeftEdge))
            {
                geometry.setLeft(
                    qMin(m_original.left() + delta.x(), m_original.right() - m_window->minimumWidth() + 1));
            }
            if (m_edges.testFlag(Qt::RightEdge))
            {
                geometry.setRight(
                    qMax(m_original.right() + delta.x(), m_original.left() + m_window->minimumWidth() - 1));
            }
            if (m_edges.testFlag(Qt::TopEdge))
            {
                geometry.setTop(
                    qMin(m_original.top() + delta.y(), m_original.bottom() - m_window->minimumHeight() + 1));
            }
            if (m_edges.testFlag(Qt::BottomEdge))
            {
                geometry.setBottom(
                    qMax(m_original.bottom() + delta.y(), m_original.top() + m_window->minimumHeight() - 1));
            }
            m_window->setGeometry(geometry);
            return true;
        }
        cursor(edges(mouse->globalPos()));
    }
    else if (event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::WindowDeactivate ||
             event->type() == QEvent::Hide || event->type() == QEvent::WindowStateChange ||
             event->type() == QEvent::UngrabMouse)
    {
        if (m_edges)
        {
            m_edges = Qt::Edges();
            if (QWidget::mouseGrabber() == m_window.data())
            {
                m_window->releaseMouse();
            }
            m_window->unsetCursor();
        }
    }
    return false;
}