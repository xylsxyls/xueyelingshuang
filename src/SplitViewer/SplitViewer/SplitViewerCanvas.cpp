#include "SplitViewerCanvas.h"
#include "Config.h"
#include "SplitViewer.h"
#include <QtCore/QMimeData>
#include <QtGui/QContextMenuEvent>
#include <QtGui/QDragEnterEvent>
#include <QtGui/QDropEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QPainter>
#include <QtGui/QPaintEvent>
#include <QtGui/QWheelEvent>

SplitViewerCanvas::SplitViewerCanvas(SplitViewer* owner, QWidget* parent) :
Widget(parent),
m_owner(owner)
{
    setAcceptDrops(true);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(g_config.m_canvasMinimumSize);
    setAutoFillBackground(false);
}

void SplitViewerCanvas::paintEvent(QPaintEvent* event)
{
    QPainter painter(this);
    painter.setClipRegion(event->region());
    if (m_owner)
    {
        m_owner->paintCanvas(painter, size());
    }
}

void SplitViewerCanvas::mousePressEvent(QMouseEvent* event)
{
    setFocus(Qt::MouseFocusReason);
    if (m_owner)
    {
        m_owner->canvasMousePress(event->pos(), event->button(), event->modifiers());
    }
}

void SplitViewerCanvas::mouseMoveEvent(QMouseEvent* event)
{
    if (m_owner)
    {
        m_owner->canvasMouseMove(event->pos(), event->buttons(), event->modifiers());
    }
}

void SplitViewerCanvas::leaveEvent(QEvent* event)
{
    Widget::leaveEvent(event);
    if (m_owner)
    {
        m_owner->canvasMouseMove(QPoint(-1, -1), Qt::NoButton, Qt::NoModifier);
    }
}

void SplitViewerCanvas::mouseReleaseEvent(QMouseEvent* event)
{
    if (m_owner)
    {
        m_owner->canvasMouseRelease(event->pos(), event->button(), event->modifiers());
    }
}

void SplitViewerCanvas::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (m_owner && event->button() == Qt::LeftButton)
    {
        m_owner->canvasDoubleClick(event->pos());
    }
    event->accept();
}

void SplitViewerCanvas::wheelEvent(QWheelEvent* event)
{
    if (m_owner)
    {
        m_owner->canvasWheel(event->pos(), event->angleDelta().y(), event->modifiers());
    }
    event->accept();
}

void SplitViewerCanvas::contextMenuEvent(QContextMenuEvent* event)
{
    if (m_owner)
    {
        m_owner->canvasContextMenu(event->pos(), event->globalPos());
    }
    event->accept();
}

void SplitViewerCanvas::dragEnterEvent(QDragEnterEvent* event)
{
    if (event->mimeData()->hasUrls())
    {
        event->acceptProposedAction();
    }
}

void SplitViewerCanvas::dropEvent(QDropEvent* event)
{
    if (m_owner && event->mimeData()->hasUrls() && !event->mimeData()->urls().isEmpty())
    {
        m_owner->canvasFileDroppedAt(event->mimeData()->urls().first().toLocalFile(), event->pos());
        event->acceptProposedAction();
    }
}

void SplitViewerCanvas::resizeEvent(QResizeEvent* event)
{
    Widget::resizeEvent(event);
    if (m_owner)
    {
        m_owner->canvasResized();
    }
}

void SplitViewerCanvas::keyPressEvent(QKeyEvent* event)
{
    if (m_owner && event != nullptr && event->key() == Qt::Key_Delete && event->modifiers() == Qt::NoModifier &&
        m_owner->deleteSelectedLayer())
    {
        event->accept();
        return;
    }
    Widget::keyPressEvent(event);
}