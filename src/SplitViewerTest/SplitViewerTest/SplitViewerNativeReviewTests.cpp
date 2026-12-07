#include "SplitViewerNativeReviewTests.h"
#include "SplitViewerTestWindow.h"
#include "SplitViewerTestUiHelper.h"
#include "SplitViewerTestVideoHelper.h"
#include "../../SplitViewer/SplitViewer/SplitViewerForeignWindowHelper.h"
#include "../../SplitViewer/SplitViewer/SplitViewerNativeMouseManager.h"
#include "QtControls/Widget.h"
#include "CSystem/CSystemAPI.h"
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QTimer>
#include <QtCore/QProcess>
#include <QtCore/QElapsedTimer>
#include <QtCore/QVariant>
#include <QtWidgets/QApplication>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPushButton>
#include <QtGui/QScreen>
#include <QtGui/QImage>
#include <QtGui/QPixmap>
#include <QtTest/QtTest>

int SplitViewerNativeReviewTests::runProbe(const QString& marker)
{
    Widget window;
    window.setWindowTitle(QStringLiteral("SplitViewer owned native review probe"));
    window.setBackgroundColor(QColor(Qt::blue));
    window.setAttribute(Qt::WA_StyledBackground);
    window.resize(320, 200);
    window.show();
#ifdef Q_OS_WIN
    const HWND hwnd = reinterpret_cast<HWND>(window.winId());
    const LONG_PTR previous = SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&probeWindowProc));
    SetPropW(hwnd, L"SplitViewer.Review.PreviousProc", reinterpret_cast<HANDLE>(previous));
#endif
    QFile file(marker);
    if (!file.open(QIODevice::WriteOnly) || file.write(QByteArray::number(window.winId())) <= 0)
    {
        return 2;
    }
    file.close();
    QTimer::singleShot(20000, qApp, SLOT(quit()));
    const int result = QApplication::exec();
#ifdef Q_OS_WIN
    SetWindowLongPtrW(hwnd, GWLP_WNDPROC, previous);
    RemovePropW(hwnd, L"SplitViewer.Review.PreviousProc");
    RemovePropW(hwnd, L"SplitViewer.Review.PrintCount");
#endif
    return result;
}

#ifdef Q_OS_WIN
LRESULT CALLBACK SplitViewerNativeReviewTests::probeWindowProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == WM_PRINT || message == WM_PRINTCLIENT)
    {
        SetPropW(window, L"SplitViewer.Review.PrintCount", reinterpret_cast<HANDLE>(1));
        CSystem::sleepPrecise(2000); // 故意延迟，旧同步PrintWindow会阻塞调用者；等待严格有界。
    }
    const WNDPROC previous = reinterpret_cast<WNDPROC>(GetPropW(window, L"SplitViewer.Review.PreviousProc"));
    return previous ? CallWindowProcW(previous, window, message, wparam, lparam) : DefWindowProcW(window, message, wparam, lparam);
}
#endif

bool SplitViewerNativeReviewTests::run(int id, const QString& directory)
{
#ifdef Q_OS_WIN
    if (id == 253)
    {
        return videoExport(directory);
    }
    const QString marker = QDir(directory).absoluteFilePath(QStringLiteral("native-probe.id"));
    QProcess child;
    child.start(QCoreApplication::applicationFilePath(), QStringList() << QStringLiteral("--native-review-probe") << marker);
    QElapsedTimer clock;
    clock.start();
    while (!QFile::exists(marker) && child.state() != QProcess::NotRunning && clock.elapsed() < 5000)
    {
        QTest::qWait(10);
    }
    QFile file(marker);
    quintptr window = 0;
    if (file.open(QIODevice::ReadOnly))
    {
        window = static_cast<quintptr>(file.readAll().trimmed().toULongLong());
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(reinterpret_cast<HWND>(window), &pid);
    bool passed = window && pid == static_cast<DWORD>(child.processId());
    if (passed)
    {
        passed = id == 250 ? layering(window, directory) : id == 251 ? identityIsolation(window) :
            id == 252 && snapshotBudget(window);
    }
    child.terminate();
    clock.restart();
    while (child.state() != QProcess::NotRunning && clock.elapsed() < 3000)
    {
        QTest::qWait(10);
    }
    if (child.state() != QProcess::NotRunning)
    {
        child.kill(); // 只清理本轮QProcess拥有的夹具；强制清理不使原断言通过。
        child.waitForFinished(1000);
        passed = false;
    }
    return passed && child.state() == QProcess::NotRunning;
#else
    Q_UNUSED(id);
    Q_UNUSED(directory);
    return false; // 当前原生窗口回归仅Windows实现，其他平台不得空跑成通过。
#endif
}

bool SplitViewerNativeReviewTests::videoExport(const QString& directory)
{
    const QString video = QDir(directory).absoluteFilePath(QStringLiteral("export-quadrants.avi"));
    const QString saved = QDir(directory).absoluteFilePath(QStringLiteral("actual-video-export.png"));
    if (!SplitViewerTestVideoHelper::writeVideoFixture(video))
    {
        return false;
    }
    SplitViewerTestWindow window;
    window.canvasFileDropped(video);
    QWidget* canvas = window.centralWidget();
    QElapsedTimer clock;
    clock.start();
    QWidget* host = nullptr;
    while (!host && clock.elapsed() < 6000)
    {
        foreach (QWidget* candidate, canvas->findChildren<QWidget*>())
        {
            if (candidate->property("foreignId").toULongLong())
            {
                host = candidate;
            }
        }
        QTest::qWait(50);
    }
    bool passed = host != nullptr;
    if (host)
    {
        QTest::qWait(500);
        window.m_nextFile = saved;
        window.saveImage();
        passed = SplitViewerTestUiHelper::settle(&window) && passed;
        const QImage image(saved);
        passed = !image.isNull() && passed;
        if (!image.isNull())
        {
            for (int quadrant = 0; quadrant < 4; ++quadrant)
            {
                const QColor color(image.pixel(qRound(image.width() * (quadrant % 2 ? .7 : .3)),
                    qRound(image.height() * (quadrant / 2 ? .7 : .3))));
                const bool red = color.red() > 60 && color.green() < 60 && color.blue() < 60;
                const bool green = color.red() < 60 && color.green() > 60 && color.blue() < 60;
                const bool blue = color.red() < 60 && color.green() < 60 && color.blue() > 60;
                const bool yellow = color.red() > 60 && color.green() > 60 && color.blue() < 60;
                passed = (quadrant == 0 ? red : quadrant == 1 ? green : quadrant == 2 ? blue : yellow) && passed;
            }
        }
    }
    passed = window.m_errors.isEmpty() && passed;
    window.close();
    clock.restart();
    while (window.isVisible() && clock.elapsed() < 5000)
    {
        QTest::qWait(10);
    }
    return !window.isVisible() && passed;
}

bool SplitViewerNativeReviewTests::embed(SplitViewerTestWindow& window, quintptr id, const QString& directory)
{
    QWidget* canvas = window.centralWidget();
    const QRectF stage = SplitViewerTestUiHelper::expectedStage(canvas);
    window.canvasMousePress(QPoint(qRound(stage.left() + stage.width() * .1), qRound(stage.center().y())), Qt::LeftButton, Qt::NoModifier);
    bool entered = false;
    QTimer driver;
    int attempts = 0;
    QObject::connect(&driver, &QTimer::timeout,
        /** 在真实托管输入窗口填入本轮已核验的句柄，点击其确定按钮；超时关闭而不记成功 */
        [&]()
        {
            QWidget* dialog = QApplication::activeModalWidget();
            if (dialog)
            {
                if (attempts == 0)
                {
                    QFile observed(QDir(directory).filePath(QStringLiteral("input-observed.txt")));
                    if (observed.open(QIODevice::WriteOnly))
                    {
                        observed.write(QByteArray(dialog->metaObject()->className()) + " " + dialog->windowTitle().toUtf8() +
                            " edits=" + QByteArray::number(dialog->findChildren<QLineEdit*>().size()) + "\n");
                        foreach (QPushButton* button, dialog->findChildren<QPushButton*>())
                        {
                            observed.write(button->text().toUtf8() + "\n");
                        }
                    }
                }
                QLineEdit* edit = nullptr;
                foreach (QLineEdit* candidate, dialog->findChildren<QLineEdit*>())
                {
                    if (candidate->isVisible())
                    {
                        edit = candidate;
                    }
                }
                if (edit)
                {
                    edit->setText(QString::number(id));
                    foreach (QPushButton* button, dialog->findChildren<QPushButton*>())
                    {
                        if (button->text().contains(QStringLiteral("确定")) || button->text().contains(QStringLiteral("确认")))
                        {
                            entered = true;
                            QTest::mouseClick(button, Qt::LeftButton);
                            driver.stop();
                            return;
                        }
                    }
                }
                if (++attempts >= 200)
                {
                    dialog->close();
                    driver.stop();
                }
            }
        });
    driver.start(10);
    window.embedExternalWindow();
    driver.stop();
    foreach (QWidget* host, canvas->findChildren<QWidget*>())
    {
        if (host->property("foreignId").toULongLong() == id)
        {
            return entered && SplitViewerForeignWindowHelper::foreignWindowValid(host);
        }
    }
    return false;
}

bool SplitViewerNativeReviewTests::layering(quintptr id, const QString& directory)
{
    QFile trace(QDir(directory).filePath(QStringLiteral("layer-trace.txt")));
    trace.open(QIODevice::WriteOnly);
    trace.write("before-window\n");
    trace.flush();
    SplitViewerTestWindow window;
    trace.write("before-embed\n");
    trace.flush();
    if (!embed(window, id, directory))
    {
        trace.write("embed-failed\n");
        trace.flush();
        return false;
    }
    trace.write("embedded\n");
    trace.flush();
    window.newLayer();
    trace.write("layer-submitted\n");
    trace.flush();
    if (!SplitViewerTestUiHelper::settle(&window))
    {
        return false;
    }
    QWidget* canvas = window.centralWidget();
    const QPoint center = SplitViewerTestUiHelper::expectedStage(canvas).center().toPoint();
    const QString imagePath = QDir(directory).absoluteFilePath(QStringLiteral("upper-layer.png"));
    QImage red(160, 160, QImage::Format_RGB32);
    red.fill(Qt::red);
    if (!red.save(imagePath) || !SplitViewerTestUiHelper::drop(canvas, center, imagePath))
    {
        return false;
    }
    window.canvasResized();
    QTest::qWait(150);
    QWidget* host = nullptr;
    foreach (QWidget* candidate, canvas->findChildren<QWidget*>())
    {
        if (candidate->property("foreignId").toULongLong() == id)
        {
            host = candidate;
        }
    }
    const bool clipped = host && !host->mask().isEmpty() && !host->mask().contains(center - host->geometry().topLeft());
    const QPoint global = canvas->mapToGlobal(center);
    QImage screen = QGuiApplication::primaryScreen()->grabWindow(0).toImage();
    screen.save(QDir(directory).filePath(QStringLiteral("layer-covered-desktop.png")));
    const bool visibleRed = screen.rect().contains(global) && QColor(screen.pixel(global)) == QColor(Qt::red);
    // 中心命中上层；删除选中整层后，原生窗口必须重新覆盖该中心而不被隐藏或关闭。
    window.activateWindow();
    canvas->setFocus(Qt::MouseFocusReason);
    SplitViewerTestUiHelper::click(canvas, Qt::LeftButton, Qt::NoModifier, center);
    const bool removed = window.deleteSelectedLayer();
    SplitViewerTestUiHelper::settle(&window);
    window.canvasResized();
    QTest::qWait(150);
    screen = QGuiApplication::primaryScreen()->grabWindow(0).toImage();
    screen.save(QDir(directory).filePath(QStringLiteral("layer-removed-desktop.png")));
    const bool visibleBlue = screen.rect().contains(global) && QColor(screen.pixel(global)) == QColor(Qt::blue);
    trace.write(QByteArray("clipped=") + QByteArray::number(clipped) + " visibleRed=" + QByteArray::number(visibleRed) +
        " removed=" + QByteArray::number(removed) + " visibleBlue=" + QByteArray::number(visibleBlue) + "\n");
    return clipped && visibleRed && removed && host && host->mask().isEmpty() && visibleBlue;
}

bool SplitViewerNativeReviewTests::identityIsolation(quintptr id)
{
#ifdef Q_OS_WIN
    Widget canvas;
    Widget other;
    canvas.resize(500, 300);
    canvas.show();
    other.setGeometry(40, 50, 200, 100);
    other.show();
    const HWND victim = reinterpret_cast<HWND>(other.winId());
    const LONG_PTR style = GetWindowLongPtrW(victim, GWL_STYLE);
    const HWND parent = GetParent(victim);
    RECT before = {};
    GetWindowRect(victim, &before);
    const HWND original = reinterpret_cast<HWND>(id);
    const HWND originalParent = GetParent(original);
    QWidget* host = SplitViewerForeignWindowHelper::embedForeignWindow(static_cast<WId>(id), &canvas);
    if (!host)
    {
        return false;
    }
    host->setProperty("foreignId", QVariant::fromValue<qulonglong>(reinterpret_cast<quintptr>(victim)));
    const bool refused = !SplitViewerForeignWindowHelper::foreignWindowValid(host) &&
        SplitViewerForeignWindowHelper::foreignWindowSnapshot(host).isNull();
    SplitViewerForeignWindowHelper::syncForeignWindow(host, QRect(10, 20, 350, 220));
    SplitViewerForeignWindowHelper::detachForeignWindow(host);
    RECT after = {};
    GetWindowRect(victim, &after);
    bool passed = refused && GetParent(victim) == parent && GetWindowLongPtrW(victim, GWL_STYLE) == style &&
        EqualRect(&before, &after) && IsWindow(original) && GetParent(original) == originalParent;
    // 原窗口已经销毁时仍要注销捕获时的鼠标记录，不能把其句柄留给以后复用的新窗口。
    const HWND temporary = CreateWindowExW(0, L"STATIC", L"owned disposable review fixture",
        WS_OVERLAPPEDWINDOW | WS_VISIBLE, 20, 20, 120, 100, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    QWidget* second = SplitViewerForeignWindowHelper::embedForeignWindow(reinterpret_cast<WId>(temporary), &canvas);
    if (!temporary || !second)
    {
        if (temporary)
        {
            DestroyWindow(temporary);
        }
        return false;
    }
    const bool destroyed = DestroyWindow(temporary) && !SplitViewerForeignWindowHelper::foreignWindowValid(second);
    SplitViewerForeignWindowHelper::detachForeignWindow(second);
    {
        passed = destroyed && !GetPropW(temporary, SplitViewerNativeMouseManager::instance().m_windowProperty.c_str()) && passed;
    }
    return passed;
#else
    Q_UNUSED(id);
    return false;
#endif
}

bool SplitViewerNativeReviewTests::snapshotBudget(quintptr id)
{
    Widget canvas;
    canvas.resize(500, 300);
    canvas.show();
    QWidget* host = SplitViewerForeignWindowHelper::embedForeignWindow(static_cast<WId>(id), &canvas);
    if (!host)
    {
        return false;
    }
    SplitViewerForeignWindowHelper::syncForeignWindow(host, QRect(0, 0, 400, 240));
    QTest::qWait(150);
    QElapsedTimer clock;
    clock.start();
    const QImage snapshot = SplitViewerForeignWindowHelper::foreignWindowSnapshot(host);
    const qint64 elapsed = clock.elapsed();
#ifdef Q_OS_WIN
    const bool noMessage = GetPropW(reinterpret_cast<HWND>(id), L"SplitViewer.Review.PrintCount") == nullptr;
    const DWORD before = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    bool copies = true;
    for (int repeat = 0; repeat < 20; ++repeat)
    {
        copies = !SplitViewerForeignWindowHelper::foreignWindowSnapshot(host).isNull() && copies;
    }
    const bool released = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS) <= before;
    // 同步打印通道自检。桌面不可用时PrintWindow本身可能拒绝执行，因此直接向本轮
    // 受控窗口发送同类WM_PRINTCLIENT，核对故障注入确实会延迟；不声称旧API已在桌面实测。
    const HWND hwnd = reinterpret_cast<HWND>(id);
    HDC dc = GetDC(hwnd);
    HDC memory = dc ? CreateCompatibleDC(dc) : nullptr;
    HBITMAP bitmap = dc ? CreateCompatibleBitmap(dc, 400, 240) : nullptr;
    HGDIOBJ previous = memory && bitmap ? SelectObject(memory, bitmap) : nullptr;
    clock.restart();
    if (previous && previous != HGDI_ERROR)
    {
        SendMessageW(hwnd, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(memory), PRF_CLIENT);
    }
    const bool referenceBlocked = clock.elapsed() >= 1900 &&
        GetPropW(hwnd, L"SplitViewer.Review.PrintCount") != nullptr;
    if (previous && previous != HGDI_ERROR)
    {
        SelectObject(memory, previous);
    }
    if (bitmap)
    {
        DeleteObject(bitmap);
    }
    if (memory)
    {
        DeleteDC(memory);
    }
    if (dc)
    {
        ReleaseDC(hwnd, dc);
    }
#else
    const bool noMessage = false;
    const bool copies = false, released = false, referenceBlocked = false;
#endif
    SplitViewerForeignWindowHelper::detachForeignWindow(host);
    const bool blue = !snapshot.isNull() && QColor(snapshot.pixel(snapshot.width() / 2, snapshot.height() / 2)) == QColor(Qt::blue);
    return blue && elapsed < 500 && noMessage && copies && released && referenceBlocked;
}