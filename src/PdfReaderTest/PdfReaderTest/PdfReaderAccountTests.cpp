#include "PdfReaderAccountTests.h"
#include "PdfReaderTestHelper.h"
#include "PdfReaderTestUiHelper.h"
#include "../../PdfReader/PdfReader/PdfReader.h"
#include "../../PdfReader/PdfReader/PdfReaderAccountBridge.h"
#include "../../PdfReader/PdfReader/PdfReaderAccountDialogParam.h"
#include "../../PdfReader/PdfReader/PdfReaderAccountPlatformHelper.h"
#include "../../PdfReader/PdfReader/PdfReaderDialogHelper.h"
#include "QtControls/DialogBase.h"
#include <QApplication>
#include <QTimer>
#include <QAbstractButton>
#include <QKeyEvent>
#include <QLineEdit>
#include <QLabel>
#include <cstring>
#include <sstream>
#include <stdexcept>

void PdfReaderAccountTests::coreConfiguration()
{
    PdfReaderCoreAccountConfig config;
    pdfReaderAccountDefaultConfig(&config);
    PdfReaderTestHelper::require(config.m_structSize == sizeof(config) && config.m_gatewayPid == 0 &&
                                     config.m_requestTimeoutMs == 10000 && config.m_refreshMs == 10000 &&
                                     config.m_device[0] == 0,
                                 "account defaults");
    PdfReaderAccountHandle account = pdfReaderAccountCreate();
    PdfReaderTestHelper::require(account != nullptr, "create account facade");
    bool valid = true;
    PdfReaderCoreAccountSnapshot state = {};
    state.m_structSize = sizeof(state);
    valid = valid && pdfReaderAccountSnapshot(account, &state) == 0 && !state.m_authenticated && !state.m_vipLevel &&
            !state.m_connected;
    valid = valid && pdfReaderAccountStart(account, &config) != 0;
    config.m_device[0] = 1;
    config.m_pollMs = 0;
    valid = valid && pdfReaderAccountStart(account, &config) != 0;
    config.m_pollMs = 5;
    config.m_structSize = 0;
    valid = valid && pdfReaderAccountStart(account, &config) != 0;
    valid = valid && pdfReaderAccountSubmit(account, PdfReaderAccountLogin, "demo", "password-123", "") != 0;
    pdfReaderAccountDestroy(account);
    std::memset(&state, 0x7f, sizeof(state));
    state.m_structSize = sizeof(state);
    valid = valid && pdfReaderAccountSnapshot(nullptr, &state) != 0 && !state.m_authenticated && !state.m_vipLevel &&
            !state.m_login[0];
    PdfReaderTestHelper::require(valid, "invalid configuration or null handle must not grant identity");
    QStringList args = QStringList() << "debug" << "debug.pdf" << "--" << "debug";
    const QStringList normalArgs = args;
    PdfReaderTestHelper::require(!PdfReaderAccountPlatformHelper::takeDebugArgument(args) && args == normalArgs,
                                 "program name, PDF path and literal operands must not enable logging");
    args = QStringList() << "PdfReader" << "DEBUG" << "--account-offline" << "sample.pdf" << "debug";
    PdfReaderTestHelper::require(PdfReaderAccountPlatformHelper::takeDebugArgument(args) &&
                                 args == (QStringList() << "PdfReader" << "--account-offline" << "sample.pdf"),
                                 "debug flags may surround the PDF path without changing startup operands");
    bool startAccount = true;
    const QString path = PdfReaderAccountPlatformHelper::startup(
        QStringList() << "PdfReader" << "--account-offline" << "sample.pdf", startAccount);
    PdfReaderTestHelper::require(!startAccount && path == QStringLiteral("sample.pdf"),
                                 "offline startup must not launch shared gateway");
    const int32_t originalPid = g_config.m_account.m_gatewayPid;
    startAccount = true;
    bool conflict = false;
    try
    {
        PdfReaderAccountPlatformHelper::startup(
            QStringList() << "PdfReader" << "--account-offline" << "--account-gateway-pid=10", startAccount);
    }
    catch (const std::invalid_argument&)
    {
        conflict = true;
    }
    PdfReaderTestHelper::require(conflict && startAccount && g_config.m_account.m_gatewayPid == originalPid,
                                 "rejected startup options must preserve the configured gateway and online mode");
    g_config.m_account.m_device[0] = 0x61;
    PdfReaderTestHelper::require(PdfReaderAccountPlatformHelper::configuration().m_device[0] == 0x61,
                                 "explicit device configuration preserved");
}

void PdfReaderAccountTests::dialogs(bool recharge, const QString& input, const QString& directory)
{
    PdfReaderAccountBridge bridge(g_config.m_account, false);
    PdfReader window(nullptr, &bridge);
    window.show();
    PdfReaderTestUiHelper::wait(50);
    QAbstractButton* login = window.findChild<QAbstractButton*>(QStringLiteral("accountEntry"));
    QAbstractButton* vip = window.findChild<QAbstractButton*>(QStringLiteral("vipEntry"));
    QWidget* title = window.findChild<QWidget*>(QStringLiteral("pdfTitleBar"));
    PdfReaderTestHelper::require(
        login && vip && title && login->isVisible() && vip->isVisible() && login->text() == g_config.m_loginEntryText &&
            vip->text() == g_config.m_rechargeEntryText && title->height() == g_config.m_mainTitleHeight,
        "visible title entries");
    bool observed = false, tracked = false, details = false;
    bool offlineInputChecked = false;
    QTimer timer;
    QObject::connect(
        &timer, &QTimer::timeout,
        [&]()
        {
            QWidget* modal = QApplication::activeModalWidget();
            if (!modal)
            {
                return;
            }
            QWidget* view = modal->findChild<QWidget*>(QStringLiteral("pdfReaderAccountView"));
            if (!view)
            {
                return;
            }
            observed = true;
            DialogCountOperateParam count;
            DialogManager::instance().operateDialog(count);
            tracked = count.m_count == 1;
            DialogBase* shell = dynamic_cast<DialogBase*>(modal);
            QAbstractButton* close = modal->findChild<QAbstractButton*>(QStringLiteral("dialogCloseButton"));
            details = shell && shell->customerTitleBarHeight() == 40 && shell->windowShadowEnabled() &&
                      shell->windowShadowSize() == 2 && close && close->isVisible();
            if (!recharge)
            {
                QLineEdit* accountName = view->findChild<QLineEdit*>(QStringLiteral("account.login"));
                QLineEdit* password = view->findChild<QLineEdit*>(QStringLiteral("account.password"));
                QAbstractButton* signIn = view->findChild<QAbstractButton*>(QStringLiteral("account.signIn"));
                QAbstractButton* signUp = view->findChild<QAbstractButton*>(QStringLiteral("account.register"));
                QLabel* identity = view->findChild<QLabel*>(QStringLiteral("account.identity"));
                if (accountName && password && signIn && signUp)
                {
#ifdef Q_OS_WIN
                    offlineInputChecked = !accountName->isEnabled() && !password->isEnabled();
#else
                    QKeyEvent nameKey(QEvent::KeyPress, Qt::Key_A, Qt::NoModifier, QStringLiteral("a"));
                    QKeyEvent passwordKey(QEvent::KeyPress, Qt::Key_B, Qt::NoModifier, QStringLiteral("b"));
                    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                    QApplication::sendEvent(accountName, &nameKey);
                    QApplication::sendEvent(password, &passwordKey);
                    QApplication::sendEvent(password, &enter);
                    offlineInputChecked = accountName->text() == QStringLiteral("a") &&
                                          password->text() == QStringLiteral("b");
#endif
                    offlineInputChecked = offlineInputChecked && modal->isVisible() &&
                                          !signIn->isEnabled() && !signUp->isEnabled();
                }
                details = details && password && password->echoMode() == QLineEdit::Password &&
                          password->toolTip().isEmpty() && identity &&
                          identity->text().contains(g_config.m_accountInvalidText);
            }
            else
            {
                QLabel* qr = view->findChild<QLabel*>(QStringLiteral("account.demoQr"));
                QLabel* question = view->findChild<QLabel*>(QStringLiteral("account.question"));
                QAbstractButton* submit = view->findChild<QAbstractButton*>(QStringLiteral("account.submitAnswer"));
                details = details && qr && qr->pixmap() && !qr->pixmap()->isNull() && question && submit &&
                          !submit->isEnabled() &&
                          question->mapTo(view, QPoint()).y() > qr->mapTo(view, QPoint()).y() + qr->height();
            }
            modal->grab().save(directory + (recharge ? QStringLiteral("/recharge.png") : QStringLiteral("/login.png")));
            timer.stop();
            if (close)
            {
                close->click();
            }
            else
            {
                modal->close();
            }
        });
    timer.start(20);
    if (recharge)
    {
        PdfReaderAccountDialogParam param(&bridge, true);
        PdfReaderDialogHelper::run(&window, param);
    }
    else
    {
        login->click();
    }
    timer.stop();
    DialogCountOperateParam count;
    DialogManager::instance().operateDialog(count);
    PdfReaderTestHelper::require(recharge || offlineInputChecked, "offline account entry and Enter handling");
    PdfReaderTestHelper::require(observed && tracked && details && count.m_count == 0,
                                 "managed account dialog options and content");
    if (recharge)
    {
        const QPoint origin = window.pos();
        PdfReaderTestUiHelper::mouse(title, QEvent::MouseButtonPress, QPoint(100, 20));
        PdfReaderTestUiHelper::mouse(title, QEvent::MouseMove, QPoint(124, 34));
        PdfReaderTestUiHelper::mouse(title, QEvent::MouseButtonRelease, QPoint(124, 34));
        PdfReaderTestHelper::require((window.pos() - origin - QPoint(24, 14)).manhattanLength() <= 2,
                                     "title drag retained");
        const QSize size = window.size();
        const QPoint corner(size.width() - 2, size.height() - 2);
        PdfReaderTestUiHelper::mouse(&window, QEvent::MouseButtonPress, corner);
        PdfReaderTestUiHelper::mouse(&window, QEvent::MouseMove, corner + QPoint(18, 12));
        PdfReaderTestUiHelper::mouse(&window, QEvent::MouseButtonRelease, corner + QPoint(18, 12));
        PdfReaderTestHelper::require(window.width() == size.width() + 18 && window.height() == size.height() + 12,
                                     "frame resize retained");
        PdfReaderTestUiHelper::mouse(title, QEvent::MouseButtonDblClick, QPoint(100, 20));
        PdfReaderTestUiHelper::waitUntil([&]() { return window.isMaximized(); }, "title maximize");
        PdfReaderTestUiHelper::mouse(title, QEvent::MouseButtonDblClick, QPoint(100, 20));
        PdfReaderTestUiHelper::waitUntil([&]() { return !window.isMaximized(); }, "title restore");
        window.openFile(input);
        PdfReaderTestUiHelper::waitIdle(window);
        PdfReaderTestHelper::require(window.lastOperationSucceeded() &&
                                         window.windowTitle().contains(QStringLiteral("中文样本.pdf")),
                                     "PDF title with account entries");
    }
    window.grab().save(directory + QStringLiteral("/title.png"));
    window.close();
    PdfReaderTestUiHelper::waitUntil([&]() { return !window.isVisible(); }, "account window close");
}

void PdfReaderAccountTests::online(const PdfReaderAccountTestInput& account, const QString& directory, bool highVip)
{
    PdfReaderTestHelper::require(account.m_account != nullptr, "real account fixture");
    PdfReaderAccountBridge& bridge = *account.m_account;
    PdfReader window(nullptr, &bridge);
    window.show();
    PdfReaderTestUiHelper::waitUntil(
        [&]()
        {
            const auto state = bridge.snapshot();
            return state.m_connected && !state.m_busy;
        },
        "real account connected");
    PdfReaderTestHelper::require(!bridge.snapshot().m_authenticated, "connected UI initially invalid");
    int stage = 0;
    uint64_t previousUntil = 0;
    const uint32_t initialLevel = highVip ? 3 : 0;
    const uint32_t finalLevel = highVip ? 3 : 1;
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout,
                     [&]()
                     {
                         QWidget* modal = QApplication::activeModalWidget();
                         if (!modal)
                         {
                             return;
                         }
                         QWidget* view = modal->findChild<QWidget*>(QStringLiteral("pdfReaderAccountView"));
                         if (!view)
                         {
                             return;
                         }
                         QAbstractButton* close =
                             modal->findChild<QAbstractButton*>(QStringLiteral("dialogCloseButton"));
                         QLabel* identity = view->findChild<QLabel*>(QStringLiteral("account.identity"));
                         const PdfReaderCoreAccountSnapshot state = bridge.snapshot();
                         if (stage == 0)
                         {
                             QLineEdit* login = view->findChild<QLineEdit*>(QStringLiteral("account.login"));
                             QLineEdit* password = view->findChild<QLineEdit*>(QStringLiteral("account.password"));
                             QAbstractButton* create = view->findChild<QAbstractButton*>(
                                 highVip ? QStringLiteral("account.signIn") : QStringLiteral("account.register"));
                             if (login && password && create && create->isEnabled())
                             {
                                 login->setText(account.m_login);
                                 password->setText(account.m_password);
                                 stage = 1;
                                 create->click();
                             }
                         }
                         else if (stage == 1 && state.m_authenticated && !state.m_busy && identity &&
                                  state.m_vipLevel == initialLevel &&
                                  identity->text().contains(QStringLiteral("VIP") + QString::number(initialLevel)))
                         {
                             previousUntil = state.m_vipUntil;
                             modal->grab().save(directory + QStringLiteral("/real-login.png"));
                             stage = 2;
                             if (close)
                             {
                                 close->click();
                             }
                         }
                         else if (stage == 2 && state.m_question[0] && !state.m_busy)
                         {
                             QLineEdit* answer = view->findChild<QLineEdit*>(QStringLiteral("account.answer"));
                             QAbstractButton* submit =
                                 view->findChild<QAbstractButton*>(QStringLiteral("account.submitAnswer"));
                             if (!answer || !submit || !submit->isEnabled())
                             {
                                 return;
                             }
                             std::istringstream question(state.m_question);
                             int32_t left = 0, right = 0;
                             char operation = 0;
                             question >> left >> operation >> right;
                             if (question.fail() || (operation != '+' && operation != '-' && operation != '*'))
                             {
                                 return;
                             }
                             answer->setText(QString::number(operation == '+'   ? left + right
                                                             : operation == '-' ? left - right
                                                                                : left * right));
                             stage = 3;
                             submit->click();
                         }
                         else if (stage == 3 && state.m_authenticated && state.m_vipLevel == finalLevel &&
                                  state.m_orderState == 1 && !state.m_busy && identity &&
                                  identity->text().contains(QStringLiteral("VIP") + QString::number(finalLevel)))
                         {
                             modal->grab().save(directory + QStringLiteral("/real-recharge.png"));
                             stage = 4;
                             if (close)
                             {
                                 close->click();
                             }
                         }
                     });
    timer.start(20);
    QAbstractButton* login = window.findChild<QAbstractButton*>(QStringLiteral("accountEntry"));
    QAbstractButton* vip = window.findChild<QAbstractButton*>(QStringLiteral("vipEntry"));
    PdfReaderTestHelper::require(login && vip, "real UI entries");
    login->click();
    PdfReaderTestHelper::require(stage == 2 && bridge.snapshot().m_authenticated, "registration completed through UI");
    vip->click();
    timer.stop();
    const PdfReaderCoreAccountSnapshot final = bridge.snapshot();
    PdfReaderTestHelper::require(stage == 4 && final.m_vipLevel == finalLevel, "answer granted real VIP through UI");
    PdfReaderTestHelper::require(!highVip || final.m_vipUntil == previousUntil + 180,
                                 "higher VIP retains grade and adds 180 seconds");
    PdfReaderTestUiHelper::waitUntil(
        [&]() { return login->text().contains(QStringLiteral("VIP") + QString::number(finalLevel)); },
        "title reflects project VIP");
    window.grab().save(directory + QStringLiteral("/real-title.png"));
    window.close();
    PdfReaderTestUiHelper::waitUntil([&]() { return !window.isVisible(); }, "real UI close");
}

void PdfReaderAccountTests::run(int32_t id, const QString& input, const QString& directory,
                                const PdfReaderAccountTestInput* account)
{
    if (id == 36)
    {
        coreConfiguration();
    }
    else if (id == 39 || id == 40)
    {
        PdfReaderTestHelper::require(account != nullptr, "missing isolated account fixture");
        online(*account, directory, id == 40);
    }
    else
    {
        dialogs(id == 38, input, directory);
    }
}
