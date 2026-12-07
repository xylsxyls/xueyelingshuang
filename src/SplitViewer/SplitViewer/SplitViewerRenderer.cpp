#include "SplitViewerRenderer.h"
#include "SplitViewerRenderCache.h"
#include "Config.h"
#include "SplitViewerLayoutHelper.h"
#include "SplitViewerImageHelper.h"
#include "SplitViewerPlatform.h"
#include <QtGui/QPainter>
#include <QtWidgets/QWidget>
#include <algorithm>

SplitViewerRenderer::SplitViewerRenderer(SplitViewerCoreDocument& document, const QMap<QString, QImage>& images,
    QMap<SplitViewerCoreNode*, QWidget*>& embedded, const QPoint& mouse, bool exporting, bool includeEmbedded,
    SplitViewerRenderCache* filtered) :
m_document(&document),
m_imageCache(&images),
m_embedded(&embedded),
m_filtered(filtered),
m_mouse(mouse),
m_exporting(exporting),
m_includeEmbedded(includeEmbedded)
{

}

void SplitViewerRenderer::drawStage(QPainter& painter, const QRectF& stage)
{
    painter.save();
    painter.setClipRect(stage, Qt::IntersectClip);
    painter.fillRect(stage, g_config.m_stageColor);
    drawNode(
        painter, m_document->baseRoot(), SplitViewerLayoutHelper::contentRect(stage, m_document->borderVisible()), -1);
    if (m_document->borderVisible())
    {
        painter.setPen(QPen(g_config.m_borderColor, g_config.m_borderWidth));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(stage.adjusted(g_config.m_borderWidth / 2, g_config.m_borderWidth / 2,
            -g_config.m_borderWidth / 2, -g_config.m_borderWidth / 2));
    }
    for (int i = 0; i < m_document->layerCount(); ++i)
    {
        SplitViewerCoreLayer* layer = m_document->layerAt(i);
        const QRectF owner = SplitViewerLayoutHelper::normalizedToPixel(layer->rect, stage);
        painter.save();
        painter.setClipRect(owner, Qt::IntersectClip);
        painter.fillRect(owner, g_config.m_stageColor);
        drawNode(painter, layer->root, SplitViewerLayoutHelper::contentRect(owner, m_document->borderVisible()), i);
        painter.restore();
        if (m_document->borderVisible())
        {
            painter.setPen(
                QPen(i == m_document->selectedLayer() ? g_config.m_selectedBorderColor : g_config.m_borderColor,
                    g_config.m_borderWidth));
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(owner.adjusted(g_config.m_borderWidth / 2, g_config.m_borderWidth / 2,
                -g_config.m_borderWidth / 2, -g_config.m_borderWidth / 2));
        }
    }
    painter.restore();
}

void SplitViewerRenderer::drawNode(QPainter& painter, SplitViewerCoreNode* node, const QRectF& rect, int layerIndex)
{
    if (!node || rect.width() <= 0 || rect.height() <= 0 ||
        (painter.hasClipping() && !painter.clipBoundingRect().intersects(rect)))
    {
        return;
    }
    if (node->isLeaf())
    {
        painter.save();
        painter.setClipRect(rect, Qt::IntersectClip);
        drawLeaf(painter, node, rect, layerIndex);
        painter.restore();
        return;
    }
    QRectF first, splitter, second;
    SplitViewerLayoutHelper::nodeRects(rect, node, first, splitter, second, m_document->borderVisible());
    drawNode(painter, node->first, first, layerIndex);
    drawNode(painter, node->second, second, layerIndex);
    if (m_document->borderVisible())
    {
        const QPoint mouse = m_mouse;
        const bool hover = !m_exporting &&
            splitter
                .adjusted(-g_config.m_splitterHitPadding, -g_config.m_splitterHitPadding, g_config.m_splitterHitPadding,
                    g_config.m_splitterHitPadding)
                .contains(mouse);
        painter.fillRect(splitter, hover ? g_config.m_splitterHoverColor : g_config.m_splitterColor);
    }
}

void SplitViewerRenderer::drawLeaf(QPainter& painter, SplitViewerCoreNode* node, const QRectF& rect, int layerIndex)
{
    Q_UNUSED(layerIndex);
    painter.fillRect(rect, g_config.m_stageColor);
    if (node->view.hasImage)
    {
        const QImage image = m_imageCache->value(SplitViewerImageHelper::path(node->view.path));
        if (!image.isNull())
        {
            const double scale = node->view.autoFit
                ? SplitViewerCoreFitScale(image.width(), image.height(), rect.width(), rect.height())
                : node->view.scale;
            const QSizeF size(image.width() * scale, image.height() * scale);
            const QPointF center = rect.center() + QPointF(node->view.offsetX, node->view.offsetY);
            if (scale < 1.0)
            {
                // Pre-filter large images before the final paint. QPainter's
                // bilinear transform alone can leave high-contrast edges
                // jagged after a strong reduction.
                const QSize filteredSize((std::max)(1, qRound(size.width())), (std::max)(1, qRound(size.height())));
                if (!m_exporting && m_filtered && qMax(image.width(), image.height()) >= g_config.m_previewThreshold)
                {
                    painter.setRenderHint(QPainter::SmoothPixmapTransform);
                    const QRectF target(center - QPointF(size.width() / 2, size.height() / 2), size);
                    painter.drawImage(target, m_filtered->sample(image, filteredSize));
                    return;
                }
                const QImage filtered = m_filtered ? m_filtered->scaled(image, filteredSize)
                    : image.scaled(filteredSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
                const QSizeF actualSize(filtered.size());
                painter.drawImage(
                    QRectF(center - QPointF(actualSize.width() / 2.0, actualSize.height() / 2.0), actualSize),
                    filtered);
            }
            else
            {
                painter.drawImage(QRectF(center - QPointF(size.width() / 2, size.height() / 2), size), image);
            }
            return;
        }
    }
    if (m_embedded->contains(node))
    {
        QWidget* container = m_embedded->value(node);
        if (!m_exporting)
        {
            return;
        }
        if (m_includeEmbedded)
        {
            painter.drawImage(rect, SplitViewerForeignWindowSnapshot(container));
            return;
        }
    }
    const QRectF plus = SplitViewerLayoutHelper::plusButtonRect(rect);
    if (plus.width() <= g_config.m_plusButtonPadding)
    {
        return;
    }
    painter.fillRect(plus, g_config.m_canvasColor);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(g_config.m_plusBorderColor, g_config.m_plusBorderWidth));
    painter.drawRect(plus.adjusted(g_config.m_plusBorderWidth / 2, g_config.m_plusBorderWidth / 2,
        -g_config.m_plusBorderWidth / 2, -g_config.m_plusBorderWidth / 2));
    painter.setPen(QPen(g_config.m_plusColor, g_config.m_plusStroke));
    painter.drawLine(
        plus.center() + QPointF(-g_config.m_plusArmLength, 0), plus.center() + QPointF(g_config.m_plusArmLength, 0));
    painter.drawLine(
        plus.center() + QPointF(0, -g_config.m_plusArmLength), plus.center() + QPointF(0, g_config.m_plusArmLength));
}