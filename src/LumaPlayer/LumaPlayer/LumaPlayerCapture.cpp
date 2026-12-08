#ifdef _MSC_VER
#pragma execution_character_set("utf-8")
#endif
#include "LumaPlayer.h"
#include "LumaPlayerCaptureView.h"
#include "Config.h"
#include "CStringManager/CStringManagerAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <QPainter>
#include <QWindow>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
#include <QFile>
#include <QFileDialog>
#include <QDir>
#include "DialogManager/DialogManagerAPI.h"
#include <QFileInfo>
#include "QtControls/Label.h"
#include <algorithm>

namespace
{
/** 显式绘制透明桌面窗口的倒计时底板和数字。 */
class CaptureCountdownLabel : public Label
{
public:
    /** 创建仍由录屏面板持有的标签。
    @param [in] parent 当前录屏面板
    */
    explicit CaptureCountdownLabel(QWidget* parent) : Label(parent)
    {
    }

protected:
    /** 在同一次绘制中叠加半透明底板和高对比度数字。
    @param [in] event 重绘事件
    */
    void paintEvent(QPaintEvent* event) override
    {
        Q_UNUSED(event);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(g_config.m_captureNoticeBackground);
        painter.drawRoundedRect(QRectF(rect()), 16, 16);
        painter.setPen(g_config.m_captureCountdownTextColor);
        painter.drawText(rect(), alignment(), text());
    }
};
}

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

void LumaPlayer::openCapture(int initialMode)
{
    if (m_captureSelectingPath || m_captureClosePending || m_closeRequested)
    {
        return;
    }
    const bool recorder = initialMode < 2;
    LumaPlayerCaptureParam param(nullptr, nullptr, initialMode);
    // 录屏窗自行同步层级；不注册通用弹窗在父窗口隐藏时自动关闭的过滤器。
    param.m_parent = recorder ? nullptr : windowHandle();
    param.m_title = initialMode == 2 ? g_config.m_captureFrame :
        initialMode == 3 ? g_config.m_captureCrop : g_config.m_captureTitle;
    if (recorder)
    {
        param.m_businessId = LumaPlayerCaptureParam::typeForMode(initialMode);
        param.m_userId = reinterpret_cast<quintptr>(this);
        if (m_capturePanel)
        {
            // 管理器按照播放器实例唤回原窗口，同时保留选区、设备以及录制状态。
            DialogManager::instance().makeDialog(param);
            return;
        }
    }
    if (m_capturePending || m_captureTask)
    {
        return;
    }
    std::shared_ptr<LumaPlayerCaptureJob> job(new LumaPlayerCaptureJob());
    param.m_job = job;
    hideVolumePopup();
    cancelDeferredInput();
    if (recorder)
    {
        if (!m_captureDevices)
        {
            m_captureDevices.reset(new LumaPlayerCaptureJob());
            submitCapture(m_captureDevices, m_captureDeviceThread);
        }
        param.m_devices = m_captureDevices;
        param.m_panelReady = [this](LumaPlayerCaptureView* panel)
        {
            m_capturePanel = panel;
            setCaptureOwner(isMinimized() ? nullptr : windowHandle());
            DialogShow* shell = static_cast<DialogShow*>(panel->window());
            connect(shell, &DialogShow::closedSignal, this, [this, panel](DialogResult*)
            {
                if (m_capturePanel != panel)
                {
                    return;
                }
                m_capturePanel.clear();
                if (m_capturePending)
                {
                    m_capturePending.reset();
                    updateCaptureCountdown();
                }
                else if (m_captureTask && m_captureTask->m_mode == 3 && !m_captureTask->m_done.load(std::memory_order_acquire))
                {
                    m_captureTask->stopTask();
                }
            });
        };
        param.m_startRecording = [this](LumaPlayerCaptureView* panel, const std::shared_ptr<LumaPlayerCaptureJob>& recording)
        {
            if (m_capturePanel != panel || m_capturePending || m_captureTask ||
                m_captureSelectingPath || m_captureClosePending || m_closeRequested)
            {
                return false;
            }
            recording->m_fps = g_config.m_screenCaptureFps;
            m_capturePending = recording;
            m_captureStartMs = m_elapsedTimer.elapsed() + g_config.m_captureCountdownMs;
            updateCaptureCountdown();
            return true;
        };
        DialogManager::instance().makeDialog(param);
        return;
    }
    if (!m_pendingMediaLoad)
    {
        job->m_frame = m_videoRender.displayedSource();
        job->m_source = m_captureSource;
    }
    if (m_snapshot.m_hasLoopA && m_snapshot.m_hasLoopB)
    {
        job->m_crop.m_start100ns = m_snapshot.m_loopAStart100ns;
        job->m_crop.m_end100ns = m_snapshot.m_loopBEnd100ns;
    }
    DialogManager::instance().makeDialog(param);
    if (param.m_result == ACCEPT_BUTTON && !m_closeRequested && !m_captureClosePending)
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
    if (m_capturePending && m_capturePending->m_stop.load())
    {
        m_capturePending.reset();
        updateCaptureCountdown();
        closeCapturePanel();
    }
    else if (m_capturePending && m_elapsedTimer.elapsed() >= m_captureStartMs)
    {
        m_captureTask.swap(m_capturePending);
        updateCaptureCountdown();
        submitCapture(m_captureTask, m_captureThread);
    }
    else if (m_capturePending)
    {
        updateCaptureCountdown();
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
        if (completed->m_mode == 3)
        {
            if (completed->m_success)
            {
                chooseRecordingPath(completed->m_path);
            }
            else if (m_capturePanel)
            {
                m_capturePanel->showRecordingError(m_captureNotice);
            }
        }
        else if (completed->m_mode == 4)
        {
            if (completed->m_success)
            {
                closeCapturePanel();
                if (!m_captureClosePending && !m_closeRequested)
                {
                    if (isMinimized())
                    {
                        setWindowState(windowState() & ~Qt::WindowMinimized);
                    }
                    raise();
                    activateWindow();
                    loadMedia(completed->m_path);
                }
            }
            else if (!completed->m_stop.load() && QFileInfo::exists(completed->m_source))
            {
                // 即使在用户确认后才被占用，原录像仍可直接另存。
                chooseRecordingPath(completed->m_source, completed->m_path,
                    QStringLiteral("无法保存到所选位置，文件可能被占用或无法写入。请重新选择保存位置。"));
            }
            else if (m_capturePanel)
            {
                m_capturePanel->showRecordingError(m_captureNotice);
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

void LumaPlayer::chooseRecordingPath(const QString& temporary, QString selection, QString error)
{
    // 保留用户刚操作的录制窗，作为系统保存框的可见所有者。
    QPointer<QWidget> owner = m_capturePanel ? m_capturePanel->window() : (isMinimized() ? nullptr : this);
    m_captureSelectingPath = true;
    if (owner)
    {
        if (owner->isMinimized())
        {
            owner->showNormal();
        }
        owner->raise();
        owner->activateWindow();
    }
    QString title = g_config.m_captureSaveTitle;
    QString path;
    if (selection.isEmpty())
    {
        selection = g_config.m_captureDefaultName + QStringLiteral(".mp4");
    }
    bool replaceExisting = false;
    for (;;)
    {
        if (!error.isEmpty())
        {
            TipDialogParam failure;
            failure.m_parent = owner ? owner->windowHandle() : nullptr;
            failure.m_title = QStringLiteral("录屏保存失败");
            failure.m_tip = error;
            failure.m_buttonText = QStringLiteral("确定");
            DialogManager::instance().makeDialog(failure);
            error.clear();
        }
        path = QFileDialog::getSaveFileName(owner, title, selection,
            g_config.m_captureMp4Filter, nullptr, QFileDialog::DontConfirmOverwrite);
        if (path.isEmpty())
        {
            break;
        }
        if (!path.endsWith(QStringLiteral(".mp4"), Qt::CaseInsensitive))
        {
            path += QStringLiteral(".mp4");
        }
        selection = path;
        const QFileInfo target(path);
        if (!target.exists() && !target.isSymLink())
        {
            break;
        }
        if (!target.isFile() || target == QFileInfo(temporary))
        {
            title = g_config.m_captureExists;
            continue;
        }
        AskDialogParam overwrite;
        overwrite.m_parent = owner ? owner->windowHandle() : nullptr;
        overwrite.m_title = QStringLiteral("覆盖文件");
        overwrite.m_tip = QStringLiteral("文件已存在，是否覆盖？\n%1").arg(QDir::toNativeSeparators(path));
        overwrite.m_acceptText = QStringLiteral("覆盖");
        DialogManager::instance().makeDialog(overwrite);
        title = g_config.m_captureSaveTitle;
        if (overwrite.m_result != ACCEPT_BUTTON)
        {
            continue;
        }
        bool occupied = m_hasMedia && target == QFileInfo(m_captureSource);
#ifdef Q_OS_WIN
        if (!occupied)
        {
            // 只探测系统是否允许替换；不写文件，也不关闭其他程序的播放句柄。
            HANDLE probe = CreateFileW(reinterpret_cast<const wchar_t*>(path.utf16()), DELETE,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (probe == INVALID_HANDLE_VALUE)
            {
                const DWORD reason = GetLastError();
                occupied = reason == ERROR_SHARING_VIOLATION || reason == ERROR_LOCK_VIOLATION;
            }
            else
            {
                CloseHandle(probe);
            }
        }
#endif
        if (occupied)
        {
            error = QStringLiteral("文件正在使用中，请关闭占用该文件的程序或选择其他保存位置。");
            continue;
        }
        replaceExisting = true;
        break;
    }
    m_captureSelectingPath = false;
    completeRecordingSave(temporary, path, replaceExisting);
}

void LumaPlayer::completeRecordingSave(const QString& temporary, const QString& path, bool replaceExisting)
{
    if (path.isEmpty())
    {
        m_captureNotice = g_config.m_captureCanceled;
        QString warning;
        if (!QFile::remove(temporary) && QFileInfo::exists(temporary))
        {
            m_captureNotice += QString::fromStdWString(CStringManager::Format(g_config.m_captureRemoveFormat.toStdWString().c_str(), temporary.toStdWString().c_str()));
            LOGERROR("Failed to discard screen recording: %s", temporary.toUtf8().constData());
            warning = m_captureNotice;
        }
        if (m_capturePanel && !m_captureClosePending && !m_closeRequested)
        {
            m_capturePanel->prepareNextRecording(warning);
            return;
        }
    }
    else
    {
        m_captureTask.reset(new LumaPlayerCaptureJob());
        m_captureTask->m_mode = 4;
        m_captureTask->m_source = temporary;
        m_captureTask->m_replaceExisting = replaceExisting;
        m_captureTask->m_path = path;
        submitCapture(m_captureTask, m_captureThread);
        m_captureNotice.clear();
        return;
    }
    closeCapturePanel();
}

void LumaPlayer::setCaptureOwner(QWindow* owner)
{
    if (!m_capturePanel)
    {
        return;
    }
    QWidget* panel = m_capturePanel->window();
    QWindow* handle = panel->windowHandle();
    if (!handle || handle->transientParent() == owner)
    {
        return;
    }
    handle->setTransientParent(owner);
#ifdef Q_OS_WIN
    // Qt 5.5 只在下次显示时写入原生 owner；已显示的窗口需要立即同步。
    const HWND recorder = reinterpret_cast<HWND>(handle->winId());
    const HWND player = owner ? reinterpret_cast<HWND>(owner->winId()) : nullptr;
    SetWindowLongPtrW(recorder, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(player));
    if (owner && IsWindowVisible(recorder) && !IsIconic(recorder))
    {
        // 单改 owner 不会纠正已发生的遮挡；将录屏窗插入视频正上方，保留其他应用的层级。
        HWND above = GetWindow(player, GW_HWNDPREV);
        if (above != recorder)
        {
            if (above && (GetWindowLongPtrW(above, GWL_EXSTYLE) & WS_EX_TOPMOST))
            {
                above = HWND_TOP;
            }
            SetWindowPos(recorder, above, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        }
    }
    else if (!owner && panel->isVisible() && !panel->isMinimized() && !IsWindowVisible(recorder))
    {
        // 从任务栏最小化时 Windows 可能先隐藏所属窗口，再通知 Qt 状态变化。
        ShowWindow(recorder, SW_SHOWNOACTIVATE);
    }
#else
    // 在窗口管理器重新映射可见顶层窗口时应用新的归属。
    if (panel->isVisible() && !panel->isMinimized())
    {
        const bool old = panel->testAttribute(Qt::WA_ShowWithoutActivating);
        panel->setAttribute(Qt::WA_ShowWithoutActivating);
        panel->hide();
        panel->show();
        panel->setAttribute(Qt::WA_ShowWithoutActivating, old);
    }
#endif
}

void LumaPlayer::closeCapturePanel()
{
    if (m_capturePanel)
    {
        m_capturePanel->closePanel();
    }
}

void LumaPlayer::updateCaptureCountdown()
{
    if (!m_capturePending)
    {
        if (m_captureCountdown)
        {
            m_captureCountdown->hide();
        }
        return;
    }
    if (!m_captureCountdown || m_captureCountdown->parentWidget() != m_capturePanel.data())
    {
        CaptureCountdownLabel* label = new CaptureCountdownLabel(m_capturePanel.data());
        label->setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
            Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus);
        label->setAttribute(Qt::WA_ShowWithoutActivating);
        label->setAttribute(Qt::WA_TranslucentBackground);
        label->setAlignment(Qt::AlignCenter);
        QFont countdown(g_config.m_fontFamily);
        countdown.setPixelSize(g_config.m_captureCountdownFontPixels);
        label->setFont(countdown);
        label->setFixedSize(120, 120);
        m_captureCountdown = label;
    }
    const qint64 remaining = m_captureStartMs - m_elapsedTimer.elapsed();
    const QString text = QString::number(qMax<qint64>(1, (remaining + 999) / 1000));
    if (!m_captureCountdown->isVisible())
    {
        m_captureCountdown->move(m_capturePending->m_countdownArea.center() - m_captureCountdown->rect().center());
        m_captureCountdown->setText(text);
        m_captureCountdown->show();
    }
    else if (m_captureCountdown->text() != text)
    {
        m_captureCountdown->setText(text);
    }
}

void LumaPlayer::paintCapture(QPainter& painter)
{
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