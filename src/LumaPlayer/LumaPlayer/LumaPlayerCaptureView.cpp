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
#include <QPainter>
#include <QMouseEvent>
#include <QAbstractItemView>
#include <QSignalBlocker>
#include "QtControls/DialogBase.h"
#ifdef _WIN32
#include <Windows.h>
#endif


namespace
{
/** 使用播放器字体，像素字号与录制面板设计尺寸对应。 */
QFont captureFont(int pixels)
{
    QFont font(g_config.m_fontFamily);
    font.setPixelSize(pixels);
    return font;
}

/** 录制设置的系统风格下拉框；项目选择和键盘操作复用ComboBox。 */
class CaptureCombo : public ComboBox
{
public:
    /** 初始化列表及面板配色。 */
    explicit CaptureCombo(QWidget* parent) : ComboBox(parent)
    {
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        setFixedHeight(41);
        setListFontFace(g_config.m_fontFamily);
        setListFontSize(19);
        setListBackgroundColor(QColor(42, 47, 58));
        setListItemBackgroundColor(QColor(42, 47, 58), QColor(44, 89, 157));
        setListItemHeight(36);
        QPalette colors = palette();
        colors.setColor(QPalette::Text, Qt::white);
        colors.setColor(QPalette::WindowText, Qt::white);
        view()->setPalette(colors);
    }

protected:
    /** 收起时绘制设备名称和向下箭头，过长名称从右侧省略。 */
    virtual void paintEvent(QPaintEvent*)
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setBrush(underMouse() ? QColor(49, 54, 66) : QColor(41, 45, 55));
        p.setPen(QColor(70, 75, 87));
        p.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 8, 8);
        p.setFont(captureFont(20));
        p.setPen(Qt::white);
        const QRect area = rect().adjusted(14, 0, -38, 0);
        p.drawText(area, Qt::AlignVCenter | Qt::AlignLeft, p.fontMetrics().elidedText(currentText(), Qt::ElideRight, area.width()));
        const int x = width() - 20;
        const int y = height() / 2;
        p.setPen(QPen(Qt::white, 2, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(x - 6, y - 3, x, y + 3);
        p.drawLine(x, y + 3, x + 6, y - 3);
    }
};

/** 录屏面板的分段、主次和图标按钮，按键行为沿用QtControls。 */
class CaptureButton : public LumaPlayerButton
{
public:
    enum Style
    {
        SegmentLeft, // 全屏选项
        SegmentRight, // 区域选项
        Primary, // 确认操作
        Secondary, // 次要操作
        Add, // 增加麦克风
        Close // 关闭面板
    };
    /** 指定按钮的语义和样式。 */
    CaptureButton(const QString& caption, Style style, QWidget* parent) :
    LumaPlayerButton(false, parent),
    m_style(style)
    {
        setText(caption);
        setCursor(Qt::PointingHandCursor);
        setCheckable(style == SegmentLeft || style == SegmentRight);
    }

protected:
    /** 根据当前选择和交互状态绘制等大点击区域。 */
    virtual void paintEvent(QPaintEvent*)
    {
        const bool icon = m_style == Add || m_style == Close;
        QColor fill = property("stoppingRecording").toBool() ? g_config.m_captureActiveColor :
            isChecked() || m_style == Primary ? QColor(0, 96, 255) :
            m_style == Secondary ? QColor(53, 59, 73) : QColor(42, 47, 57);
        if (underMouse() || hasFocus())
        {
            fill = fill.lighter(115);
        }
        if (isDown())
        {
            fill = fill.darker(118);
        }
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (!icon || underMouse() || isDown() || hasFocus())
        {
            const bool segment = m_style == SegmentLeft || m_style == SegmentRight;
            QRectF shape = QRectF(rect()).adjusted(.5, .5, -.5, -.5);
            if (segment && !isChecked())
            {
                shape.adjust(m_style == SegmentRight ? -8 : 0, 0, m_style == SegmentLeft ? 8 : 0, 0);
            }
            p.setPen(segment && !isChecked() ? QColor(64, 70, 82) : fill);
            p.setBrush(fill);
            p.drawRoundedRect(shape, icon ? 5 : 8, icon ? 5 : 8);
        }
        p.setPen(Qt::white);
        if (m_style == Close)
        {
            const QPoint mid = rect().center();
            p.setPen(QPen(Qt::white, 1.6));
            p.drawLine(mid - QPoint(7, 7), mid + QPoint(7, 7));
            p.drawLine(mid + QPoint(-7, 7), mid + QPoint(7, -7));
            return;
        }
        p.setFont(captureFont(m_style == Primary ? 26 : m_style == Add ? 16 : 22));
        p.drawText(rect(), Qt::AlignCenter, text());
    }

private:
    Style m_style; // 绘制样式
};

/** 行标签沿用播放器字体，留出一致的左边距。 */
Label* caption(const QString& text, QWidget* parent)
{
    Label* label = new Label(parent);
    label->setText(text);
    label->setTextColor(Qt::white);
    label->setFont(captureFont(21));
    return label;
}
}

LumaPlayerCaptureParam::LumaPlayerCaptureParam(const std::shared_ptr<LumaPlayerCaptureJob>& devices,
    const std::shared_ptr<LumaPlayerCaptureJob>& job, int initialMode) :
CustomDialogParam(typeForMode(initialMode)),
m_initialMode(initialMode),
m_devices(devices),
m_job(job)
{
    m_hasShadow = true;
    m_shadowSize = 2;
}

DialogType LumaPlayerCaptureParam::typeForMode(int initialMode)
{
    return static_cast<DialogType>(CUSTOM_DIALOG_TYPE_BEGIN + (initialMode < 2 ? 6 : 7));
}

LumaPlayerCaptureView::LumaPlayerCaptureView() :
m_mode(0),
m_screens(nullptr),
m_monitorRow(nullptr),
m_outputs(nullptr),
m_primary(nullptr),
m_cancel(nullptr),
m_recording(false),
m_count(1),
m_title(nullptr),
m_dragging(false),
m_positioned(false),
m_outline(nullptr),
m_region(nullptr),
m_status(nullptr),
m_devicesApplied(false)
{
}

bool LumaPlayerCaptureView::initView(const DialogParam& param)
{
    const LumaPlayerCaptureParam* value = dynamic_cast<const LumaPlayerCaptureParam*>(&param);
    if (!value || !value->m_job || (value->m_initialMode < 2 && !value->m_devices))
    {
        return false;
    }
    m_job = value->m_job;
    m_devices = value->m_devices;
    m_startRecording = value->m_startRecording;
    m_mode = value->m_initialMode;
    DialogBase* dialog = qobject_cast<DialogBase*>(window());
    if (!dialog)
    {
        return false;
    }
    dialog->setWindowBorderEnabled(false);
    dialog->setWindowShadow(param.m_hasShadow, param.m_shadowSize);
    window()->installEventFilter(this);
    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(22, 1, 22, 18);
    layout->setSpacing(0);
    m_title = new QWidget(this);
    m_title->setFixedHeight(43);
    m_title->installEventFilter(this);
    QHBoxLayout* titleRow = new QHBoxLayout(m_title);
    titleRow->setContentsMargins(0, 0, 0, 0);
    titleRow->addSpacing(32);
    Label* title = caption(param.m_title, m_title);
    title->setAlignment(Qt::AlignCenter);
    title->setAttribute(Qt::WA_TransparentForMouseEvents);
    titleRow->addWidget(title, 1);
    CaptureButton* close = new CaptureButton(QString(), CaptureButton::Close, m_title);
    close->setFixedSize(32, 32);
    close->setFocusPolicy(Qt::ClickFocus);
    close->setAccessibleName(g_config.m_closeText);
    titleRow->addWidget(close);
    layout->addWidget(m_title);
    layout->addSpacing(14);
    if (m_mode < 2)
    {
        QHBoxLayout* modes = new QHBoxLayout;
        modes->setSpacing(0);
        for (int i = 0; i < 2; ++i)
        {
            m_modes[i] = new CaptureButton(i ? g_config.m_captureRegion : g_config.m_captureFullScreen,
                i ? CaptureButton::SegmentRight : CaptureButton::SegmentLeft, this);
            m_modes[i]->setFixedHeight(49);
            modes->addWidget(m_modes[i], 1);
            connect(m_modes[i], &QPushButton::clicked, this, [this, i]()
            {
                m_mode = i;
                updateMode();
            });
        }
        layout->addLayout(modes);
        layout->addSpacing(15);
        for (int i = 0; i < 5; ++i)
        {
            QWidget* row = new QWidget(this);
            row->setFixedHeight(51);
            QHBoxLayout* line = new QHBoxLayout(row);
            line->setContentsMargins(3, 0, 0, 10);
            line->setSpacing(0);
            Label* label = caption(i == 0 ? QStringLiteral("显示器") : i == 1 ?
                QStringLiteral("系统声音") : QStringLiteral("麦克风"), row);
            QWidget* labelBox = new QWidget(row);
            labelBox->setObjectName(QStringLiteral("captureLabelColumn"));
            QHBoxLayout* labels = new QHBoxLayout(labelBox);
            labels->setContentsMargins(0, 0, 0, 0);
            labels->setSpacing(2);
            labels->addWidget(label);
            if (i >= 2)
            {
                const int index = i - 2;
                m_inputLabels[index] = label;
                m_inputRows[index] = row;
                const QSize adjustSize(20, 22);
                m_remove[index] = new CaptureButton(QStringLiteral("−"), CaptureButton::Add, labelBox);
                m_remove[index]->setFixedSize(adjustSize);
                m_remove[index]->setAccessibleName(QStringLiteral("移除麦克风"));
                labels->addWidget(m_remove[index]);
                connect(m_remove[index], &QPushButton::clicked, this, [this, index]()
                {
                    if (!m_recording && index > 0 && index < m_count)
                    {
                        --m_count;
                        updateMicrophones(nullptr, index);
                    }
                });
                m_add[index] = new CaptureButton(QStringLiteral("+"), CaptureButton::Add, labelBox);
                m_add[index]->setAccessibleName(QStringLiteral("增加麦克风"));
                m_add[index]->setFixedSize(adjustSize);
                labels->addWidget(m_add[index]);
                connect(m_add[index], &QPushButton::clicked, this, [this, index]()
                {
                    if (m_count == index + 1 && m_count < 3)
                    {
                        ++m_count;
                        updateMicrophones();
                    }
                });
            }
            labels->addStretch();
            line->addWidget(labelBox);
            ComboBox* combo = new CaptureCombo(row);
            line->addWidget(combo, 1);
            layout->addWidget(row);
            if (i == 0)
            {
                m_monitorRow = row;
                m_screens = combo;
            }
            else if (i == 1)
            {
                m_outputs = combo;
                combo->addItem(g_config.m_captureEnumerating);
            }
            else
            {
                m_inputs[i - 2] = combo;
                combo->addItem(g_config.m_captureNoMic);
                connect(combo, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
                    [this, combo](int) { updateMicrophones(combo); });
            }
        }
        m_outline = new LumaPlayerDesktopRegion(this);
        connect(m_screens, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
            [this](int) { updateMode(); });
        connect(qApp, &QGuiApplication::screenAdded, this, [this](QScreen*) { updateScreens(); });
        connect(qApp, &QGuiApplication::screenRemoved, this, [this](QScreen*) { updateScreens(); });
    }
    else
    {
        m_region = new LumaPlayerCaptureRegion(this);
        m_region->setImage(m_job->m_frame, m_mode == 3);
        layout->addWidget(m_region, 1);
    }
    m_status = caption(QString(), this);
    m_status->setWordWrap(true);
    m_status->hide();
    layout->addWidget(m_status);
    layout->addStretch();
    layout->addSpacing(12);
    QHBoxLayout* buttons = new QHBoxLayout;
    buttons->setSpacing(14);
    CaptureButton* cancel = new CaptureButton(g_config.m_captureCancel, CaptureButton::Secondary, this);
    cancel->setFixedSize(106, 58);
    CaptureButton* start = new CaptureButton(m_mode < 2 ? g_config.m_captureStart :
        QStringLiteral("保存"), CaptureButton::Primary, this);
    start->setFixedHeight(58);
    m_primary = start;
    m_cancel = cancel;
    buttons->addWidget(cancel);
    buttons->addWidget(start, 1);
    layout->addLayout(buttons);
    connect(close, &QPushButton::clicked, this, [this]() { notifyCloseRequested(IGNORE_BUTTON, 0); });
    connect(cancel, &QPushButton::clicked, this, [this]() { notifyCloseRequested(IGNORE_BUTTON, 0); });
    connect(start, &QPushButton::clicked, this, [this]()
    {
        if (m_recording)
        {
            requestRecordingStop();
            return;
        }
        accept();
    });
    if (m_mode < 2)
    {
        updateScreens();
        QTimer* timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, [this, timer]()
        {
            updateDevices();
            if (m_devicesApplied)
            {
                timer->stop();
            }
        });
        timer->start(g_config.m_captureDevicePollMs);
        updateDevices();
    }
    else
    {
        setStatus(m_job->m_frame.isNull() ? g_config.m_captureNoFrame :
            m_mode == 3 ? g_config.m_captureCropHint : g_config.m_capturePngHint);
    }
    fitPanel();
    if (m_mode < 2 && value->m_panelReady)
    {
        value->m_panelReady(this);
    }
    return true;
}

QSize LumaPlayerCaptureView::preferredSize() const
{
    if (m_mode >= 2)
    {
        return g_config.m_capturePanelSize;
    }
    return QSize(444, 318 + 51 * (m_count - 1 + (m_monitorRow && !m_monitorRow->isHidden() ? 1 : 0)) +
        (m_status && !m_status->isHidden() ? m_status->heightForWidth(400) + 6 : 0));
}

QSize LumaPlayerCaptureView::minimumViewSize() const
{
    return preferredSize();
}

void LumaPlayerCaptureView::fitPanel()
{
    window()->setFixedSize(preferredSize());
}

void LumaPlayerCaptureView::setStatus(const QString& message)
{
    m_status->setText(message);
    m_status->setVisible(!message.isEmpty());
    fitPanel();
}

void LumaPlayerCaptureView::updateDevices()
{
    if (m_devicesApplied || !m_devices->m_done.load(std::memory_order_acquire))
    {
        return;
    }
    m_devicesApplied = true;
    m_outputs->clear();
    m_outputs->addItem(g_config.m_captureNoMic);
    for (int index = 0; index < m_devices->m_outputs.size(); ++index)
    {
        m_outputs->addItem(m_devices->m_outputs[index]);
        m_outputs->setItemData(m_outputs->count() - 1, m_devices->m_outputTokens[index]);
    }
    m_outputs->setCurrentIndex(m_outputs->count() > 1 ? 1 : 0);
    updateMicrophones();
    setStatus(m_devices->m_success ? QString() : m_devices->m_error);
}

void LumaPlayerCaptureView::updateMicrophones(ComboBox* changed, int removed)
{
    QList<QByteArray> chosen;
    for (int i = 0; i < 3; ++i)
    {
        chosen.append(m_inputs[i]->currentData().toByteArray());
    }
    if (removed >= 0)
    {
        chosen.removeAt(removed);
        chosen.append(QByteArray());
    }
    for (int i = 0; i < 3; ++i)
    {
        ComboBox* combo = m_inputs[i];
        // 保留正在分发选择事件的模型，只更新其他行的可选设备。
        if (combo != changed)
        {
            QSignalBlocker block(combo);
            combo->clear();
            combo->addItem(g_config.m_captureNoMic);
            if (m_devicesApplied)
            {
                for (int j = 0; j < m_devices->m_inputTokens.size(); ++j)
                {
                    const QByteArray& token = m_devices->m_inputTokens[j];
                    if ((chosen.contains(token) && chosen[i] != token) || token.isEmpty() || combo->findData(token) >= 0)
                    {
                        continue;
                    }
                    combo->addItem(m_devices->m_inputs[j]);
                    combo->setItemData(combo->count() - 1, token);
                }
            }
            combo->setCurrentIndex(qMax(0, combo->findData(chosen[i])));
        }
        m_inputLabels[i]->setText(m_count == 1 ? QStringLiteral("麦克风") :
            QStringLiteral("麦克风%1").arg(i + 1));
        m_inputRows[i]->setVisible(i < m_count);
        m_remove[i]->setVisible(i > 0 && i < m_count);
        m_add[i]->setVisible(i == m_count - 1 && m_count < 3 && combo->currentIndex() > 0 && combo->count() > 2);
    }
    const bool wider = m_count > 1 || !m_add[0]->isHidden() || !m_monitorRow->isHidden();
    const QList<QWidget*> columns = findChildren<QWidget*>(QStringLiteral("captureLabelColumn"));
    for (int i = 0; i < columns.size(); ++i)
    {
        columns[i]->setFixedWidth(wider ? 130 : 115);
    }
    fitPanel();
}

void LumaPlayerCaptureView::updateScreens()
{
    const QString previous = m_screens->currentData().toString();
    const QList<QScreen*> screens = QGuiApplication::screens();
    QSignalBlocker block(m_screens);
    m_screens->clear();
    for (int i = 0; i < screens.size(); ++i)
    {
        connect(screens[i], &QScreen::geometryChanged, this, &LumaPlayerCaptureView::updateMode, Qt::UniqueConnection);
        m_screens->addItem(QStringLiteral("显示器 %1").arg(i + 1));
        m_screens->setItemData(i, screens[i]->name());
    }
    m_screens->setCurrentIndex(qMax(0, m_screens->findData(previous)));
    m_monitorRow->setVisible(screens.size() > 1);
    updateMode();
    updateMicrophones();
}

void LumaPlayerCaptureView::updateMode()
{
    if (m_recording)
    {
        return;
    }
    m_modes[0]->setChecked(m_mode == 0);
    m_modes[1]->setChecked(m_mode == 1);
    m_screenName = m_screens->currentData().toString();
    const QList<QScreen*> screens = QGuiApplication::screens();
    const int index = m_screens->currentIndex();
    m_logical = QRect();
    m_desktop = QRect();
    if (index >= 0 && index < screens.size() && screens[index]->name() == m_screenName)
    {
        m_logical = screens[index]->geometry();
#ifdef _WIN32
        DEVMODEW display = {};
        display.dmSize = sizeof(display);
        if (EnumDisplaySettingsW(reinterpret_cast<const wchar_t*>(m_screenName.utf16()), ENUM_CURRENT_SETTINGS, &display))
        {
            m_desktop = QRect(display.dmPosition.x, display.dmPosition.y, display.dmPelsWidth, display.dmPelsHeight);
        }
#else
        m_desktop = m_logical;
#endif
    }
    if (m_mode == 1 && !m_desktop.isEmpty())
    {
        m_outline->edit(m_logical, m_desktop.size());
    }
    else
    {
        m_outline->hide();
    }
}

void LumaPlayerCaptureView::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.fillRect(rect(), g_config.m_helpBackground);
    p.fillRect(QRect(0, 0, width(), 43), g_config.m_overlayColor);
    p.setPen(QColor(61, 65, 74));
    p.drawLine(0, 43, width() - 1, 43);
}

bool LumaPlayerCaptureView::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == window() && event->type() == QEvent::Close && m_recording)
    {
        requestRecordingStop();
        event->ignore();
        return true;
    }
    if (watched == window() && m_outline && !m_positioned && event->type() == QEvent::Show && !m_logical.isEmpty())
    {
        // 面板初始位于桌面下方，用户可独立拖动，切换模式保留位置。
        QScreen* screen = QGuiApplication::screens().value(m_screens->currentIndex());
        if (!screen)
        {
            return CustomViewBase::eventFilter(watched, event);
        }
        m_positioned = true;
        const QRect available = screen->availableGeometry();
        const int y = qMax(available.top(), available.bottom() - window()->height() - available.height() / 12);
        window()->move(available.center().x() - window()->width() / 2, y);
    }
    if (watched == window() && m_outline && m_outline->isVisible() &&
        (event->type() == QEvent::Move || event->type() == QEvent::Resize))
    {
        m_outline->updateMask();
    }
    if (watched == m_title)
    {
        if (event->type() == QEvent::MouseButtonPress)
        {
            QMouseEvent* mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() == Qt::LeftButton)
            {
                m_dragOffset = mouse->globalPos() - window()->pos();
                m_dragging = true;
                return true;
            }
        }
        if (event->type() == QEvent::MouseMove && m_dragging)
        {
            window()->move(static_cast<QMouseEvent*>(event)->globalPos() - m_dragOffset);
            return true;
        }
        if (event->type() == QEvent::MouseButtonRelease)
        {
            m_dragging = false;
        }
    }
    return CustomViewBase::eventFilter(watched, event);
}

void LumaPlayerCaptureView::accept()
{
    const int mode = m_mode;
    if (mode < 2)
    {
        updateDevices();
    }
    const QRect area = mode >= 2 ? m_region->selection() : mode == 1 ?
        m_outline->selection() : QRect(QPoint(0, 0), m_logical.size());
    if ((mode == 2 ? m_job->m_frame.isNull() : area.isEmpty()) ||
        (mode < 2 && (m_desktop.isEmpty() || !m_devicesApplied)))
    {
        setStatus(mode < 2 && !m_devicesApplied ? g_config.m_captureEnumerating : g_config.m_captureInvalid);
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
            setStatus(g_config.m_captureExists);
            return;
        }
        m_job->m_path = path;
    }
    m_job->m_mode = screenshot ? 1 : mode == 3 ? 2 : 3;
    if (mode < 2)
    {
        // 桌面选区使用逻辑坐标，按真实显示模式映射到物理采集坐标。
        QScreen* selected = nullptr;
        const QList<QScreen*> screens = QGuiApplication::screens();
        for (int index = 0; index < screens.size(); ++index)
        {
            if (screens[index]->name() == m_screenName)
            {
                selected = screens[index];
            }
        }
        if (!selected || selected->geometry() != m_logical)
        {
            setStatus(g_config.m_captureScreenMissing);
            return;
        }
#ifdef _WIN32
        DEVMODEW currentDisplay = {};
        currentDisplay.dmSize = sizeof(currentDisplay);
        if (!EnumDisplaySettingsW(reinterpret_cast<const wchar_t*>(m_screenName.utf16()), ENUM_CURRENT_SETTINGS, &currentDisplay) ||
            m_desktop != QRect(currentDisplay.dmPosition.x, currentDisplay.dmPosition.y,
                currentDisplay.dmPelsWidth, currentDisplay.dmPelsHeight))
        {
            setStatus(g_config.m_captureScreenChanged);
            return;
        }
#endif
        const QSize previewSize = m_logical.size();
        if (previewSize.isEmpty())
        {
            setStatus(g_config.m_captureScreenDenied);
            return;
        }
        const int x = static_cast<int>(static_cast<qint64>(area.x()) * m_desktop.width() / previewSize.width());
        const int y = static_cast<int>(static_cast<qint64>(area.y()) * m_desktop.height() / previewSize.height());
        const int width = (static_cast<int>(static_cast<qint64>(area.width()) * m_desktop.width() / previewSize.width())) & ~1;
        const int height = (static_cast<int>(static_cast<qint64>(area.height()) * m_desktop.height() / previewSize.height())) & ~1;
        if (width < 2 || height < 2 || width > 16384 || height > 16384 ||
            static_cast<qint64>(width) * height > 67108864)
        {
            setStatus(g_config.m_captureInvalid);
            return;
        }
        m_job->m_screen = QRect(m_desktop.topLeft() + QPoint(x, y), QSize(width, height));
        m_job->m_outputToken = m_outputs->itemData(m_outputs->currentIndex()).toByteArray();
        m_job->m_countdownArea = area.translated(m_logical.topLeft());
        m_job->m_microphones.clear();
        for (int index = 0; index < m_count; ++index)
        {
            const QByteArray token = m_inputs[index]->currentData().toByteArray();
            if (!token.isEmpty())
            {
                m_job->m_microphones.append(token);
            }
        }
        if (!m_startRecording || !m_startRecording(this, m_job))
        {
            setStatus(g_config.m_captureSubmitFailed);
            return;
        }
        setRecordingControls(true);
        return;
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

void LumaPlayerCaptureView::setRecordingControls(bool recording)
{
    m_recording = recording;
    m_screens->setEnabled(!recording);
    m_outputs->setEnabled(!recording);
    for (int index = 0; index < 3; ++index)
    {
        m_inputRows[index]->setEnabled(!recording);
    }
    m_modes[0]->setEnabled(!recording);
    m_modes[1]->setEnabled(!recording);
    m_cancel->setEnabled(!recording);
    m_primary->setEnabled(true);
    m_primary->setProperty("stoppingRecording", recording);
    m_primary->setText(recording ? QStringLiteral("停止录制") : g_config.m_captureStart);
    m_primary->update();
    setStatus(QString());
    if (recording)
    {
        m_outline->hide();
    }
    else
    {
        updateMode();
    }
}

void LumaPlayerCaptureView::prepareNextRecording(const QString& warning)
{
    m_job.reset(new LumaPlayerCaptureJob());
    setRecordingControls(false);
    setStatus(warning);
}

void LumaPlayerCaptureView::requestRecordingStop()
{
    m_primary->setEnabled(false);
    m_primary->setText(g_config.m_captureEnding);
    m_job->stopTask();
}

void LumaPlayerCaptureView::showRecordingError(const QString& message)
{
    m_recording = false;
    m_primary->hide();
    m_cancel->setText(g_config.m_closeText);
    m_cancel->setEnabled(true);
    setStatus(message);
}

void LumaPlayerCaptureView::closePanel()
{
    m_recording = false;
    notifyCloseRequested(IGNORE_BUTTON, 0);
}

CustomViewBase* LumaPlayerCaptureFactory::createView(const DialogParam& param)
{
    return dynamic_cast<const LumaPlayerCaptureParam*>(&param) ? new LumaPlayerCaptureView() : nullptr;
}

void LumaPlayerCaptureFactory::destroy(CustomViewFactory* factory)
{
    delete factory;
}