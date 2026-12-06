#ifdef _MSC_VER
#pragma execution_character_set("utf-8")
#endif
#include "LumaPlayerAccountView.h"
#include "Config.h"
#include "LumaPlayerButton.h"
#include "CorrespondParam/CorrespondParamAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "QtControls/Label.h"
#include "QtControls/LineEdit.h"
#include "QtControls/DialogBase.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPainter>
#include <QEvent>
#include <QWindow>
#include <algorithm>

LumaPlayerAccountParam::LumaPlayerAccountParam(const std::shared_ptr<LumaPlayerAccountTask>& task, bool recharge) :
CustomDialogParam(static_cast<DialogType>(CUSTOM_DIALOG_TYPE_BEGIN + (recharge ? 5 : 4))),
m_task(task), m_recharge(recharge)
{

}

LumaPlayerAccountView::LumaPlayerAccountView(const std::shared_ptr<LumaPlayerAccountTask>& task, bool recharge) :
m_task(task), m_identity(nullptr), m_status(nullptr), m_question(nullptr), m_login(nullptr), m_password(nullptr),
m_answer(nullptr), m_submitAnswer(nullptr), m_newQuestion(nullptr), m_refresh(nullptr), m_centered(false), m_recharge(recharge)
{

}

QPushButton* LumaPlayerAccountView::button(const QString& text, const char* name, uint32_t operation)
{
    LumaPlayerButton* value = new LumaPlayerButton(false, this);
    value->setText(text);
    value->setObjectName(QString::fromLatin1(name));
    value->setMinimumHeight(g_config.m_helpButtonHeight);
    value->setClickBreathTime(0);
    QObject::connect(value, &QPushButton::clicked, this, [this, operation]()
        {
            command(operation);
        });
    m_buttons.push_back(value);
    return value;
}

bool LumaPlayerAccountView::initView(const DialogParam& param)
{
    if (m_identity)
    {
        return true;
    }
    if (!m_task)
    {
        return false;
    }
    m_parent = param.m_parent;
    window()->installEventFilter(this);
    DialogBase* shell = qobject_cast<DialogBase*>(window());
    if (shell)
    {
        shell->setWindowBorderEnabled(false);
        shell->setWindowShadow(true, 2);
    }
    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(g_config.m_helpMargin, g_config.m_helpMargin, g_config.m_helpMargin, g_config.m_helpMargin);
    layout->setSpacing(g_config.m_helpSpacing);
    QHBoxLayout* title = new QHBoxLayout();
    Label* heading = new Label(this);
    heading->setText(m_recharge ? g_config.m_rechargeTitle : g_config.m_accountTitle);
    title->addWidget(heading, 1);
    LumaPlayerButton* close = new LumaPlayerButton(true, this);
    close->setObjectName(QStringLiteral("account.close"));
    close->setFixedSize(g_config.m_titleButtonSize, g_config.m_titleButtonSize);
    QObject::connect(close, &QPushButton::clicked, this, [this]()
        {
            notifyCloseRequested(ACCEPT_BUTTON, 0);
        });
    title->addWidget(close);
    layout->addLayout(title);
    m_identity = new Label(this);
    m_identity->setObjectName(QStringLiteral("account.identity"));
    layout->addWidget(m_identity);
    m_status = new Label(this);
    m_status->setWordWrap(true);
    m_status->setObjectName(QStringLiteral("account.status"));
    if (m_recharge)
    {
        // Fixed non-payment QR content; no order or authorization is encoded in this image.
        const int32_t modules = 25;
        const int32_t cell = (std::max)(1, (std::min)(g_config.m_accountQrModuleSize, 8));
        QImage code((modules + 8) * cell, (modules + 8) * cell, QImage::Format_RGB32);
        code.fill(Qt::white);
        QPainter painter(&code);
        if (g_config.m_accountDemoQr.size() == modules * modules)
        {
            for (int32_t row = 0; row < modules; ++row)
            {
                for (int32_t column = 0; column < modules; ++column)
                {
                    if (g_config.m_accountDemoQr[row * modules + column] == QLatin1Char('1'))
                    {
                        painter.fillRect((column + 4) * cell, (row + 4) * cell, cell, cell, Qt::black);
                    }
                }
            }
        }
        painter.end();
        Label* qr = new Label(this);
        qr->setObjectName(QStringLiteral("account.demoQr"));
        qr->setPixmap(QPixmap::fromImage(code));
        qr->setFixedSize(code.size());
        layout->addWidget(qr, 0, Qt::AlignHCenter);
        Label* demo = new Label(this);
        demo->setText(g_config.m_accountDemoText);
        demo->setAlignment(Qt::AlignCenter);
        layout->addWidget(demo);
        m_question = new Label(this);
        m_question->setObjectName(QStringLiteral("account.question"));
        m_question->setWordWrap(true);
        layout->addWidget(m_question);
        QHBoxLayout* questionRow = new QHBoxLayout();
        m_newQuestion = button(g_config.m_accountNewQuestion, "account.recharge", ACCOUNT_CREATE_MATH_ORDER);
        questionRow->addWidget(m_newQuestion);
        m_refresh = button(g_config.m_accountRefresh, "account.refresh", ACCOUNT_QUERY_STATE);
        questionRow->addWidget(m_refresh);
        layout->addLayout(questionRow);
        m_answer = new LineEdit(this);
        m_answer->setObjectName(QStringLiteral("account.answer"));
        m_answer->setPlaceholderText(g_config.m_accountAnswerHint);
        m_answer->setMaxLength(16);
        QHBoxLayout* answerRow = new QHBoxLayout();
        answerRow->addWidget(m_answer);
        m_submitAnswer = button(g_config.m_accountSubmitAnswer, "account.answerSubmit", ACCOUNT_ANSWER_QUESTION);
        answerRow->addWidget(m_submitAnswer);
        layout->addLayout(answerRow);
    }
    else
    {
        m_login = new LineEdit(this);
        m_login->setObjectName(QStringLiteral("account.login"));
        m_login->setPlaceholderText(g_config.m_accountLoginHint);
        m_login->setMaxLength(128);
        m_password = new LineEdit(this);
        m_password->setObjectName(QStringLiteral("account.password"));
        m_password->setPlaceholderText(g_config.m_accountPasswordHint);
        m_password->setEchoMode(QLineEdit::Password);
        m_password->setMaxLength(128);
        layout->addWidget(m_login);
        layout->addWidget(m_password);
        QHBoxLayout* loginRow = new QHBoxLayout();
        loginRow->addWidget(button(g_config.m_accountLogin, "account.signIn", ACCOUNT_LOGIN_PASSWORD));
        loginRow->addWidget(button(g_config.m_accountRegister, "account.register", ACCOUNT_REGISTER_PASSWORD));
        layout->addLayout(loginRow);
        QHBoxLayout* stateRow = new QHBoxLayout();
        m_refresh = button(g_config.m_accountRefresh, "account.refresh", ACCOUNT_QUERY_STATE);
        stateRow->addWidget(m_refresh);
        stateRow->addWidget(button(g_config.m_accountLogout, "account.logout", ACCOUNT_LOGOUT));
        layout->addLayout(stateRow);
    }
    layout->addWidget(m_status);
    layout->addStretch();
    QPalette colors = palette();
    colors.setColor(QPalette::Window, g_config.m_helpBackground);
    colors.setColor(QPalette::WindowText, g_config.m_textColor);
    colors.setColor(QPalette::Base, g_config.m_overlayColor);
    colors.setColor(QPalette::Text, g_config.m_textColor);
    setPalette(colors);
    setAutoFillBackground(true);
    QObject::connect(&m_timer, &QTimer::timeout, this, [this]()
        {
            refresh();
        });
    m_timer.start(200);
    refresh();
    return true;
}

void LumaPlayerAccountView::command(uint32_t operation)
{
    if (operation == ACCOUNT_QUERY_STATE && !m_task->snapshot().m_connected)
    {
        m_task->retryConnection();
        refresh();
        return;
    }
    LumaPlayerAccountCommand value = {};
    value.m_operation = operation;
    if (m_login)
    {
        value.m_login = m_login->text().toUtf8().toStdString();
        value.m_password = m_password->text().toUtf8().toStdString();
    }
    if (m_answer)
    {
        value.m_answer = m_answer->text().toUtf8().toStdString();
    }
    if (m_task->submit(value))
    {
        if (m_password && (operation == ACCOUNT_LOGIN_PASSWORD || operation == ACCOUNT_REGISTER_PASSWORD))
        {
            m_password->clear();
        }
        refresh();
    }
    if (!value.m_password.empty())
    {
        NetInterface::wipe(reinterpret_cast<uint8_t*>(&value.m_password[0]), static_cast<uint32_t>(value.m_password.size()));
    }
}

void LumaPlayerAccountView::refresh()
{
    const LumaPlayerAccountState state = m_task->snapshot();
    const QString category = state.m_category == 0 ? g_config.m_accountInvalid : state.m_category == 1 ?
        g_config.m_accountNormal : QString::fromStdWString(CStringManager::Format(
            g_config.m_accountVip.toStdWString().c_str(), state.m_level));
    m_identity->setText((state.m_login.empty() ? QString() : QString::fromUtf8(state.m_login.c_str()) + QStringLiteral(" · ")) + category);
    if (m_login && m_login->text().isEmpty() && !state.m_login.empty())
    {
        m_login->setText(QString::fromUtf8(state.m_login.c_str()));
    }
    const QString offline = state.m_connecting ? g_config.m_accountConnecting : QString::fromStdWString(
        CStringManager::Format(g_config.m_accountUnavailable.toStdWString().c_str(), state.m_networkResult, state.m_networkDetail));
    QString status = !state.m_connected ? offline : state.m_busy ? g_config.m_accountPending :
        state.m_result == ACCOUNT_OK ? g_config.m_accountDone : QString::fromStdWString(
            CStringManager::Format(g_config.m_accountFailed.toStdWString().c_str(), state.m_result));
    for (QPushButton* value : m_buttons)
    {
        value->setEnabled(state.m_connected && !state.m_busy);
    }
    m_refresh->setText(state.m_connected ? g_config.m_accountRefresh : g_config.m_accountReconnect);
    m_refresh->setEnabled(!state.m_stopped && !state.m_busy && (state.m_connected || !state.m_connecting));
    if (m_recharge)
    {
        const bool available = state.m_connected && !state.m_busy && state.m_category != 0 && state.m_mathEnabled;
        m_question->setText(QString::fromUtf8(state.m_question.c_str()));
        m_newQuestion->setEnabled(available);
        m_answer->setEnabled(available && state.m_orderState == ACCOUNT_ORDER_PENDING);
        m_submitAnswer->setEnabled(m_answer->isEnabled() && !state.m_question.empty());
        if (!state.m_busy && state.m_connected)
        {
            status = state.m_category == 0 ? g_config.m_accountSignInFirst :
                !state.m_mathEnabled ? g_config.m_accountChannelDisabled :
                state.m_result == ACCOUNT_OK && state.m_orderState == ACCOUNT_ORDER_FULFILLED ?
                    g_config.m_accountGranted : status;
        }
    }
    m_status->setText(status);
}

QSize LumaPlayerAccountView::preferredSize() const
{
    return QSize(g_config.m_accountWidth, m_recharge ? g_config.m_rechargeHeight : g_config.m_accountHeight);
}

QWidget* LumaPlayerAccountView::defaultFocusWidget() const
{
    return m_recharge ? m_answer : m_login;
}

bool LumaPlayerAccountView::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == window() && event->type() == QEvent::Show && !m_centered && !m_parent.isNull())
    {
        const QRect parent = m_parent->geometry();
        window()->move(parent.center() - window()->rect().center());
        m_centered = true;
    }
    return CustomViewBase::eventFilter(watched, event);
}

CustomViewBase* LumaPlayerAccountFactory::createView(const DialogParam& param)
{
    const LumaPlayerAccountParam* account = dynamic_cast<const LumaPlayerAccountParam*>(&param);
    return account ? new LumaPlayerAccountView(account->m_task, account->m_recharge) : nullptr;
}

void LumaPlayerAccountFactory::destroy(CustomViewFactory* factory)
{
    delete factory;
}
