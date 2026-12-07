#include "SplitViewerAccountView.h"
#include "SplitViewerAccountController.h"
#include "SplitViewerAccountDialogParam.h"
#include "Config.h"
#include "QtControls/Widget.h"
#include "QtControls/Label.h"
#include "QtControls/LineEdit.h"
#include "QtControls/PushButton.h"
#include <QDateTime>
#include <QHBoxLayout>
#include <QPainter>
#include <QTimer>
#include <QVBoxLayout>

SplitViewerAccountView::SplitViewerAccountView() :
m_recharge(false),
m_requestedQuestion(false),
m_wasAuthenticated(false),
m_revision(UINT64_MAX),
m_loginGroup(nullptr),
m_accountActions(nullptr),
m_rechargeGroup(nullptr),
m_summary(nullptr),
m_expiry(nullptr),
m_status(nullptr),
m_question(nullptr),
m_login(nullptr),
m_password(nullptr),
m_answer(nullptr),
m_loginButton(nullptr),
m_registerButton(nullptr),
m_getQuestion(nullptr),
m_refreshQuestion(nullptr),
m_submitAnswer(nullptr),
m_timer(new QTimer(this))
{
}

PushButton* SplitViewerAccountView::button(const QString& text, SplitViewerCoreAccountAction action, bool primary)
{
    PushButton* control = new PushButton(this);
    control->setText(text);
    control->setClickBreathTime(0);
    control->setMinimumHeight(g_config.m_accountInputHeight);
    control->setBkgColor(g_config.m_accountSecondaryColor, g_config.m_titleBarConfig.m_hover,
        g_config.m_accountSecondaryPressedColor, g_config.m_accountSecondaryDisabledColor);
    control->setFontColor(g_config.m_titleBarConfig.m_foreground, g_config.m_titleBarConfig.m_foreground,
        g_config.m_titleBarConfig.m_foreground, g_config.m_acceptDisabledTextColor);
    control->setBorderColor(g_config.m_accountSecondaryBorderColor, g_config.m_accountSecondaryBorderColor,
        g_config.m_accountSecondaryBorderColor, g_config.m_accountSecondaryBorderColor);
    control->setBorderWidth(static_cast<quint32>(g_config.m_buttonBorderWidth));
    control->setBorderRadius(static_cast<quint32>(g_config.m_aboutAcceptRadius));
    if (primary)
    {
        control->setObjectName(QStringLiteral("accountPrimary"));
        control->setBkgColor(g_config.m_acceptColor, g_config.m_acceptHoverColor,
            g_config.m_acceptPressedColor, g_config.m_acceptDisabledColor);
        control->setFontColor(g_config.m_acceptTextColor, g_config.m_acceptTextColor,
            g_config.m_acceptTextColor, g_config.m_acceptDisabledTextColor);
        control->setBorderColor(g_config.m_acceptBorderColor, g_config.m_acceptColor,
            g_config.m_acceptPressedBorderColor, g_config.m_acceptDisabledBorderColor);
        control->setBorderWidth(static_cast<quint32>(g_config.m_buttonBorderWidth));
        control->setBorderRadius(static_cast<quint32>(g_config.m_aboutAcceptRadius));
    }
    if (action != SPLITVIEWER_ACCOUNT_NONE)
    {
        connect(control, &QPushButton::clicked, this,
            /** 按钮只提交输入，实际结果由账户Task发布。
            @param [in] action 被绑定的动作值
            */
            [this, action]()
            {
                command(action);
            });
    }
    return control;
}

bool SplitViewerAccountView::initView(const DialogParam& param)
{
    const auto* account = dynamic_cast<const SplitViewerAccountDialogParam*>(&param);
    if (account == nullptr || !account->m_controller)
    {
        return false;
    }
    m_account = account->m_controller;
    m_recharge = account->m_recharge;
    setObjectName(QStringLiteral("splitViewerAccountView"));
    setStyleSheet(g_config.m_accountStyle);
    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(g_config.m_accountMargins);
    layout->setSpacing(g_config.m_accountSpacing);
    m_summary = new Label(this);
    m_summary->setObjectName(QStringLiteral("accountSummary"));
    m_summary->setTextFormat(Qt::PlainText);
    m_summary->setWordWrap(true);
    layout->addWidget(m_summary);
    m_expiry = new Label(this);
    m_expiry->setObjectName(QStringLiteral("accountExpiry"));
    layout->addWidget(m_expiry);
    Label* scope = new Label(this);
    scope->setObjectName(QStringLiteral("accountHint"));
    scope->setText(g_config.m_accountScopeText);
    scope->setWordWrap(true);
    layout->addWidget(scope);

    m_loginGroup = new Widget(this);
    QVBoxLayout* loginLayout = new QVBoxLayout(m_loginGroup);
    loginLayout->setContentsMargins(0, 0, 0, 0);
    loginLayout->setSpacing(g_config.m_accountSpacing);
    m_login = new LineEdit(m_loginGroup);
    m_login->setObjectName(QStringLiteral("account.login"));
    m_login->setPlaceholderText(g_config.m_accountLoginHint);
    m_login->setMaxLength(128);
    m_login->setMinimumHeight(g_config.m_accountInputHeight);
    m_password = new LineEdit(m_loginGroup);
    m_password->setObjectName(QStringLiteral("account.password"));
    m_password->setPlaceholderText(g_config.m_accountPasswordHint);
    m_password->setEchoMode(QLineEdit::Password);
    m_password->setMaxLength(128);
    m_password->setMinimumHeight(g_config.m_accountInputHeight);
    loginLayout->addWidget(m_login);
    loginLayout->addWidget(m_password);
    QHBoxLayout* signIn = new QHBoxLayout;
    m_loginButton = button(g_config.m_accountLoginText, SPLITVIEWER_ACCOUNT_LOGIN, true);
    m_loginButton->setObjectName(QStringLiteral("account.signIn"));
    m_registerButton = button(g_config.m_accountRegisterText, SPLITVIEWER_ACCOUNT_REGISTER);
    m_registerButton->setObjectName(QStringLiteral("account.register"));
    signIn->addWidget(m_loginButton, 1);
    signIn->addWidget(m_registerButton, 1);
    loginLayout->addLayout(signIn);
    layout->addWidget(m_loginGroup);

    m_accountActions = new Widget(this);
    QHBoxLayout* actions = new QHBoxLayout(m_accountActions);
    actions->setContentsMargins(0, 0, 0, 0);
    actions->addWidget(button(g_config.m_accountRefreshText, SPLITVIEWER_ACCOUNT_REFRESH));
    actions->addWidget(button(g_config.m_accountLogoutText, SPLITVIEWER_ACCOUNT_LOGOUT));
    if (!m_recharge)
    {
        PushButton* recharge = button(g_config.m_accountRechargeEntry, SPLITVIEWER_ACCOUNT_NONE, true);
        recharge->setObjectName(QStringLiteral("account.recharge"));
        actions->addWidget(recharge);
        connect(recharge, &QPushButton::clicked, this,
            /** 另一个入口仍由同一控制器请求托管窗口。 */
            [this]()
            {
                if (m_account)
                {
                    m_account->show(true);
                }
            });
    }
    layout->addWidget(m_accountActions);

    m_rechargeGroup = new Widget(this);
    QVBoxLayout* rechargeLayout = new QVBoxLayout(m_rechargeGroup);
    rechargeLayout->setContentsMargins(0, 0, 0, 0);
    rechargeLayout->setSpacing(g_config.m_accountSpacing);
    Label* qr = new Label(m_rechargeGroup);
    qr->setObjectName(QStringLiteral("account.qr"));
    qr->setFixedSize(g_config.m_accountQrSize, g_config.m_accountQrSize);
    qr->setPixmap(placeholder());
    rechargeLayout->addWidget(qr, 0, Qt::AlignHCenter);
    Label* demo = new Label(m_rechargeGroup);
    demo->setObjectName(QStringLiteral("accountHint"));
    demo->setText(g_config.m_accountDemoCodeText);
    rechargeLayout->addWidget(demo, 0, Qt::AlignHCenter);
    Label* hint = new Label(m_rechargeGroup);
    hint->setText(g_config.m_accountQuestionHint);
    hint->setWordWrap(true);
    rechargeLayout->addWidget(hint);
    m_question = new Label(m_rechargeGroup);
    m_question->setObjectName(QStringLiteral("accountQuestion"));
    m_question->setTextFormat(Qt::PlainText);
    m_question->setWordWrap(true);
    rechargeLayout->addWidget(m_question);
    QHBoxLayout* answer = new QHBoxLayout;
    m_answer = new LineEdit(m_rechargeGroup);
    m_answer->setObjectName(QStringLiteral("account.answer"));
    m_answer->setPlaceholderText(g_config.m_accountAnswerHint);
    m_answer->setMaxLength(16);
    m_answer->setMinimumHeight(g_config.m_accountInputHeight);
    m_submitAnswer = button(g_config.m_accountSubmitText, SPLITVIEWER_ACCOUNT_ANSWER, true);
    m_submitAnswer->setObjectName(QStringLiteral("account.answerSubmit"));
    m_submitAnswer->setMinimumWidth(g_config.m_accountSubmitWidth);
    answer->addWidget(m_answer, 1);
    answer->addWidget(m_submitAnswer);
    rechargeLayout->addLayout(answer);
    QHBoxLayout* questionActions = new QHBoxLayout;
    m_getQuestion = button(g_config.m_accountGetQuestionText, SPLITVIEWER_ACCOUNT_CREATE_ORDER);
    m_getQuestion->setObjectName(QStringLiteral("account.getQuestion"));
    m_refreshQuestion = button(g_config.m_accountRefreshQuestionText, SPLITVIEWER_ACCOUNT_REFRESH_QUESTION);
    questionActions->addWidget(m_getQuestion, 1);
    questionActions->addWidget(m_refreshQuestion);
    rechargeLayout->addLayout(questionActions);
    layout->addWidget(m_rechargeGroup);
    layout->addStretch(1);
    m_status = new Label(this);
    m_status->setObjectName(QStringLiteral("account.status"));
    m_status->setTextFormat(Qt::PlainText);
    m_status->setWordWrap(true);
    layout->addWidget(m_status);
    connect(m_password, &QLineEdit::returnPressed, this,
        /** 登录输入的Enter只提交当前登录。 */
        [this]()
        {
            command(SPLITVIEWER_ACCOUNT_LOGIN);
        });
    connect(m_answer, &QLineEdit::returnPressed, this,
        /** 答案输入的Enter与提交按钮使用同一入口。 */
        [this]()
        {
            command(SPLITVIEWER_ACCOUNT_ANSWER);
        });
    connect(m_timer, &QTimer::timeout, this,
        /** 定期复制显示状态，不在GUI轮询网络。 */
        [this]()
        {
            refresh();
        });
    m_timer->start(g_config.m_accountUiPollMs);
    refresh();
    return true;
}

void SplitViewerAccountView::command(SplitViewerCoreAccountAction action)
{
    if (!m_account)
    {
        return;
    }
    SplitViewerCoreAccountCommand value;
    value.m_action = action;
    value.m_login = m_login->text().trimmed().toUtf8().toStdString();
    value.m_password = m_password->text().toUtf8().toStdString();
    if (action == SPLITVIEWER_ACCOUNT_ANSWER)
    {
        bool valid = false;
        value.m_answer = m_answer->text().trimmed().toInt(&valid);
        if (!valid)
        {
            m_localError = g_config.m_accountInvalidAnswerText;
            m_status->setText(m_localError);
            return;
        }
    }
    m_localError.clear();
    if (!m_account->submit(value))
    {
        m_localError = m_account->state().m_connected ? g_config.m_accountBusyText : g_config.m_accountOfflineText;
        m_status->setText(m_localError);
    }
    else
    {
        if (action == SPLITVIEWER_ACCOUNT_LOGIN || action == SPLITVIEWER_ACCOUNT_REGISTER)
        {
            m_password->clear();
        }
        if (action == SPLITVIEWER_ACCOUNT_CREATE_ORDER || action == SPLITVIEWER_ACCOUNT_REFRESH_QUESTION)
        {
            m_answer->clear();
        }
        m_revision = UINT64_MAX;
        refresh();
    }
}

void SplitViewerAccountView::refresh()
{
    if (!m_account)
    {
        notifyCloseRequested(RIGHT_TOP_EXIT, 0);
        return;
    }
    const SplitViewerCoreAccountState state = m_account->state();
    if (state.m_revision == m_revision)
    {
        return;
    }
    m_revision = state.m_revision;
    const bool authenticated = state.m_authenticated;
    const bool activeVip = authenticated && state.m_vipLevel > 0 &&
        state.m_vipUntil > state.m_serverUtc + state.m_observedAgeSeconds;
    const QString category = !authenticated ? g_config.m_accountInvalidText :
        activeVip ? g_config.m_accountVipText.arg(state.m_vipLevel) : g_config.m_accountNormalText;
    m_summary->setText(authenticated ? QString::fromUtf8(state.m_login.c_str()) + QStringLiteral(" · ") + category :
        category + QStringLiteral("\n") + g_config.m_accountLoginPrompt);
    m_expiry->setVisible(authenticated);
    m_expiry->setText(activeVip ? g_config.m_accountExpiryText.arg(
        QDateTime::fromMSecsSinceEpoch(state.m_vipUntil * 1000, Qt::UTC).toLocalTime().toString(g_config.m_accountDateTimeFormat)) :
        g_config.m_accountNoVipText);
    m_loginGroup->setVisible(!authenticated);
    m_accountActions->setVisible(authenticated && !m_recharge);
    m_rechargeGroup->setVisible(m_recharge && authenticated);
    m_loginButton->setEnabled(state.m_connected && !state.m_busy);
    m_registerButton->setEnabled(state.m_connected && !state.m_busy);
    m_accountActions->setEnabled(state.m_connected && !state.m_busy);
    const bool canAnswer = authenticated && state.m_connected && !state.m_busy && state.m_mathEnabled;
    m_getQuestion->setEnabled(canAnswer);
    m_refreshQuestion->setEnabled(canAnswer && state.m_orderReady);
    m_submitAnswer->setEnabled(canAnswer && state.m_orderReady);
    m_answer->setEnabled(canAnswer && state.m_orderReady);
    m_question->setText(state.m_orderFulfilled ? g_config.m_accountSuccessText :
        state.m_question.empty() ? g_config.m_accountGetQuestionText : QString::fromUtf8(state.m_question.c_str()));
    QString status = !state.m_connected ? g_config.m_accountOfflineText : state.m_busy ? g_config.m_accountBusyText :
        !m_localError.isEmpty() ? m_localError : state.m_result != 0 ?
        g_config.m_accountResultTexts.value(state.m_result, g_config.m_accountGenericErrorText.arg(state.m_result)) :
        state.m_orderFulfilled ? g_config.m_accountSuccessText : authenticated ? g_config.m_accountReadyText : g_config.m_accountLoginPrompt;
    if (m_recharge && authenticated && !state.m_busy && state.m_result == 0)
    {
        if (!state.m_mathEnabled)
        {
            status = g_config.m_accountChannelDisabledText;
        }
    }
    m_status->setText(status);
    if (m_wasAuthenticated && !authenticated)
    {
        m_requestedQuestion = false;
        m_answer->clear();
    }
    m_wasAuthenticated = authenticated;
    if (m_recharge && canAnswer && !state.m_orderReady && !state.m_orderFulfilled && !m_requestedQuestion)
    {
        m_requestedQuestion = true;
        command(SPLITVIEWER_ACCOUNT_CREATE_ORDER);
    }
}

QSize SplitViewerAccountView::preferredSize() const
{
    return m_recharge ? g_config.m_rechargeDialogSize : g_config.m_accountDialogSize;
}

QWidget* SplitViewerAccountView::defaultFocusWidget() const
{
    if (m_account && m_account->state().m_authenticated)
    {
        return m_recharge ? static_cast<QWidget*>(m_answer) : static_cast<QWidget*>(m_accountActions);
    }
    return m_login;
}

QPixmap SplitViewerAccountView::placeholder() const
{
    QPixmap result(g_config.m_accountQrSize, g_config.m_accountQrSize);
    result.fill(Qt::white);
    QPainter painter(&result);
    painter.setPen(Qt::NoPen);
    painter.setBrush(g_config.m_accountQrColor);
    const int module = g_config.m_accountQrSize / 29;
    const int origin = (g_config.m_accountQrSize - 25 * module) / 2;
    for (int y = 0; y < 25; ++y)
    {
        for (int x = 0; x < 25; ++x)
        {
            bool finder = false;
            bool dark = false;
            const QPoint corners[] = {QPoint(0, 0), QPoint(18, 0), QPoint(0, 18)};
            for (const QPoint& corner : corners)
            {
                const int dx = x - corner.x();
                const int dy = y - corner.y();
                if (dx >= -1 && dx <= 7 && dy >= -1 && dy <= 7)
                {
                    finder = true;
                    dark = dx >= 0 && dx <= 6 && dy >= 0 && dy <= 6 &&
                        (dx == 0 || dx == 6 || dy == 0 || dy == 6 || (dx >= 2 && dx <= 4 && dy >= 2 && dy <= 4));
                    break;
                }
            }
            if (!finder)
            {
                dark = (x * 13 + y * 7 + x * y) % 11 < 5;
            }
            if (dark)
            {
                painter.drawRect(origin + x * module, origin + y * module, module, module);
            }
        }
    }
    const int inset = (g_config.m_accountQrSize - g_config.m_accountQrLogoSize) / 2;
    painter.fillRect(QRect(inset - module, inset - module, g_config.m_accountQrLogoSize + 2 * module,
        g_config.m_accountQrLogoSize + 2 * module), Qt::white);
    painter.drawPixmap(QRect(inset, inset, g_config.m_accountQrLogoSize, g_config.m_accountQrLogoSize),
        QPixmap(g_config.m_iconPath));
    return result;
}