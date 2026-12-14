#include "SplitViewerMediaManager.h"
#include "SplitViewerTaskManager.h"
#include "SplitViewerRenderCache.h"
#include <QtCore/QTimer>
#include "SplitViewerVideoSession.h"
#include "SplitViewerForeignWindowHelper.h"
#include "SplitViewerImageHelper.h"
#include "Config.h"
#include "LogManager/LogManagerAPI.h"
#include <QtCore/QFileInfo>
#include <QtCore/QProcessEnvironment>
#include <QtWidgets/QWidget>
#include <algorithm>

SplitViewerMediaManager::SplitViewerMediaManager(SplitViewerCoreDocument* document, QMap<QString, QImage>* images,
    QMap<SplitViewerCoreNode*, QWidget*>* embedded, QWidget* canvas, SplitViewerTaskManager* tasks, QObject* parent,
    SplitViewerRenderCache* previews) :
QObject(parent),
m_document(document),
m_images(images),
m_embedded(embedded),
m_canvas(canvas),
m_session(new SplitViewerVideoSession(this, tasks)),
m_tasks(tasks),
m_previews(previews),
m_imageTimer(new QTimer(this)),
m_decoding(false),
m_nextImageRequest(0),
m_revision(0),
m_stopping(false)
{
    m_imageTimer->setSingleShot(true);
    m_imageTimer->setInterval(0);
    connect(m_imageTimer, &QTimer::timeout, this, [this]()
    {
        if (!m_tasks->busy() && !m_waitingImages.isEmpty())
        {
            const auto it = m_waitingImages.begin();
            SplitViewerCoreNode* leaf = it.key();
            const QString path = it.value();
            m_waitingImages.erase(it);
            load(leaf, path);
        }
        if (!m_decoding && !m_waitingImages.isEmpty())
        {
            m_imageTimer->start(m_tasks->busy() ? g_config.m_taskPollIntervalMs : 0);
        }
    });
    connect(m_session, &SplitViewerVideoSession::windowReady, this, &SplitViewerMediaManager::windowReady);
    connect(m_session, &SplitViewerVideoSession::idle, this, &SplitViewerMediaManager::idle);
    connect(m_session, &SplitViewerVideoSession::activity, this, &SplitViewerMediaManager::changed);
    connect(m_session, &SplitViewerVideoSession::failed, this,
        /** 移除失败请求的目标映射并更新媒体代次，只上报仍相关的错误
        @param [in] id 本会话请求编号，0表示不关联特定加载目标的关闭错误
        @param [in] message 错误正文，回调期间借用
        */
        [this](quint64 id, const QString& message)
        {
            const bool relevant = m_targets.remove(id) > 0;
            ++m_revision;
            emit changed();
            if (!m_stopping && (relevant || id == 0))
            {
                emit error(message);
            }
        });
}

SplitViewerMediaManager::~SplitViewerMediaManager()
{
    shutdown();
}

QString SplitViewerMediaManager::playerPath()
{
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID) && !defined(__EMSCRIPTEN__)
    // X11 can adopt a dragged window. Playback launched by file still needs process matching.
    return QString();
#else
    QString value = QProcessEnvironment::systemEnvironment().value(g_config.m_playerEnvironmentName).trimmed();
    if (value.size() >= 2 && value.startsWith(QLatin1Char('"')) && value.endsWith(QLatin1Char('"')))
    {
        value = value.mid(1, value.size() - 2);
    }
    const QFileInfo file(value);
    return !value.isEmpty() && file.isFile() ? file.absoluteFilePath() : QString();
#endif
}

QString SplitViewerMediaManager::fileFilter() const
{
    return playerPath().isEmpty() ? g_config.m_imageFilter : g_config.m_mediaFilter;
}

QString SplitViewerMediaManager::selectionTitle() const
{
    return playerPath().isEmpty() ? g_config.m_selectImageText : g_config.m_selectMediaText;
}

QString SplitViewerMediaManager::loadActionText() const
{
    return playerPath().isEmpty() ? g_config.m_loadImageText : g_config.m_loadMediaText;
}

bool SplitViewerMediaManager::validLeaf(SplitViewerCoreNode* leaf) const
{
    if (!m_document || !leaf)
    {
        return false;
    }
    std::vector<SplitViewerCoreNode*> leaves;
    SplitViewerCoreNode::collectLeaves(m_document->baseRoot(), leaves);
    for (int i = 0; i < m_document->layerCount(); ++i)
    {
        SplitViewerCoreNode::collectLeaves(m_document->layerAt(i)->root, leaves);
    }
    return std::find(leaves.begin(), leaves.end(), leaf) != leaves.end();
}

bool SplitViewerMediaManager::pending(SplitViewerCoreNode* leaf) const
{
    foreach (const SplitViewerVideoTarget& target, m_targets)
    {
        if (target.m_node == leaf)
        {
            return true;
        }
    }
    return false;
}

void SplitViewerMediaManager::cancelPending(SplitViewerCoreNode* leaf)
{
    const QList<quint64> ids = m_targets.keys();
    foreach (quint64 id, ids)
    {
        if (m_targets.value(id).m_node == leaf)
        {
            m_targets.remove(id);
            m_session->cancel(id);
        }
    }
}

void SplitViewerMediaManager::load(SplitViewerCoreNode* leaf, const QString& path, bool restoring)
{
    if (m_stopping || !validLeaf(leaf) || path.isEmpty())
    {
        return;
    }
    const QFileInfo file(path);
    const bool video =
        restoring || g_config.m_videoExtensions.find(file.suffix().toLower()) != g_config.m_videoExtensions.end();
    if (video)
    {
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID) && !defined(__EMSCRIPTEN__)
        emit error(g_config.m_videoPlatformError);
#else
        const QString program = playerPath();
        if (program.isEmpty() || !file.isFile())
        {
            emit error(
                program.isEmpty() ? g_config.m_videoPlayerMissingError : g_config.m_videoFileMissingError + path);
            return;
        }
        cancelPending(leaf);
        const quint64 id = m_session->start(program, file.absoluteFilePath());
        if (!id)
        {
            emit error(g_config.m_videoBusyError);
            return;
        }
        m_waitingImages.remove(leaf);
        m_imageRequests.remove(leaf);
        m_targets.insert(id, SplitViewerVideoTarget(leaf, file.absoluteFilePath()));
        ++m_revision;
        emit changed();
#endif
        return;
    }
    if (m_decoding)
    {
        m_waitingImages.insert(leaf, file.absoluteFilePath());
        m_imageRequests.remove(leaf);
        cancelPending(leaf);
        ++m_revision;
        return;
    }
    m_waitingImages.remove(leaf);
    const int budget = g_config.m_renderCacheKiB;
    const int threshold = g_config.m_previewThreshold;
    const int minimumEdge = g_config.m_previewMinimumEdge;
    const bool buildPreviews = m_previews != nullptr;
    const auto levels = std::make_shared<QVector<QImage> >();
    const std::shared_ptr<QImage> image = std::make_shared<QImage>();
    const quint64 ticket = ++m_nextImageRequest;
    const QString imagePath = file.absoluteFilePath();
    const QString readError = g_config.m_readImageError;
    const QPointer<SplitViewerMediaManager> owner(this);
    const bool accepted = m_tasks->submit(
        true,
        /** 后台解码到请求独占的图片对象，不借用叶子或窗口
        @param [in] exit 所属请求的共享停止标志
        @return 解码结果非空且前后均未取消
        */
        [image, imagePath, buildPreviews, budget, threshold, minimumEdge, levels](const std::atomic<bool>& exit)
        {
            if (exit.load())
            {
                return false;
            }
            if (!image->load(imagePath))
            {
                return false;
            }
            if (buildPreviews)
            {
                int remaining = budget;
                *levels = SplitViewerRenderCache::buildLevels(*image, threshold, minimumEdge, remaining, exit);
            }
            return !exit.load() && !image->isNull();
        },
        /** 核对本叶请求身份及节点存活后在GUI替换内容，其他叶子的变更不撤销本请求
        @param [in] success 本次后台图片解码的实际结果
        */
        [this, owner, image, leaf, imagePath, readError, ticket, levels](bool success)
        {
            if (!owner)
            {
                return;
            }
            m_decoding = false;
            if (!m_waitingImages.isEmpty())
            {
                m_imageTimer->start();
            }
            if (m_stopping || m_imageRequests.value(leaf, 0) != ticket || !validLeaf(leaf))
            {
                LOGINFO("Discard stale image result; ticket=%llu", ticket);
                return;
            }
            m_imageRequests.remove(leaf);
            if (!success)
            {
                emit error(readError + imagePath);
                return;
            }
            release(leaf);
            m_images->insert(imagePath, *image);
            if (m_previews)
            {
                m_previews->storeLevels(*image, *levels);
            }
            leaf->view.clear();
            leaf->view.path = imagePath.toStdWString();
            leaf->view.contentKind = SPLITVIEWER_CORE_CONTENT_IMAGE;
            leaf->view.hasImage = true;
            SplitViewerImageHelper::pruneUnusedImages(*m_document, *m_images);
            ++m_revision;
            emit changed();
        });
    if (accepted)
    {
        m_decoding = true;
        cancelPending(leaf);
        m_imageRequests.insert(leaf, ticket);
        ++m_revision;
    }
    else
    {
        emit error(g_config.m_taskBusyError);
    }
}

bool SplitViewerMediaManager::embedWindow(SplitViewerCoreNode* leaf, WId windowId, const QString& videoPath)
{
    if (m_stopping || !m_canvas || !windowId || !validLeaf(leaf) ||
        (videoPath.isEmpty() && (leaf->view.hasContent() || pending(leaf))))
    {
        return false;
    }
    QWidget* container = SplitViewerForeignWindowHelper::embedForeignWindow(windowId, m_canvas);
    if (!container)
    {
        return false;
    }
    if (!m_session->trackWindow(windowId))
    {
        SplitViewerForeignWindowHelper::detachForeignWindow(container);
        return false;
    }
    release(leaf);
    m_embedded->insert(leaf, container);
    leaf->view.clear();
    leaf->view.contentKind = videoPath.isEmpty() ? SPLITVIEWER_CORE_CONTENT_EMBEDDED : SPLITVIEWER_CORE_CONTENT_VIDEO;
    leaf->view.path = videoPath.toStdWString();
    SplitViewerImageHelper::pruneUnusedImages(*m_document, *m_images);
    ++m_revision;
    LOGINFO("Window embedded; video=%d", !videoPath.isEmpty());
    emit changed();
    return true;
}

void SplitViewerMediaManager::windowReady(quint64 id, quintptr windowId)
{
    if (m_stopping || !m_targets.contains(id))
    {
        m_session->cancel(id);
        return;
    }
    const SplitViewerVideoTarget target = m_targets.take(id);
    if (validLeaf(target.m_node) && embedWindow(target.m_node, static_cast<WId>(windowId), target.m_path))
    {
        m_session->accept(id);
    }
    else
    {
        m_session->cancel(id);
        if (!m_stopping)
        {
            emit error(g_config.m_videoEmbedError + target.m_path);
        }
    }
}

bool SplitViewerMediaManager::release(SplitViewerCoreNode* leaf, bool dragToDesktop)
{
    m_waitingImages.remove(leaf);
    m_imageRequests.remove(leaf);
    cancelPending(leaf);
    QWidget* container = m_embedded->take(leaf);
    const bool restored = container ? m_session->releaseWindow(container, dragToDesktop) : false;
    ++m_revision;
    return restored;
}

bool SplitViewerMediaManager::windowValid(QWidget* container) const
{
    return m_session->windowValid(container);
}

void SplitViewerMediaManager::releaseAll()
{
    m_imageTimer->stop();
    m_waitingImages.clear();
    m_imageRequests.clear();
    const QList<quint64> ids = m_targets.keys();
    m_targets.clear();
    foreach (quint64 id, ids)
    {
        m_session->cancel(id);
    }
    const QList<SplitViewerCoreNode*> nodes = m_embedded->keys();
    foreach (SplitViewerCoreNode* node, nodes)
    {
        release(node);
    }
    ++m_revision;
}

void SplitViewerMediaManager::rebind(SplitViewerCoreNode* previous, SplitViewerCoreNode* replacement)
{
    if (previous == replacement || !replacement)
    {
        return;
    }
    m_imageRequests.remove(previous);
    if (m_waitingImages.contains(previous))
    {
        m_waitingImages.insert(replacement, m_waitingImages.take(previous));
    }
    if (m_embedded->contains(previous))
    {
        m_embedded->insert(replacement, m_embedded->take(previous));
    }
    for (auto it = m_targets.begin(); it != m_targets.end(); ++it)
    {
        if (it.value().m_node == previous)
        {
            it.value().m_node = replacement;
        }
    }
    ++m_revision;
}

void SplitViewerMediaManager::restoreVideos()
{
    std::vector<SplitViewerCoreNode*> leaves;
    SplitViewerCoreNode::collectLeaves(m_document->baseRoot(), leaves);
    for (int i = 0; i < m_document->layerCount(); ++i)
    {
        SplitViewerCoreNode::collectLeaves(m_document->layerAt(i)->root, leaves);
    }
    QStringList failures;
    foreach (SplitViewerCoreNode* leaf, leaves)
    {
        if (leaf->view.contentKind != SPLITVIEWER_CORE_CONTENT_VIDEO)
        {
            continue;
        }
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID) && !defined(__EMSCRIPTEN__)
        if (failures.isEmpty()) failures.append(g_config.m_videoPlatformError);
#else
        const QString path = QString::fromStdWString(leaf->view.path);
        const bool missingPlayer = playerPath().isEmpty();
        if (missingPlayer || !QFileInfo(path).isFile())
        {
            failures.append(missingPlayer ? g_config.m_videoPlayerMissingError + QLatin1Char(' ') + path
                                          : g_config.m_videoFileMissingError + path);
            continue;
        }
        load(leaf, path, true);
#endif
    }
    if (!failures.isEmpty())
    {
        emit error(failures.join(QLatin1Char('\n')));
    }
}

bool SplitViewerMediaManager::loadingImages() const
{
    return !m_stopping && (m_decoding || !m_waitingImages.isEmpty());
}

quint64 SplitViewerMediaManager::revision() const
{
    return m_revision;
}

void SplitViewerMediaManager::shutdown()
{
    if (!m_stopping)
    {
        m_stopping = true;
        releaseAll();
        m_session->shutdown();
    }
}

bool SplitViewerMediaManager::busy() const
{
    return m_session->busy();
}
bool SplitViewerMediaManager::hasPendingVideos() const
{
    return !m_targets.isEmpty();
}

void SplitViewerMediaManager::copyPendingVideos(
    const std::map<const SplitViewerCoreNode*, SplitViewerCoreNode*>& nodes) const
{
    foreach (const SplitViewerVideoTarget& target, m_targets)
    {
        const auto found = nodes.find(target.m_node);
        if (found != nodes.end() && found->second)
        {
            found->second->view.clear();
            found->second->view.contentKind = SPLITVIEWER_CORE_CONTENT_VIDEO;
            found->second->view.path = target.m_path.toStdWString();
        }
    }
}
