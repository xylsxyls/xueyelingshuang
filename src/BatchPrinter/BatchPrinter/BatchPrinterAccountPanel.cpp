#include "BatchPrinterAccountPanel.h"
#include "BatchPrinterAccountBridge.h"
#include "BatchPrinterButton.h"
#include "DialogManager/DialogManagerAPI.h"
#include "LogManager/LogManagerAPI.h"
#include "QtControls/Label.h"
#include "QtControls/LineEdit.h"
#include "QtControls/PushButton.h"
#include "QtControls/Widget.h"
#include "QtControls/WindowTitleBar.h"
#include <QEvent>
#include <QHBoxLayout>
#include <QPointer>
#include <QShortcut>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>
#include <memory>

namespace
{
const DialogType accountDialogType = static_cast<DialogType>(10601);
const int accountTitleHeight = 40;
const int accountWidth = 490;

struct AccountDialogParam : public CustomDialogParam
{
    AccountDialogParam(WindowTitleBar& title, BatchPrinterAccountBridge& bridge) :
        CustomDialogParam(accountDialogType), titleBar(&title), account(&bridge) {}
    QPointer<WindowTitleBar> titleBar;
    QPointer<BatchPrinterAccountBridge> account;
};

QString accountResult(int32_t result)
{
    switch (result)
    {
    case 0: return QString();
    case 1: return QStringLiteral("请检查账号、密码或答案。");
    case 2: return QStringLiteral("身份验证失败，请检查账号和密码。");
    case 3: return QStringLiteral("账号或操作发生冲突，请检查后重试。");
    case 4: return QStringLiteral("题目或会话已过期，请刷新。");
    case 5: return QStringLiteral("账号服务暂不可用。");
    case 6: return QStringLiteral("请求处理中，请稍候。");
    case 7: return QStringLiteral("答案不正确，请重试。");
    case 8: return QStringLiteral("答题次数已用完，请获取新题目。");
    case 9: return QStringLiteral("账号或订单不存在。");
    default: return QStringLiteral("账号服务返回错误（%1）").arg(result);
    }
}

/** DialogManager 持有内容及其定时器，账号连接归应用，关闭弹框只释放输入与视图。 */
class AccountView : public CustomViewBase
{
public:
    bool initView(const DialogParam& param) override
    {
        const AccountDialogParam* args = dynamic_cast<const AccountDialogParam*>(&param);
        if (!args || !args->account) return false;
        m_account = args->account;
        m_parent = param.m_parent;
        window()->installEventFilter(this);
        setObjectName(QStringLiteral("batchPrinterAccountView"));
        setAttribute(Qt::WA_StyledBackground);
        setStyleSheet(QString::fromLatin1(
            "QWidget#batchPrinterAccountView {background:#f4f6f9;color:#283347;}"
            "QLabel {color:#283347;font-size:14px;} QLabel#accountStatus {color:#526175;}"
            "QLabel#accountError {color:#a33229;} QLineEdit {background:white;color:#283347;"
            "border:1px solid #cbd4df;border-radius:4px;min-height:32px;padding:0 8px;}"
            "QLineEdit:focus {border-color:#246de4;}"));
        QVBoxLayout* layout = new QVBoxLayout(this);
        layout->setContentsMargins(24, 16, 24, 20);
        layout->setSpacing(8);
        m_status = label(this, QString());
        m_status->setObjectName(QStringLiteral("accountStatus"));
        layout->addWidget(m_status);
        m_credentials = new Widget(this);
        QVBoxLayout* form = new QVBoxLayout(m_credentials);
        form->setContentsMargins(0, 0, 0, 0);
        form->setSpacing(6);
        form->addWidget(label(m_credentials, QStringLiteral("账号")));
        m_login = input(m_credentials, QStringLiteral("accountLogin"), QStringLiteral("输入账号"));
        form->addWidget(m_login);
        form->addWidget(label(m_credentials, QStringLiteral("密码")));
        m_password = input(m_credentials, QStringLiteral("accountPassword"), QStringLiteral("输入密码"));
        m_password->setEchoMode(QLineEdit::Password);
        m_password->setMaxLength(128);
        form->addWidget(m_password);
        form->addSpacing(12);
        QHBoxLayout* signIn = new QHBoxLayout;
        signIn->setSpacing(12);
        m_register = action(m_credentials, QStringLiteral("注册并登录"), BatchPrinterAccountRegister);
        m_signIn = action(m_credentials, QStringLiteral("登录"), BatchPrinterAccountLogin, true);
        m_register->setObjectName(QStringLiteral("accountRegister"));
        m_signIn->setObjectName(QStringLiteral("accountSignIn"));
        signIn->addWidget(m_register, 1);
        signIn->addWidget(m_signIn, 1);
        form->addLayout(signIn);
        layout->addWidget(m_credentials);
        m_member = new Widget(this);
        QVBoxLayout* member = new QVBoxLayout(m_member);
        member->setContentsMargins(0, 0, 0, 0);
        m_question = label(m_member, QString());
        member->addWidget(m_question);
        m_answer = input(m_member, QStringLiteral("accountAnswer"), QStringLiteral("演示题答案"));
        m_answer->setMaxLength(16);
        member->addWidget(m_answer);
        QHBoxLayout* order = new QHBoxLayout;
        m_getQuestion = action(m_member, QStringLiteral("获取演示题"), BatchPrinterAccountCreateQuestion);
        m_sendAnswer = action(m_member, QStringLiteral("提交答案"), BatchPrinterAccountAnswer, true);
        m_query = action(m_member, QStringLiteral("查询订单"), BatchPrinterAccountQueryOrder);
        order->addWidget(m_getQuestion);
        order->addWidget(m_sendAnswer);
        order->addWidget(m_query);
        member->addLayout(order);
        QHBoxLayout* memberActions = new QHBoxLayout;
        m_refresh = action(m_member, QStringLiteral("刷新状态"), BatchPrinterAccountRefresh);
        m_logout = action(m_member, QStringLiteral("退出账号"), BatchPrinterAccountLogout);
        memberActions->addWidget(m_refresh);
        memberActions->addWidget(m_logout);
        memberActions->addStretch();
        member->addLayout(memberActions);
        layout->addWidget(m_member);
        m_error = label(this, QString());
        m_error->setObjectName(QStringLiteral("accountError"));
        layout->addWidget(m_error);
        layout->addStretch();
        QShortcut* escape = new QShortcut(QKeySequence(Qt::Key_Escape), this);
        connect(escape, &QShortcut::activated, this, [this]() { notifyCloseRequested(ESC_EXIT, 0); });
        connect(m_password, &QLineEdit::returnPressed, m_signIn, &QPushButton::click);
        connect(m_answer, &QLineEdit::returnPressed, m_sendAnswer, &QPushButton::click);
        for (LineEdit* field : {m_login, m_password, m_answer})
            connect(field, &QLineEdit::textChanged, this, [this]() { m_localError.clear(); refresh(); });
        QTimer* timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, [this]() { refresh(); });
        timer->start(500);
        refresh();
        return true;
    }

    QSize preferredSize() const override
    {
        const int width = window()->isVisible() ? window()->width() : accountWidth;
        const int frame = 2;
        const int contentHeight = layout()->hasHeightForWidth() ?
            layout()->heightForWidth(width - frame) : layout()->sizeHint().height();
        return QSize(width, accountTitleHeight + frame + contentHeight);
    }
    QWidget* defaultFocusWidget() const override { return m_credentials->isHidden() ? m_refresh : static_cast<QWidget*>(m_login); }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (watched == window() && event->type() == QEvent::Show && !m_centered && m_parent)
        {
            window()->move(m_parent->geometry().center() - window()->rect().center());
            m_centered = true;
        }
        return CustomViewBase::eventFilter(watched, event);
    }

private:
    Label* label(QWidget* parent, const QString& text)
    {
        Label* field = new Label(parent);
        field->setTextFormat(Qt::PlainText);
        field->setWordWrap(true);
        field->setText(text);
        return field;
    }

    LineEdit* input(QWidget* parent, const QString& name, const QString& hint)
    {
        LineEdit* field = new LineEdit(parent);
        field->setObjectName(name);
        field->setPlaceholderText(hint);
        field->setAccessibleName(hint);
        field->setBorderColor(QColor("#cbd4df"), QColor("#246de4"), QColor("#dce3eb"), true);
        return field;
    }

    BatchPrinterButton* action(QWidget* parent, const QString& text, uint32_t kind, bool primary = false)
    {
        BatchPrinterButton* button = new BatchPrinterButton(parent);
        button->setText(text);
        button->setPrimary(primary);
        button->setAutoDefault(false);
        connect(button, &QPushButton::clicked, this, [this, kind]()
        {
            if (!m_account) return;
            const bool credentials = kind == BatchPrinterAccountLogin || kind == BatchPrinterAccountRegister;
            const int result = m_account->submit(kind, credentials ? m_login->text() : QString(),
                credentials ? m_password->text() : QString(), kind == BatchPrinterAccountAnswer ? m_answer->text() : QString());
            if (credentials && !result) m_password->clear();
            if (kind == BatchPrinterAccountAnswer && !result) m_answer->clear();
            m_localError = accountResult(result);
            refresh();
        });
        return button;
    }

    void refresh()
    {
        if (!m_account) { setEnabled(false); return; }
        const BatchPrinterCoreAccountSnapshot state = m_account->snapshot();
        if (state.m_revision != m_revision)
        {
            m_revision = state.m_revision;
            m_localError.clear();
        }
        const bool member = state.m_authenticated != 0;
        const bool available = state.m_connected && !state.m_busy;
        const bool canLogin = available && !m_login->text().trimmed().isEmpty() && !m_password->text().isEmpty();
        m_credentials->setVisible(!member);
        m_member->setVisible(member);
        m_logout->setEnabled(available);
        m_refresh->setEnabled(available && member);
        m_signIn->setEnabled(canLogin);
        m_register->setEnabled(canLogin);
        m_getQuestion->setEnabled(available && state.m_mathEnabled);
        const QString order = member ? QString::fromUtf8(state.m_orderId) : QString();
        if (m_order != order)
        {
            m_order = order;
            m_answer->clear();
        }
        const bool hasOrder = !order.isEmpty();
        const bool pending = hasOrder && state.m_orderState == 0 && state.m_attemptsLeft > 0 &&
            state.m_question[0] && state.m_questionExpires > state.m_serverUtc;
        const bool canAnswer = available && pending;
        m_query->setEnabled(available && hasOrder);
        m_answer->setEnabled(canAnswer);
        m_sendAnswer->setEnabled(canAnswer && !m_answer->text().trimmed().isEmpty());
        QString status = !state.m_connected ? QStringLiteral("账号服务离线，仍可使用本地打印。") :
            member ? QStringLiteral("%1　·　VIP %2").arg(QString::fromUtf8(state.m_login)).arg(state.m_vipLevel) :
                QStringLiteral("使用统一账号登录或注册。");
        if (state.m_busy) status += QStringLiteral("　处理中…");
        m_status->setText(status);
        QString question = QString::fromUtf8(state.m_question);
        if (hasOrder)
        {
            const QString orderStatus = state.m_orderState == 1 ? QStringLiteral("已完成") :
                (pending ? QStringLiteral("剩余 %1 次作答机会").arg(state.m_attemptsLeft) : QStringLiteral("已结束"));
            question += QStringLiteral("\n订单 %1　·　%2").arg(order, orderStatus);
        }
        m_question->setText(question.trimmed());
        const QString error = m_localError.isEmpty() ?
            ((!state.m_connected && state.m_result == 5) ? QString() : accountResult(state.m_result)) : m_localError;
        m_error->setText(error);
        m_error->setVisible(!error.isEmpty());
        const QSize size = preferredSize();
        if (m_preferredHeight != size.height())
        {
            m_preferredHeight = size.height();
            if (window()->isVisible()) notifyResizeRequested(size);
        }
    }

    QPointer<BatchPrinterAccountBridge> m_account;
    QPointer<QWindow> m_parent;
    bool m_centered = false;
    int m_preferredHeight = 0;
    uint64_t m_revision = 0;
    QString m_order;
    Widget *m_credentials, *m_member;
    Label *m_status, *m_error, *m_question;
    LineEdit *m_login, *m_password, *m_answer;
    BatchPrinterButton *m_signIn, *m_register, *m_refresh, *m_logout, *m_getQuestion, *m_sendAnswer, *m_query;
    QString m_localError;
};

/** 使用 DialogManager 标题栏自带的关闭控件，标题的其余区域仍可拖动。 */
class AccountDialog : public CustomDialog
{
public:
    explicit AccountDialog(const WindowTitleBar& titleBar)
    {
        titleBar.configureCloseButton(*m_exit);
        m_exit->setObjectName(QStringLiteral("accountClose"));
        m_exit->setAccessibleName(QStringLiteral("关闭"));
        m_exit->setToolTip(QStringLiteral("关闭"));
        setExitVisible(true);
        connect(m_exit, &QPushButton::clicked, this, [this]() { setWindowResult(RIGHT_TOP_EXIT); close(); });
    }

    bool initDialog(const DialogParam& param) override
    {
        if (!CustomDialog::initDialog(param)) return false;
        placeCloseButton();
        return true;
    }

protected:
    void resizeEvent(QResizeEvent* event) override
    {
        CustomDialog::resizeEvent(event);
        placeCloseButton();
    }

private:
    void placeCloseButton()
    {
        const QRect title = m_title->geometry();
        m_exit->move(title.right() + 1 - 8 - m_exit->width(),
            title.top() + (title.height() - m_exit->height()) / 2);
        m_exit->raise();
    }
};

class AccountFactory : public CustomDialogFactory
{
public:
    CustomDialog* createDialog(const DialogParam& param) override
    {
        const AccountDialogParam* args = dynamic_cast<const AccountDialogParam*>(&param);
        if (!args || !args->titleBar) return nullptr;
        std::unique_ptr<AccountDialog> dialog(new AccountDialog(*args->titleBar));
        std::unique_ptr<AccountView> view(new AccountView);
        if (!dialog->setView(view.get())) return nullptr;
        view.release();
        return dialog.release();
    }
    DialogShowMode showMode(const DialogParam&) const override { return MODELESS_DIALOG_SHOW_MODE; }
    static void destroy(CustomDialogFactory* factory) { delete factory; }
};
}

BatchPrinterAccountDialogs::BatchPrinterAccountDialogs()
{
    std::unique_ptr<AccountFactory> factory(new AccountFactory);
    if (DialogManager::instance().registerCustomDialogFactory(accountDialogType, factory.get(),
        &AccountFactory::destroy)) factory.release();
    else LOGERROR("BatchPrinter account dialog registration failed");
}

BatchPrinterAccountDialogs::~BatchPrinterAccountDialogs()
{
    DialogManager::instance().uninit();
    DialogManager::releaseInstance();
}

quint64 BatchPrinterAccountDialogs::open(WindowTitleBar& titleBar, BatchPrinterAccountBridge& account)
{
    QWidget* owner = titleBar.window();
    AccountDialogParam param(titleBar, account);
    param.m_parent = owner->windowHandle();
    param.m_businessId = accountDialogType;
    param.m_userId = reinterpret_cast<quintptr>(owner);
    param.m_title = QStringLiteral("批量打印 · 账号");
    param.m_titleBarHeight = accountTitleHeight;
    DialogManager::instance().makeDialog(param);
    return param.m_dialogId;
}

void BatchPrinterAccountDialogs::close(quint64& id)
{
    if (id == 0) return;
    DestroyDialogByDialogIdOperateParam close;
    close.m_dialogId = id;
    DialogManager::instance().operateDialog(close);
    id = 0;
}
