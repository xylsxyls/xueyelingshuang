#include "PdfReaderSession.h"
#include "PdfReaderTaskManager.h"
#include "Config.h"
#include <algorithm>
#include <QPointer>

PdfReaderSession::PdfReaderSession(QObject* receiver) : m_state(new PdfReaderSessionState), m_receiver(receiver),
m_nextId(0), m_businessId(0), m_maxPending(g_config.m_maxPendingRenders),
m_maxPendingPixels(g_config.m_core.maxRenderPixels), m_pendingPixels(0)
{
    PdfReaderTaskManager& manager = PdfReaderTaskManager::instance();
    manager.retainSession(m_state);
    const uint64_t id = m_state->m_sessionId;
    m_notification = QObject::connect(&manager, &PdfReaderTaskManager::resultsReady, receiver,
        [receiver, id](qulonglong ready) {
            if (ready == id) { QMetaObject::invokeMethod(receiver, "processCoreResults", Qt::DirectConnection); }
        }, Qt::QueuedConnection);
}

PdfReaderSession::~PdfReaderSession()
{
    QObject::disconnect(m_notification);
    m_state->m_detached.store(true);
    while (m_state->m_resultCount.load() != 0)
    {
        m_state->m_results[m_state->m_resultHead].reset();
        m_state->m_resultHead = (m_state->m_resultHead + 1) % m_state->m_results.size();
        m_state->m_resultCount.fetch_sub(1);
    }
    close(std::function<void(const PdfReaderResult&)>());
}

uint64_t PdfReaderSession::submit(PdfReaderRequest request, const std::function<void(const PdfReaderResult&)>& completion)
{
    const bool render = request.m_operation == PdfReaderRender;
    const uint64_t pixels = render ? renderPixels(request.m_size) : 0;
    if (m_state->m_closing.load() || (!render && m_businessId) || (render && !canRender(request.m_size)))
    {
        return 0;
    }
    if (!render)
    {
        invalidateRenders();
    }
    request.m_id = ++m_nextId;
    request.m_epoch = m_state->m_epoch.load();
    bool reservedPixels = false;
    try
    {
        m_pending.insert(std::make_pair(request.m_id, completion));
        if (render)
        {
            m_pixelReservations.insert(std::make_pair(request.m_id, pixels));
            m_pendingPixels += pixels;
            reservedPixels = true;
        }
        else
        {
            m_businessId = request.m_id;
        }
        if (m_state->dispatch(request))
        {
            return request.m_id;
        }
    }
    catch (...)
    {
        // 还未接纳的分配/投递失败统一回滚，不留下永远等不到的完成回调。
    }
    m_pending.erase(request.m_id);
    if (reservedPixels)
    {
        m_pendingPixels -= pixels;
        m_pixelReservations.erase(request.m_id);
    }
    if (!render)
    {
        m_businessId = 0;
    }
    return 0;
}

uint64_t PdfReaderSession::renderPixels(const QSize& size) const
{
    return size.width() > 0 && size.height() > 0 ?
        (std::min)(static_cast<uint64_t>(size.width()) * size.height(), m_maxPendingPixels) : 0;
}

bool PdfReaderSession::canRender(const QSize& size) const
{
    return !m_state->m_closing.load() && m_businessId == 0 &&
        m_pending.size() < static_cast<size_t>(m_maxPending) &&
        renderPixels(size) <= m_maxPendingPixels - m_pendingPixels;
}

void PdfReaderSession::processResults()
{
    const QPointer<QObject> receiver = m_receiver;
    for (int32_t index = 0; index < m_maxPending + 2; ++index)
    {
        std::shared_ptr<PdfReaderResult> received;
        {
            if (m_state->m_resultCount == 0) { break; }
            received.swap(m_state->m_results[m_state->m_resultHead]);
            m_state->m_resultHead = (m_state->m_resultHead + 1) % m_state->m_results.size();
            --m_state->m_resultCount;
        }
        PdfReaderResult& result = *received;
        auto pending = m_pending.find(result.m_request.m_id);
        if (pending == m_pending.end())
        {
            continue;
        }
        std::function<void(const PdfReaderResult&)> callback;
        callback.swap(pending->second);
        m_pending.erase(pending);
        auto reservation = m_pixelReservations.find(result.m_request.m_id);
        if (reservation != m_pixelReservations.end())
        {
            m_pendingPixels -= reservation->second;
            m_pixelReservations.erase(reservation);
        }
        if (m_businessId == result.m_request.m_id)
        {
            m_businessId = 0;
        }
        if (result.m_request.m_operation == PdfReaderRender && result.m_request.m_epoch != m_state->m_epoch.load())
        {
            result.m_cancelled = true;
        }
        if (result.m_hasSnapshot)
        {
            m_pages = result.m_pages;
        }
        if (result.m_request.m_operation == PdfReaderClose && !result.m_success)
        {
            // 工作投递失败仍有终态，允许宿主再次请求关闭。
            m_state->m_closing.store(false);
        }
        if (callback && (!m_state->m_closing.load() || result.m_request.m_operation == PdfReaderClose))
        {
            callback(result);
            // 回调可能发出直连信号并销毁窗口/本会话，不再读取任何成员。
            if (receiver.isNull())
            {
                return;
            }
        }
    }
}

void PdfReaderSession::invalidateRenders()
{
    ++m_state->m_epoch;
}

bool PdfReaderSession::close(const std::function<void(const PdfReaderResult&)>& completion)
{
    if (m_state->m_closing.exchange(true))
    {
        return true;
    }
    invalidateRenders();
    PdfReaderRequest request;
    request.m_operation = PdfReaderClose;
    request.m_id = ++m_nextId;
    try
    {
        m_pending.insert(std::make_pair(request.m_id, completion));
        if (m_state->dispatch(request))
        {
            return true;
        }
    }
    catch (...)
    {
        // 没有被执行者接纳，仍可再次发起关闭。
    }
    m_pending.erase(request.m_id);
    m_state->m_closing.store(false);
    return false;
}

bool PdfReaderSession::isOpen() const
{
    return !m_pages.isEmpty();
}

int32_t PdfReaderSession::pageCount() const
{
    return m_pages.size();
}

bool PdfReaderSession::pageInfo(int32_t index, PdfReaderCoreCPageInfo* info) const
{
    if (!info || index < 0 || index >= m_pages.size())
    {
        return false;
    }
    *info = m_pages[index];
    return true;
}

bool PdfReaderSession::busy() const
{
    return m_businessId != 0 || m_state->m_closing.load();
}

bool PdfReaderSession::idle() const
{
    return m_pending.empty();
}