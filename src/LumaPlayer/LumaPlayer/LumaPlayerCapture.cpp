#ifdef _MSC_VER
#pragma execution_character_set("utf-8")
#endif
#include "LumaPlayer.h"
#include "LumaPlayerCaptureView.h"
#include "Config.h"
#include "CStringManager/CStringManagerAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <QPainter>
#include <QFileDialog>
#include <QFileInfo>
#include <algorithm>

QRect LumaPlayer::captureButtonRect() const
{
    return resetButtonRect().translated(g_config.m_titleButtonSize + g_config.m_titleButtonGap, 0);
}

bool LumaPlayer::submitCapture(const std::shared_ptr<LumaPlayerCaptureJob>& task, uint32_t& id)
{
    id = CTaskThreadManager::instance().init();
    const std::shared_ptr<CTaskThread> thread = CTaskThreadManager::instance().getThreadInterface(id);
    if (!thread || !thread->tryPostTaskResult(task).m_committed)
    {
        task->m_error = g_config.m_captureSubmitFailed;
        if (task->m_mode == 4)
        {
            task->m_error += QString::fromStdWString(CStringManager::Format(g_config.m_captureCommitFormat.toStdWString().c_str(), task->m_source.toStdWString().c_str()));
        }
        task->m_done.store(true);
        return false;
    }
    return true;
}

bool LumaPlayer::reapCapture(const std::shared_ptr<LumaPlayerCaptureJob>& task, uint32_t& id)
{
    if (!task || !task->m_done.load(std::memory_order_acquire))
    {
        return false;
    }
    if (id != 0)
    {
        // 只处理已结束业务的线程；管理器暂忙时下一个GUI周期再收尾。
        const CTaskThreadResult result = CTaskThreadManager::instance().uninit(id);
        if (result.m_status != CTaskThreadOk && result.m_status != CTaskThreadNotFound &&
            result.m_status != CTaskThreadCallbackFailure)
        {
            return false;
        }
        id = 0;
    }
    return true;
}

void LumaPlayer::openCapture()
{
    if (m_captureSelectingPath || m_captureClosePending || m_closeRequested)
    {
        return;
    }
    if (m_capturePending)
    {
        m_capturePending.reset();
        m_captureNotice = g_config.m_captureCountdownCanceled;
        m_captureNoticeUntil = m_elapsedTimer.elapsed() + g_config.m_captureCountdownMs;
        update();
        return;
    }
    if (m_captureTask)
    {
        m_captureTask->stopTask();
        m_captureNotice = g_config.m_captureEnding;
        update();
        return;
    }
    if (!m_captureDevices)
    {
        m_captureDevices.reset(new LumaPlayerCaptureJob());
        submitCapture(m_captureDevices, m_captureDeviceThread);
    }
    const std::shared_ptr<LumaPlayerCaptureJob> devices = m_captureDevices;
    std::shared_ptr<LumaPlayerCaptureJob> job(new LumaPlayerCaptureJob());
    job->m_frame = m_videoRender.displayedSource();
    job->m_source = m_captureSource;
    if (m_pendingMediaLoad)
    {
        job->m_frame = QImage();
        job->m_source.clear();
    }
    job->m_fps = g_config.m_screenCaptureFps;
    if (m_snapshot.m_hasLoopA && m_snapshot.m_hasLoopB)
    {
        job->m_crop.m_start100ns = m_snapshot.m_loopAStart100ns;
        job->m_crop.m_end100ns = m_snapshot.m_loopBEnd100ns;
    }
    hideVolumePopup();
    cancelDeferredInput();
    LumaPlayerCaptureParam param(devices, job);
    param.m_title = g_config.m_captureTitle;
    param.m_parent = windowHandle();
    DialogManager::instance().makeDialog(param);
    if (param.m_result != ACCEPT_BUTTON)
    {
        return;
    }
    if (job->m_mode == 3)
    {
        m_capturePending = job;
        m_captureStartMs = m_elapsedTimer.elapsed() + g_config.m_captureCountdownMs;
    }
    else
    {
        m_captureTask = job;
        submitCapture(m_captureTask, m_captureThread);
    }
    update();
}

void LumaPlayer::pollCapture()
{
    if (m_captureSelectingPath)
    {
        return;
    }
    if (m_captureDevices && reapCapture(m_captureDevices, m_captureDeviceThread))
    {
        m_captureDevices.reset();
    }
    if (m_capturePending && m_elapsedTimer.elapsed() >= m_captureStartMs)
    {
        m_captureTask.swap(m_capturePending);
        submitCapture(m_captureTask, m_captureThread);
    }
    if (m_captureTask && reapCapture(m_captureTask, m_captureThread))
    {
        std::shared_ptr<LumaPlayerCaptureJob> completed;
        completed.swap(m_captureTask);
        m_captureNotice = completed->m_success ? QString::fromStdWString(CStringManager::Format(g_config.m_captureSavedFormat.toStdWString().c_str(), completed->m_path.toStdWString().c_str())) : completed->m_error;
        if (completed->m_success && !completed->m_error.isEmpty())
        {
            m_captureNotice += completed->m_error;
        }
        if (completed->m_mode == 3 && completed->m_success)
        {
            m_captureSelectingPath = true;
            QString path = QFileDialog::getSaveFileName(this, g_config.m_captureSaveTitle,
                g_config.m_captureDefaultName + QStringLiteral(".mp4"), g_config.m_captureMp4Filter,
                nullptr, QFileDialog::DontConfirmOverwrite);
            m_captureSelectingPath = false;
            if (!path.isEmpty() && !path.endsWith(QStringLiteral(".mp4"), Qt::CaseInsensitive))
            {
                path += QStringLiteral(".mp4");
            }
            // 取消或已有目标时保留录屏，通知给出可找回的实际路径。
            if (!path.isEmpty() && !QFileInfo::exists(path))
            {
                m_captureTask.reset(new LumaPlayerCaptureJob());
                m_captureTask->m_mode = 4;
                m_captureTask->m_source = completed->m_path;
                m_captureTask->m_path = path;
                submitCapture(m_captureTask, m_captureThread);
            }
            else
            {
                m_captureNotice = QString::fromStdWString(CStringManager::Format(g_config.m_captureCommitFormat.toStdWString().c_str(), completed->m_path.toStdWString().c_str()));
            }
        }
        LOGINFO("Media capture finished mode=%d success=%d detail=%s", completed->m_mode,
            completed->m_success ? 1 : 0, m_captureNotice.toUtf8().constData());
        m_captureNoticeUntil = m_elapsedTimer.elapsed() + g_config.m_captureNoticeMs;
        update();
    }
    if (m_captureNoticeUntil != 0 && m_elapsedTimer.elapsed() >= m_captureNoticeUntil)
    {
        m_captureNoticeUntil = 0;
        m_captureNotice.clear();
        update();
    }
    if (m_captureTask || m_capturePending || m_elapsedTimer.elapsed() < m_captureNoticeUntil)
    {
        update();
    }
    if (m_captureClosePending && !m_captureTask && !m_capturePending && !m_captureDevices)
    {
        m_captureClosePending = false;
        postAction(LumaActionShutdown);
    }
}

void LumaPlayer::paintCapture(QPainter& painter)
{
    if (m_capturePending)
    {
        painter.save();
        QFont countdown = font();
        countdown.setPixelSize(g_config.m_captureCountdownFontPixels);
        painter.setFont(countdown);
        painter.setPen(g_config.m_themeColor);
        const int seconds = static_cast<int>((std::max<int64_t>)(1, (m_captureStartMs - m_elapsedTimer.elapsed() + 999) / 1000));
        painter.drawText(rect(), Qt::AlignCenter, QString::number(seconds));
        painter.restore();
    }
    QString status;
    if (m_captureTask)
    {
        status = m_captureTask->m_stop.load() ? g_config.m_captureFinishing :
            m_captureTask->m_mode == 3 ? QString::fromStdWString(CStringManager::Format(g_config.m_captureRecordingFormat.toStdWString().c_str(), m_captureTask->m_progress.load())) :
            QString::fromStdWString(CStringManager::Format(g_config.m_captureExportFormat.toStdWString().c_str(), m_captureTask->m_progress.load()));
    }
    else if (m_elapsedTimer.elapsed() < m_captureNoticeUntil)
    {
        status = m_captureNotice;
    }
    if (!status.isEmpty())
    {
        painter.save();
        const QRect area(g_config.m_captureNoticeMargin, topOverlayHeight() + g_config.m_captureHandleSize,
            width() - 2 * g_config.m_captureNoticeMargin, g_config.m_captureNoticeHeight);
        painter.fillRect(area, g_config.m_captureNoticeBackground);
        painter.setPen(g_config.m_textColor);
        painter.drawText(area.adjusted(6, 2, -6, -2), Qt::AlignCenter | Qt::TextWordWrap, status);
        painter.restore();
    }
}