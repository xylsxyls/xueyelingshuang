#include "PdfReaderTitleBar.h"
#include "PdfReaderAccountUiHelper.h"
#include "PdfReaderControlHelper.h"
#include "PdfReaderIconHelper.h"
#include "QtControls/Label.h"
#include "QtControls/PushButton.h"
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QResizeEvent>
#include <QFontMetrics>
#include <algorithm>
#include "CStringManager/CStringManagerAPI.h"

PdfReaderTitleBar::PdfReaderTitleBar(QWidget* parent, PdfReaderAccountBridge* account,
                                     const std::function<void()>& login, const std::function<void()>& recharge) :
Widget(parent), m_account(account), m_title(nullptr), m_login(nullptr), m_maximize(nullptr), m_dragging(false)
{
    setObjectName(QStringLiteral("pdfTitleBar"));
    setFixedHeight(g_config.m_mainTitleHeight);
    setBackgroundColor(g_config.m_titleBackground);
    QHBoxLayout* layout = new QHBoxLayout(this);
    layout->setContentsMargins(g_config.m_dialogSpacing, 0, 0, 0);
    layout->setSpacing(g_config.m_mainFrameWidth);
    Label* icon = new Label(this);
    icon->setPixmap(
        PdfReaderIconHelper::applicationIcon().pixmap(g_config.m_titleCloseIconSize, g_config.m_titleCloseIconSize));
    icon->setAttribute(Qt::WA_TransparentForMouseEvents);
    layout->addWidget(icon);
    m_title = new Label(this);
    m_title->setTextFormat(Qt::PlainText);
    m_title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_title->setAttribute(Qt::WA_TransparentForMouseEvents);
    layout->addWidget(m_title, 1);
    m_login = new PushButton(this);
    m_login->setObjectName(QStringLiteral("accountEntry"));
    PdfReaderControlHelper::configureButton(m_login);
    m_login->setFixedSize(g_config.m_titleActionWidth, g_config.m_buttonSize.height());
    connect(m_login, &QPushButton::clicked, this, [login]() { login(); });
    layout->addWidget(m_login);
    PushButton* charge = new PushButton(this);
    charge->setObjectName(QStringLiteral("vipEntry"));
    charge->setText(g_config.m_rechargeEntryText);
    PdfReaderControlHelper::configureButton(charge);
    charge->setBkgColor(g_config.m_vipButtonColor, g_config.m_buttonHover, g_config.m_buttonPressed,
                        g_config.m_buttonDisabled);
    charge->setFixedSize(g_config.m_titleActionWidth, g_config.m_buttonSize.height());
    connect(charge, &QPushButton::clicked, this, [recharge]() { recharge(); });
    layout->addWidget(charge);
    PushButton* minimize = new PushButton(this);
    m_maximize = new PushButton(this);
    PushButton* close = new PushButton(this);
    const QList<PushButton*> buttons = QList<PushButton*>() << minimize << m_maximize << close;
    for (PushButton* button : buttons)
    {
        PdfReaderControlHelper::configureButton(button);
        button->setFixedSize(g_config.m_captionButtonWidth, g_config.m_mainTitleHeight);
        button->setBkgColor(Qt::transparent, g_config.m_titleCloseHover, g_config.m_titleClosePressed, Qt::transparent);
        button->setFontColor(g_config.m_titleTextColor, g_config.m_titleTextColor, g_config.m_titleTextColor,
                             g_config.m_titleTextColor);
        layout->addWidget(button);
    }
    minimize->setText(g_config.m_minimizeText);
    m_maximize->setText(g_config.m_maximizeText);
    close->setText(g_config.m_closeWindowText);
    close->setObjectName(QStringLiteral("mainCloseButton"));
    connect(minimize, &QPushButton::clicked, this, [this]() { window()->showMinimized(); });
    connect(m_maximize, &QPushButton::clicked, this, [this]() { toggleMaximized(); });
    connect(close, &QPushButton::clicked, this, [this]() { window()->close(); });
    connect(&m_timer, &QTimer::timeout, this, [this]() { refresh(); });
    m_timer.start(g_config.m_accountUiRefreshMs);
    connect(parent, &QWidget::windowTitleChanged, this, [this](const QString&) { refresh(); });
    refresh();
}

void PdfReaderTitleBar::refresh()
{
    m_title->setText(m_title->fontMetrics().elidedText(window()->windowTitle(), Qt::ElideRight, m_title->width()));
    QString text = g_config.m_loginEntryText;
    if (m_account)
    {
        const PdfReaderCoreAccountSnapshot state = m_account->snapshot();
        if (state.m_authenticated)
        {
            const QString suffix = QString::fromStdWString(
                CStringManager::Format(g_config.m_titleVipFormat.toStdWString().c_str(), state.m_vipLevel));
            const int available =
                (std::max)(0, m_login->width() - g_config.m_dialogSpacing - m_login->fontMetrics().width(suffix));
            text =
                m_login->fontMetrics().elidedText(QString::fromUtf8(state.m_login), Qt::ElideRight, available) + suffix;
            m_login->setToolTip(PdfReaderAccountUiHelper::identity(state));
        }
        else
        {
            m_login->setToolTip(g_config.m_accountInvalidText);
        }
    }
    m_login->setText(text);
}

void PdfReaderTitleBar::resizeEvent(QResizeEvent* event)
{
    Widget::resizeEvent(event);
    refresh();
}

void PdfReaderTitleBar::toggleMaximized()
{
    if (window()->isMaximized())
    {
        window()->showNormal();
    }
    else
    {
        window()->showMaximized();
    }
}

void PdfReaderTitleBar::mousePressEvent(QMouseEvent* event)
{
    m_dragging = event->button() == Qt::LeftButton;
    if (m_dragging)
    {
        m_dragOffset = event->globalPos() - window()->frameGeometry().topLeft();
    }
    Widget::mousePressEvent(event);
}

void PdfReaderTitleBar::mouseMoveEvent(QMouseEvent* event)
{
    if (m_dragging && (event->buttons() & Qt::LeftButton) && !window()->isMaximized())
    {
        window()->move(event->globalPos() - m_dragOffset);
    }
    Widget::mouseMoveEvent(event);
}

void PdfReaderTitleBar::mouseReleaseEvent(QMouseEvent* event)
{
    m_dragging = false;
    Widget::mouseReleaseEvent(event);
}

void PdfReaderTitleBar::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton)
    {
        m_dragging = false;
        toggleMaximized();
    }
    Widget::mouseDoubleClickEvent(event);
}