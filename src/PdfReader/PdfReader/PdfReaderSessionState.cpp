#include "PdfReaderSessionState.h"
#include "PdfReaderTaskManager.h"
#include "Config.h"
#include "LogManager/LogManagerAPI.h"
#include <QObject>

PdfReaderSessionState::PdfReaderSessionState() :
m_sessionId(PdfReaderTaskManager::instance().nextSessionId()),
m_epoch(1), m_closing(false), m_closed(false),
m_results(static_cast<size_t>(g_config.m_maxPendingRenders) + 2), m_resultHead(0), m_resultTail(0), m_resultCount(0), m_detached(false),
m_core(new PdfReaderCoreBridge()),
m_config(g_config.m_core), m_initialized(false)
{

}

void PdfReaderSessionState::closeCore()
{
    m_core.reset();
    m_initialized = false;
    m_closed.store(true);
}

bool PdfReaderSessionState::dispatch(const PdfReaderRequest& request)
{
    std::shared_ptr<PdfReaderResult> result = std::make_shared<PdfReaderResult>();
    result->m_request = request;
    const std::shared_ptr<PdfReaderSessionState> self = shared_from_this();
    return PdfReaderTaskManager::instance().postWork(std::make_shared<PdfReaderTask>(
        [self, result](const std::atomic<bool>& exit) {
            self->execute(result, exit);
            self->deliver(result);
        }, [self, result](const char* error) { self->fail(result, error); }));
}

void PdfReaderSessionState::execute(const std::shared_ptr<PdfReaderResult>& result, const std::atomic<bool>& exit)
{
    const PdfReaderRequest& request = result->m_request;
    if (request.m_operation == PdfReaderClose)
    {
        closeCore();
        result->m_success = true;
        result->m_code = PdfReaderCoreCResultSuccess;
        LOGINFO("PdfReader close complete session=%llu request=%llu", m_sessionId, request.m_id);
        return;
    }
    if (request.m_operation == PdfReaderRender &&
        (exit.load() || m_closing.load() || request.m_epoch != m_epoch.load() ||
            (request.m_cancelled && request.m_cancelled->load())))
    {
        result->m_cancelled = true;
        return;
    }
    if (!m_initialized)
    {
        m_initialized = m_core->init(m_config, &result->m_error);
        if (!m_initialized)
        {
            result->m_code = m_core->lastResult();
            return;
        }
    }
    if (request.m_operation == PdfReaderMove || request.m_operation == PdfReaderSaveMain)
    {
        result->m_pages.reserve(m_core->pageCount());
    }
    switch (request.m_operation)
    {
    case PdfReaderOpen:
    {
        std::unique_ptr<PdfReaderCoreBridge> candidate(new PdfReaderCoreBridge(*m_core, m_config));
        result->m_success = candidate->init(m_config, &result->m_error) &&
            candidate->open(request.m_path, request.m_password, &result->m_error);
        result->m_code = candidate->lastResult();
        if (!result->m_success) { return; }
        result->m_pages.reserve(candidate->pageCount());
        for (int32_t index = 0; index < candidate->pageCount(); ++index)
        {
            PdfReaderCoreCPageInfo info = {};
            if (!candidate->pageInfo(index, &info, &result->m_error))
            {
                result->m_success = false;
                result->m_code = candidate->lastResult();
                result->m_pages.clear();
                return;
            }
            result->m_pages.push_back(info);
        }
        m_core.swap(candidate);
        result->m_hasSnapshot = true;
        return;
    }
    case PdfReaderInsert:
    {
        // 在页序提交前预留完整GUI快照，失败时旧文档仍保持不变。
        std::unique_ptr<PdfReaderCoreBridge> candidate(new PdfReaderCoreBridge(*m_core, m_config));
        if (!candidate->init(m_config, &result->m_error) ||
            !candidate->open(request.m_path, request.m_password, &result->m_error))
        {
            result->m_code = candidate->lastResult();
            return;
        }
        const int64_t count = static_cast<int64_t>(m_core->pageCount()) + candidate->pageCount();
        if (count > INT32_MAX)
        {
            result->m_error = QStringLiteral("invalid total page count");
            result->m_code = PdfReaderCoreCResultInvalidParam;
            return;
        }
        result->m_pages.reserve(static_cast<int>(count));
        result->m_success = m_core->insertDocument(request.m_path, request.m_password, request.m_index, &result->m_error);
        break;
    }
    case PdfReaderMove:
        result->m_success = m_core->movePage(request.m_index, request.m_target, &result->m_error);
        break;
    case PdfReaderSave:
        result->m_success = m_core->saveTo(request.m_path, &result->m_error);
        break;
    case PdfReaderSaveMain:
        result->m_success = m_core->saveToMain(&result->m_error);
        break;
    case PdfReaderValidateRange:
        result->m_success = m_core->validatePageRange(request.m_text, &result->m_error);
        break;
    case PdfReaderSaveRange:
        result->m_success = m_core->savePageRange(request.m_text, request.m_path, &result->m_error);
        break;
    case PdfReaderSaveEach:
        result->m_success = m_core->saveEachPage(request.m_path, request.m_text, &result->m_error, request.m_overwrite);
        break;
    case PdfReaderRender:
        result->m_image = m_core->renderPage(request.m_index, request.m_size.width(), request.m_size.height(), &result->m_error);
        result->m_success = !result->m_image.isNull();
        break;
    default:
        break;
    }
    result->m_code = m_core->lastResult();
    if ((result->m_success && (request.m_operation == PdfReaderInsert ||
        request.m_operation == PdfReaderMove)) || request.m_operation == PdfReaderSaveMain)
    {
        result->m_pages.reserve(m_core->pageCount());
        for (int32_t index = 0; index < m_core->pageCount(); ++index)
        {
            PdfReaderCoreCPageInfo info = {};
            if (!m_core->pageInfo(index, &info, &result->m_error))
            {
                result->m_success = false;
                result->m_code = m_core->lastResult();
                break;
            }
            result->m_pages.push_back(info);
        }
        result->m_hasSnapshot = true;
    }
    if (request.m_operation != PdfReaderRender)
    {
        LOGINFO("PdfReader completed session=%llu request=%llu epoch=%llu operation=%d success=%d", m_sessionId, request.m_id,
            request.m_epoch, static_cast<int>(request.m_operation), result->m_success ? 1 : 0);
    }
}

void PdfReaderSessionState::deliver(const std::shared_ptr<PdfReaderResult>& result)
{
    if (result->m_request.m_operation == PdfReaderRender &&
        (m_closing.load() || result->m_request.m_epoch != m_epoch.load() ||
            (result->m_request.m_cancelled && result->m_request.m_cancelled->load())))
    {
        result->m_cancelled = true;
        result->m_image = QImage();
    }
    if (m_detached.load()) { return; }
    if (m_resultCount.load() >= m_results.size())
    {
        LOGERROR("PdfReader result mailbox exceeded its admission bound session=%llu", m_sessionId);
        return;
    }
    m_results[m_resultTail] = result;
    m_resultTail = (m_resultTail + 1) % m_results.size();
    if (m_resultCount.fetch_add(1) == 0)
    {
        try { emit PdfReaderTaskManager::instance().resultsReady(m_sessionId); }
        catch (...) { LOGERROR("PdfReader completion notification unavailable session=%llu", m_sessionId); }
    }
}

void PdfReaderSessionState::fail(const std::shared_ptr<PdfReaderResult>& result, const char* error)
{
    if (result->m_request.m_operation == PdfReaderClose && result->m_success)
    {
        // Core已释放后仅通知派发失败，仍交付关闭成功；不能恢复对已释放Core的操作。
        deliver(result);
        return;
    }
    result->m_success = false;
    result->m_code = PdfReaderCoreCResultInternalError;
    try
    {
        result->m_error = QString::fromUtf8(error);
    }
    catch (...)
    {
        // 内存不足时仍用固定错误码完成请求，不能因生成错误文字再失败而永远等待。
        result->m_error.clear();
    }
    deliver(result);
}