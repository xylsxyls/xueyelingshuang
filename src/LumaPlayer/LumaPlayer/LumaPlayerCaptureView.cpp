#ifdef _MSC_VER
#pragma execution_character_set("utf-8")
#endif
#include "LumaPlayerCaptureView.h"
#include "LumaPlayerCaptureRegion.h"
#include "LumaPlayerButton.h"
#include "Config.h"
#include "CStringManager/CStringManagerAPI.h"
#include "QtControls/ComboBox.h"
#include "QtControls/Label.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QScreen>
#include <QGuiApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QTimer>
#ifdef _WIN32
#include <Windows.h>
#endif

LumaPlayerCaptureParam::LumaPlayerCaptureParam(const std::shared_ptr<LumaPlayerCaptureJob>& devices,
    const std::shared_ptr<LumaPlayerCaptureJob>& job) :
CustomDialogParam(static_cast<DialogType>(CUSTOM_DIALOG_TYPE_BEGIN + 6)),
m_devices(devices),
m_job(job)
{

}

LumaPlayerCaptureView::LumaPlayerCaptureView() :
m_mode(nullptr),
m_screens(nullptr),
m_outputs(nullptr),
m_inputs(nullptr),
m_region(nullptr),
m_status(nullptr),
m_devicesApplied(false)
{

}

bool LumaPlayerCaptureView::initView(const DialogParam& param)
{
    const LumaPlayerCaptureParam* value = dynamic_cast<const LumaPlayerCaptureParam*>(&param);
    if (!value || !value->m_job || !value->m_devices)
    {
        return false;
    }
    m_job = value->m_job;
    m_devices = value->m_devices;
    QPalette colors = palette();
    colors.setColor(QPalette::Window, g_config.m_helpBackground);
    colors.setColor(QPalette::WindowText, g_config.m_textColor);
    setPalette(colors);
    setAutoFillBackground(true);
    QVBoxLayout* layout = new QVBoxLayout(this);
    m_mode = new ComboBox(this);
    m_mode->addItems(QStringList() << g_config.m_captureFullScreen << g_config.m_captureRegion <<
        g_config.m_captureFrame << g_config.m_captureCrop);
    layout->addWidget(m_mode);
    m_screens = new ComboBox(this);
    const QList<QScreen*> screens = QGuiApplication::screens();
    for (int index = 0; index < screens.size(); ++index)
    {
        m_screens->addItem(QString::fromStdWString(CStringManager::Format(g_config.m_captureScreenFormat.toStdWString().c_str(), index + 1, screens[index]->name().toStdWString().c_str())));
        m_screens->setItemData(m_screens->count() - 1, screens[index]->name());
    }
    layout->addWidget(m_screens);
    m_region = new LumaPlayerCaptureRegion(this);
    layout->addWidget(m_region, 1);
    Label* hint = new Label(this);
    hint->setText(g_config.m_captureHint);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    m_outputs = new ComboBox(this);
    m_outputs->addItem(g_config.m_captureEnumerating);
    layout->addWidget(m_outputs);
    m_inputs = new ComboBox(this);
    m_inputs->addItem(g_config.m_captureNoMic);
    layout->addWidget(m_inputs);
    m_status = new Label(this);
    m_status->setWordWrap(true);
    layout->addWidget(m_status);
    QHBoxLayout* buttons = new QHBoxLayout;
    LumaPlayerButton* cancel = new LumaPlayerButton(false, this);
    cancel->setText(g_config.m_captureCancel);
    LumaPlayerButton* start = new LumaPlayerButton(false, this);
    start->setText(g_config.m_captureStart);
    buttons->addStretch();
    buttons->addWidget(cancel);
    buttons->addWidget(start);
    layout->addLayout(buttons);
    // 用户取消只关闭设置窗口；任务尚未提交，无需等待后台。
    connect(cancel, &QPushButton::clicked, this, [this]()
    {
        notifyCloseRequested(IGNORE_BUTTON, 0);
    });
    // 校验并冻结输入；通过后由宿主提交后台任务。
    connect(start, &QPushButton::clicked, this, [this]()
    {
        accept();
    });
    connect(m_mode, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
        // 索引仅触发刷新，当前选项从控件读取，无返回值。
        [this](int)
        {
            updateMode();
        });
    connect(m_screens, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
        // 索引仅触发刷新，当前选项从控件读取，无返回值。
        [this](int)
        {
            updateMode();
        });
    QTimer* timer = new QTimer(this);
    // 只在完成标志发布后读取设备枚举结果，无返回值。
    connect(timer, &QTimer::timeout, this, [this]()
    {
        updateDevices();
    });
    timer->start(g_config.m_captureDevicePollMs);
    updateMode();
    return true;
}

QSize LumaPlayerCaptureView::preferredSize() const
{
    return g_config.m_capturePanelSize;
}

void LumaPlayerCaptureView::updateDevices()
{
    if (m_devicesApplied || !m_devices->m_done.load(std::memory_order_acquire))
    {
        return;
    }
    m_devicesApplied = true;
    m_outputs->clear();
    for (int index = 0; index < m_devices->m_outputs.size(); ++index)
    {
        m_outputs->addItem(g_config.m_captureOutputPrefix + m_devices->m_outputs[index]);
        m_outputs->setItemData(m_outputs->count() - 1, m_devices->m_outputTokens[index]);
    }
    for (int index = 0; index < m_devices->m_inputs.size(); ++index)
    {
        m_inputs->addItem(g_config.m_captureInputPrefix + m_devices->m_inputs[index]);
        m_inputs->setItemData(m_inputs->count() - 1, m_devices->m_inputTokens[index]);
    }
    if (!m_devices->m_success && m_mode->currentIndex() < 2)
    {
        m_status->setText(m_devices->m_error);
    }
}

void LumaPlayerCaptureView::updateMode()
{
    const int mode = m_mode->currentIndex();
    m_screens->setVisible(mode < 2);
    m_outputs->setVisible(mode < 2);
    m_inputs->setVisible(mode < 2);
    m_desktop = QRect();
    if (mode >= 2)
    {
        m_region->setImage(m_job->m_frame, mode == 3);
        m_status->setText(m_job->m_frame.isNull() ? g_config.m_captureNoFrame :
            mode == 3 ? g_config.m_captureCropHint :
            g_config.m_capturePngHint);
        return;
    }
    QScreen* selected = nullptr;
    const QList<QScreen*> screens = QGuiApplication::screens();
    m_screenName = m_screens->itemData(m_screens->currentIndex()).toString();
    for (int index = 0; index < screens.size(); ++index)
    {
        if (screens[index]->name() == m_screenName)
        {
            selected = screens[index];
            break;
        }
    }
    if (!selected)
    {
        m_region->setImage(QImage(), false);
        m_status->setText(g_config.m_captureScreenMissing);
        return;
    }
    const QImage preview = selected->grabWindow(0).toImage();
    m_previewSize = preview.size();
#ifdef _WIN32
    DEVMODEW display = {};
    display.dmSize = sizeof(display);
    if (EnumDisplaySettingsW(reinterpret_cast<const wchar_t*>(m_screenName.utf16()), ENUM_CURRENT_SETTINGS, &display))
    {
        m_desktop = QRect(display.dmPosition.x, display.dmPosition.y, display.dmPelsWidth, display.dmPelsHeight);
    }
#else
    m_desktop = selected->geometry();
#endif
    m_region->setImage(preview, mode == 1);
    m_status->setText(g_config.m_captureCountdownHint);
}

void LumaPlayerCaptureView::accept()
{
    updateDevices();
    const int mode = m_mode->currentIndex();
    const QRect area = m_region->selection();
    if ((mode == 2 ? m_job->m_frame.isNull() : area.isEmpty()) || (mode < 2 && (m_desktop.isEmpty() || m_outputs->currentIndex() < 0 ||
        !m_devicesApplied || !m_devices->m_success)))
    {
        m_status->setText(g_config.m_captureInvalid);
        return;
    }
    const bool screenshot = mode == 2;
    // 录屏先写临时成品，用户停止后再选择保存位置。
    if (mode >= 2)
    {
        const QString extension = screenshot ? QStringLiteral(".png") : QStringLiteral(".mp4");
        QString path = QFileDialog::getSaveFileName(this, g_config.m_captureSaveTitle,
            g_config.m_captureDefaultName + extension,
            screenshot ? g_config.m_capturePngFilter : g_config.m_captureMp4Filter, nullptr, QFileDialog::DontConfirmOverwrite);
        if (path.isEmpty())
        {
            return;
        }
        if (!path.endsWith(extension, Qt::CaseInsensitive))
        {
            path += extension;
        }
        if (QFileInfo::exists(path))
        {
            m_status->setText(g_config.m_captureExists);
            return;
        }
        m_job->m_path = path;
    }
    m_job->m_mode = screenshot ? 1 : mode == 3 ? 2 : 3;
    if (mode < 2)
    {
        // 预览像素可能受DPI缩放，按真实显示模式映射到物理采集坐标。
        QScreen* selected = nullptr;
        const QList<QScreen*> screens = QGuiApplication::screens();
        for (int index = 0; index < screens.size(); ++index)
        {
            if (screens[index]->name() == m_screenName)
            {
                selected = screens[index];
            }
        }
        if (!selected)
        {
            m_status->setText(g_config.m_captureScreenMissing);
            return;
        }
#ifdef _WIN32
        DEVMODEW currentDisplay = {};
        currentDisplay.dmSize = sizeof(currentDisplay);
        if (!EnumDisplaySettingsW(reinterpret_cast<const wchar_t*>(m_screenName.utf16()), ENUM_CURRENT_SETTINGS, &currentDisplay) ||
            m_desktop != QRect(currentDisplay.dmPosition.x, currentDisplay.dmPosition.y,
                currentDisplay.dmPelsWidth, currentDisplay.dmPelsHeight))
        {
            m_status->setText(g_config.m_captureScreenChanged);
            return;
        }
#endif
        const QSize previewSize = m_previewSize;
        if (previewSize.isEmpty())
        {
            m_status->setText(g_config.m_captureScreenDenied);
            return;
        }
        const int x = static_cast<int>(static_cast<qint64>(area.x()) * m_desktop.width() / previewSize.width());
        const int y = static_cast<int>(static_cast<qint64>(area.y()) * m_desktop.height() / previewSize.height());
        const int width = (static_cast<int>(static_cast<qint64>(area.width()) * m_desktop.width() / previewSize.width())) & ~1;
        const int height = (static_cast<int>(static_cast<qint64>(area.height()) * m_desktop.height() / previewSize.height())) & ~1;
        if (width < 2 || height < 2 || width > 16384 || height > 16384 ||
            static_cast<qint64>(width) * height > 67108864)
        {
            m_status->setText(g_config.m_captureInvalid);
            return;
        }
        m_job->m_screen = QRect(m_desktop.topLeft() + QPoint(x, y), QSize(width, height));
        m_job->m_outputToken = m_outputs->itemData(m_outputs->currentIndex()).toByteArray();
        m_job->m_inputToken = m_inputs->itemData(m_inputs->currentIndex()).toByteArray();
    }
    else if (mode == 3)
    {
        m_job->m_crop.m_x = area.x();
        m_job->m_crop.m_y = area.y();
        m_job->m_crop.m_width = area.width();
        m_job->m_crop.m_height = area.height();
    }
    notifyCloseRequested(ACCEPT_BUTTON, 0);
}

CustomViewBase* LumaPlayerCaptureFactory::createView(const DialogParam& param)
{
    return dynamic_cast<const LumaPlayerCaptureParam*>(&param) ? new LumaPlayerCaptureView() : nullptr;
}

void LumaPlayerCaptureFactory::destroy(CustomViewFactory* factory)
{
    delete factory;
}