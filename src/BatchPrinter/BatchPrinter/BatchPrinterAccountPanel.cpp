#include "BatchPrinterAccountPanel.h"
#include "BatchPrinterAccountBridge.h"
#include "QtControls/Label.h"
#include "QtControls/LineEdit.h"
#include "QtControls/PushButton.h"
#include <QGridLayout>
#include <QTimer>

BatchPrinterAccountPanel::BatchPrinterAccountPanel(BatchPrinterAccountBridge& account, QWidget* parent) :
QWidget(parent)
{
    QGridLayout* layout = new QGridLayout(this);
    Label* status = new Label(this);
    status->setTextFormat(Qt::PlainText);
    layout->addWidget(status, 0, 0, 1, 5);
    LineEdit* login = new LineEdit(this);
    login->setPlaceholderText(QStringLiteral("账号"));
    LineEdit* password = new LineEdit(this);
    password->setEchoMode(QLineEdit::Password);
    password->setPlaceholderText(QStringLiteral("密码"));
    password->setMaxLength(128);
    layout->addWidget(login, 1, 0);
    layout->addWidget(password, 1, 1);
    LineEdit* answer = new LineEdit(this);
    answer->setPlaceholderText(QStringLiteral("演示题答案"));
    answer->setMaxLength(16);
    layout->addWidget(answer, 2, 1);
    Label* question = new Label(this);
    question->setTextFormat(Qt::PlainText);
    layout->addWidget(question, 2, 0);
    Label* error = new Label(this);
    layout->addWidget(error, 3, 0, 1, 3);
    const auto add = [&](const QString& title, uint32_t action, int row, int column)
    {
        PushButton* button = new PushButton(this);
        button->setText(title);
        layout->addWidget(button, row, column);
        connect(button, &QPushButton::clicked, this, [=, &account]()
        {
            const bool credentials = action == BatchPrinterAccountLogin || action == BatchPrinterAccountRegister;
            const int result = account.submit(action, credentials ? login->text() : QString(),
                credentials ? password->text() : QString(), action == BatchPrinterAccountAnswer ? answer->text() : QString());
            if (credentials) password->clear();
            error->setText(result ? QStringLiteral("请求未受理（%1）").arg(result) : QString());
        });
        return button;
    };
    add(QStringLiteral("登录"), BatchPrinterAccountLogin, 1, 2);
    add(QStringLiteral("注册"), BatchPrinterAccountRegister, 1, 3);
    add(QStringLiteral("刷新"), BatchPrinterAccountRefresh, 1, 4);
    add(QStringLiteral("获取演示题"), BatchPrinterAccountCreateQuestion, 2, 2);
    add(QStringLiteral("提交答案"), BatchPrinterAccountAnswer, 2, 3);
    add(QStringLiteral("查询订单"), BatchPrinterAccountQueryOrder, 2, 4);
    add(QStringLiteral("退出账号"), BatchPrinterAccountLogout, 3, 4);
    const auto refresh = [=, &account]()
    {
        const BatchPrinterCoreAccountSnapshot state = account.snapshot();
        QString identity = !state.m_connected ? QStringLiteral("账号服务离线") :
            state.m_authenticated ? QStringLiteral("%1 · VIP %2").arg(QString::fromUtf8(state.m_login)).arg(state.m_vipLevel)
                                  : QStringLiteral("未登录");
        if (state.m_busy) identity += QStringLiteral(" · 处理中");
        else if (state.m_result) identity += QStringLiteral(" · 账号服务返回 %1").arg(state.m_result);
        status->setText(identity);
        question->setText(QString::fromUtf8(state.m_question));
    };
    QTimer* timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, refresh);
    timer->start(500);
    refresh();
}
