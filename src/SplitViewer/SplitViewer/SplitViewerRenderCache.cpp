#include "SplitViewerRenderCache.h"
#include <algorithm>
#include <QtCore/QString>

SplitViewerRenderCache::SplitViewerRenderCache(int maximumKiB) :
m_images((std::max)(0, maximumKiB))
{

}

QImage SplitViewerRenderCache::scaled(const QImage& source, const QSize& size)
{
    if (source.isNull() || !size.isValid() || size.isEmpty())
    {
        return QImage();
    }
    const QString key = QString::number(source.cacheKey()) + QLatin1Char(':') +
        QString::number(size.width()) + QLatin1Char('x') + QString::number(size.height());
    const QImage* existing = m_images.object(key);
    if (existing)
    {
        return *existing;
    }
    const QImage result = source.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    const qint64 cost = (static_cast<qint64>(result.bytesPerLine()) * result.height() + 1023) / 1024;
    if (!result.isNull() && cost > 0 && cost <= m_images.maxCost())
    {
        m_images.insert(key, new QImage(result), static_cast<int>(cost));
    }
    return result;
}

QVector<QImage> SplitViewerRenderCache::buildLevels(const QImage& source, int threshold, int minimumEdge,
    int& budgetKiB, const std::atomic<bool>& exit)
{
    QVector<QImage> levels;
    QImage current = source;
    if (current.isNull() || qMax(current.width(), current.height()) < threshold)
    {
        return levels;
    }
    while (!exit.load() && qMax(current.width(), current.height()) > qMax(1, minimumEdge))
    {
        const QSize size(qMax(1, current.width() / 2), qMax(1, current.height() / 2));
        // 平滑缩图可能将索引图转换为32位，先检查分配上界。
        const qint64 estimate = (static_cast<qint64>(size.width()) * size.height() * 4 + 1023) / 1024;
        if (estimate > budgetKiB)
        {
            break;
        }
        QImage next = current.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        if (next.isNull())
        {
            break;
        }
        const qint64 cost = (static_cast<qint64>(next.bytesPerLine()) * next.height() + 1023) / 1024;
        if (cost > budgetKiB)
        {
            break;
        }
        budgetKiB -= static_cast<int>(cost);
        levels.append(next);
        current = next;
    }
    return levels;
}

void SplitViewerRenderCache::storeLevels(const QImage& source, const QVector<QImage>& levels)
{
    if (levels.isEmpty())
    {
        return;
    }
    const QString prefix = QString::number(source.cacheKey()) + QLatin1Char('/');
    for (int i = 0; i < levels.size(); ++i)
    {
        const QImage& image = levels.at(i);
        const int cost = static_cast<int>((static_cast<qint64>(image.bytesPerLine()) * image.height() + 1023) / 1024);
        m_images.insert(prefix + QString::number(i), new QImage(image), cost);
    }
}

QImage SplitViewerRenderCache::sample(const QImage& source, const QSize& target)
{
    const QString prefix = QString::number(source.cacheKey()) + QLatin1Char('/');
    QSize size = source.size();
    int count = 0;
    while (size.width() > 1 || size.height() > 1)
    {
        size = QSize(qMax(1, size.width() / 2), qMax(1, size.height() / 2));
        if (size.width() < target.width() || size.height() < target.height())
        {
            break;
        }
        ++count;
    }
    while (count > 0)
    {
        if (const QImage* level = m_images.object(prefix + QString::number(--count)))
        {
            return *level;
        }
    }
    return source;
}

int SplitViewerRenderCache::costKiB() const
{
    return m_images.totalCost();
}