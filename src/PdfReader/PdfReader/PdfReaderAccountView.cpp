#include "PdfReaderAccountView.h"
#include "PdfReaderAccountUiHelper.h"
#include "PdfReaderControlHelper.h"
#include "QtControls/Label.h"
#include "QtControls/LineEdit.h"
#include "QtControls/PushButton.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include "CorrespondParam/CorrespondParamAPI.h"

PdfReaderAccountView::PdfReaderAccountView() :
m_account(nullptr), m_recharge(false), m_closeAfterLogin(false), m_requestedQuestion(false), m_revision(0),
m_submitError(0), m_identity(nullptr), m_expiry(nullptr), m_remaining(nullptr), m_status(nullptr), m_question(nullptr),
m_login(nullptr), m_password(nullptr), m_answer(nullptr), m_signIn(nullptr), m_register(nullptr), m_logout(nullptr),
m_refresh(nullptr), m_generate(nullptr), m_submit(nullptr)
{

}

PushButton* PdfReaderAccountView::button(const QString& text, const char* objectName, uint32_t action)
{
    PushButton* value = new PushButton(this);
    value->setText(text);
    value->setObjectName(QString::fromLatin1(objectName));
    PdfReaderControlHelper::configureButton(value);
    connect(value, &QPushButton::clicked, this, [this, action]() { command(action); });
    return value;
}

bool PdfReaderAccountView::initView(const DialogParam& param)
{
    const PdfReaderAccountDialogParam* account = dynamic_cast<const PdfReaderAccountDialogParam*>(&param);
    if (!account || !account->m_account)
    {
        return false;
    }
    if (m_identity)
    {
        return true;
    }
    m_account = account->m_account;
    m_recharge = account->m_recharge;
    m_closeAfterLogin = account->m_closeAfterLogin;
    setObjectName(QStringLiteral("pdfReaderAccountView"));
    setProperty("recharge", m_recharge);
    QPalette colors = palette();
    colors.setColor(QPalette::Window, g_config.m_titleBackground);
    setPalette(colors);
    setAutoFillBackground(true);
    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(g_config.m_dialogMargin, g_config.m_dialogMargin, g_config.m_dialogMargin,
                               g_config.m_dialogMargin);
    layout->setSpacing(g_config.m_dialogSpacing);
    m_identity = new Label(this);
    m_identity->setObjectName(QStringLiteral("account.identity"));
    m_identity->setTextFormat(Qt::PlainText);
    m_identity->setWordWrap(true);
    layout->addWidget(m_identity);
    m_expiry = new Label(this);
    m_expiry->setWordWrap(true);
    layout->addWidget(m_expiry);
    m_remaining = new Label(this);
    m_remaining->setWordWrap(true);
    layout->addWidget(m_remaining);
    if (m_recharge)
    {
        Label* qr = new Label(this);
        qr->setObjectName(QStringLiteral("account.demoQr"));
        qr->setPixmap(PdfReaderAccountUiHelper::demoQr());
        layout->addWidget(qr, 0, Qt::AlignHCenter);
        Label* demo = new Label(this);
        demo->setText(g_config.m_demoQrText);
        layout->addWidget(demo, 0, Qt::AlignHCenter);
        Label* prompt = new Label(this);
        prompt->setText(g_config.m_answerPrompt);
        layout->addWidget(prompt);
        m_question = new Label(this);
        m_question->setTextFormat(Qt::PlainText);
        m_question->setWordWrap(true);
        m_question->setObjectName(QStringLiteral("account.question"));
        layout->addWidget(m_question);
        QHBoxLayout* answer = new QHBoxLayout;
        m_answer = new LineEdit(this);
        m_answer->setMaxLength(16);
        m_answer->setPlaceholderText(g_config.m_answerHint);
        m_answer->setObjectName(QStringLiteral("account.answer"));
        answer->addWidget(m_answer, 1);
        m_submit = button(g_config.m_answerSubmitText, "account.submitAnswer", PdfReaderAccountAnswer);
        answer->addWidget(m_submit);
        layout->addLayout(answer);
        connect(m_answer, &QLineEdit::returnPressed, this, [this]() { command(PdfReaderAccountAnswer); });
        QHBoxLayout* actions = new QHBoxLayout;
        m_generate = button(g_config.m_newQuestionText, "account.createQuestion", PdfReaderAccountCreateQuestion);
        m_refresh = button(g_config.m_accountRefreshText, "account.queryOrder", PdfReaderAccountQueryOrder);
        actions->addWidget(m_generate);
        actions->addWidget(m_refresh);
        actions->addStretch();
        layout->addLayout(actions);
    }
    else
    {
        m_login = new LineEdit(this);
        m_login->setMaxLength(64);
        m_login->setPlaceholderText(g_config.m_accountLoginHint);
        m_login->setObjectName(QStringLiteral("account.login"));
        layout->addWidget(m_login);
        m_password = new LineEdit(this);
        m_password->setEchoMode(QLineEdit::Password);
        m_password->setMaxLength(128);
        m_password->setPlaceholderText(g_config.m_accountPasswordHint);
        m_password->setObjectName(QStringLiteral("account.password"));
        layout->addWidget(m_password);
        QHBoxLayout* sign = new QHBoxLayout;
        m_signIn = button(g_config.m_accountLoginText, "account.signIn", PdfReaderAccountLogin);
        connect(m_password, &QLineEdit::returnPressed, m_signIn, &QPushButton::click);
        m_register = button(g_config.m_accountRegisterText, "account.register", PdfReaderAccountRegister);
        sign->addWidget(m_signIn);
        sign->addWidget(m_register);
        sign->addStretch();
        layout->addLayout(sign);
        QHBoxLayout* state = new QHBoxLayout;
        m_refresh = button(g_config.m_accountRefreshText, "account.refresh", PdfReaderAccountRefresh);
        m_logout = button(g_config.m_accountLogoutText, "account.logout", PdfReaderAccountLogout);
        state->addWidget(m_refresh);
        state->addWidget(m_logout);
        state->addStretch();
        layout->addLayout(state);
    }
    m_status = new Label(this);
    m_status->setObjectName(QStringLiteral("account.status"));
    m_status->setWordWrap(true);
    m_status->setTextFormat(Qt::PlainText);
    layout->addWidget(m_status);
    layout->addStretch();
    connect(&m_timer, &QTimer::timeout, this, [this]() { refresh(); });
    m_timer.start(g_config.m_accountUiRefreshMs);
    refresh();
    return true;
}

void PdfReaderAccountView::command(uint32_t action)
{
    if (!m_account)
    {
        return;
    }
    m_submitError = m_account->submit(action, m_login ? m_login->text().trimmed() : QString(),
                                      m_password ? m_password->text() : QString(),
                                      m_answer ? m_answer->text().trimmed() : QString());
    if (m_submitError == 0)
    {
        if (m_password)
        {
            m_password->clear();
        }
        if (m_answer && action == PdfReaderAccountAnswer)
        {
            m_answer->clear();
        }
    }
    refresh();
}

void PdfReaderAccountView::refresh()
{
    if (!m_account || !m_identity)
    {
        return;
    }
    const PdfReaderCoreAccountSnapshot state = m_account->snapshot();
    if (state.m_revision != m_revision)
    {
        m_revision = state.m_revision;
        m_submitError = 0;
    }
    m_identity->setText(PdfReaderAccountUiHelper::identity(state));
    m_expiry->setText(PdfReaderAccountUiHelper::expiry(state));
    m_expiry->setVisible(state.m_authenticated && state.m_vipLevel);
    m_remaining->setText(PdfReaderAccountUiHelper::remaining(state));
    m_remaining->setVisible(state.m_authenticated && state.m_vipLevel);
    m_status->setText(m_submitError        ? PdfReaderAccountUiHelper::result(m_submitError)
                      : !state.m_connected ? g_config.m_accountOfflineText
                      : state.m_busy       ? g_config.m_accountPendingText
                                           : PdfReaderAccountUiHelper::result(state.m_result));
    const bool online = state.m_connected && !state.m_busy;
    if (m_recharge)
    {
        const bool enabled = online && state.m_authenticated && state.m_mathEnabled;
        const bool pending =
            state.m_orderId[0] && state.m_orderState == ACCOUNT_ORDER_PENDING && state.m_questionExpires > state.m_serverUtc;
        m_generate->setEnabled(enabled);
        m_refresh->setEnabled(online && state.m_authenticated && state.m_orderId[0]);
        m_submit->setEnabled(enabled && pending);
        m_answer->setEnabled(enabled && pending);
        m_question->setText(!state.m_authenticated    ? g_config.m_rechargeNeedsLoginText
                            : state.m_orderState == ACCOUNT_ORDER_FULFILLED ? g_config.m_questionGrantedText
                            : state.m_orderState == ACCOUNT_ORDER_EXHAUSTED ? g_config.m_questionExhaustedText
                            : state.m_questionExpires != 0 && state.m_questionExpires <= state.m_serverUtc
                                ? g_config.m_questionExpiredText
                            : state.m_question[0] ? QString::fromUtf8(state.m_question)
                                                  : g_config.m_questionLoadingText);
        if (!m_requestedQuestion && enabled)
        {
            m_requestedQuestion = true;
            command(pending ? PdfReaderAccountQueryOrder : PdfReaderAccountCreateQuestion);
            return;
        }
    }
    else
    {
        m_login->setVisible(!state.m_authenticated);
        m_password->setVisible(!state.m_authenticated);
        m_signIn->setVisible(!state.m_authenticated);
        m_register->setVisible(!state.m_authenticated);
#ifdef Q_OS_WIN
        m_login->setEnabled(online);
        m_password->setEnabled(online);
#else
        m_login->setEnabled(!state.m_busy);
        m_password->setEnabled(!state.m_busy);
#endif
        m_signIn->setEnabled(online);
        m_register->setEnabled(online);
        m_refresh->setEnabled(online && state.m_authenticated);
        m_logout->setEnabled(online && state.m_authenticated);
        if (state.m_authenticated && m_closeAfterLogin)
        {
            notifyCloseRequested(ACCEPT_BUTTON, 0);
            return;
        }
    }
}

QSize PdfReaderAccountView::preferredSize() const
{
    return m_recharge ? g_config.m_rechargeDialogSize : g_config.m_accountDialogSize;
}

QWidget* PdfReaderAccountView::defaultFocusWidget() const
{
    return m_recharge ? m_answer : m_login;
}
