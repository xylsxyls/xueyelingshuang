#include "SplitViewerForeignWindowHelper.h"
#include "SplitViewerForeignWindowIdentity.h"
#include "Config.h"
#include "SplitViewerX11.h"
#include "SplitViewerNativeMouseManager.h"
#include "QtControls/Widget.h"
#include <QtCore/QVariant>
#include <QtGui/QWindow>
#include <QtGui/QImage>
#include <QtGui/QScreen>
#include <QtGui/QGuiApplication>
#include <QtGui/QPixmap>
#include <QtWidgets/QWidget>
#include <algorithm>

WId SplitViewerForeignWindowHelper::capturedWindowId(QWidget* container)
{
#ifdef Q_OS_WIN
    const SplitViewerForeignWindowIdentity* retained = identity(container);
    return retained ? static_cast<WId>(retained->capturedWindowId()) : 0;
#else
    return container ? static_cast<WId>(container->property("foreignId").toULongLong()) : 0;
#endif
}

QWidget* SplitViewerForeignWindowHelper::embedForeignWindow(WId windowId, QWidget* parent)
{
    if (!windowId || !parent)
    {
        return nullptr;
    }
#ifdef SPLITVIEWER_X11
    return SplitViewerX11::embed(windowId, parent);
#elif defined(Q_OS_WIN) || defined(Q_OS_LINUX) || defined(Q_OS_MAC) || defined(Q_OS_MACX)
#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(windowId);
    SplitViewerNativeMouseManager& manager = SplitViewerNativeMouseManager::instance();
    const bool alreadyEmbedded = GetPropW(hwnd, manager.m_windowProperty.c_str()) != nullptr;
    if (!IsWindow(hwnd) || hwnd == GetDesktopWindow() || hwnd == GetShellWindow() ||
        alreadyEmbedded ||
        GetAncestor(hwnd, GA_ROOT) == reinterpret_cast<HWND>(parent->window()->winId()))
    {
        return nullptr;
    }
    RECT original;
    if (!GetWindowRect(hwnd, &original))
    {
        return nullptr;
    }
    const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    const HWND oldParent = GetParent(hwnd);
#endif
#ifdef Q_OS_WIN
    // A foreign QWindow and a native SetParent must not both own the HWND
    // geometry. Qt 5.5 otherwise reapplies the canvas offset inside the host.
    QWidget* container = new Widget(parent);
    container->setAttribute(Qt::WA_NativeWindow);
    container->setAttribute(Qt::WA_NoSystemBackground);
    SplitViewerForeignWindowIdentity* retained = new SplitViewerForeignWindowIdentity(windowId, container);
    if (!retained->matches(windowId))
    {
        delete container;
        return nullptr;
    }
#else
    QWindow* foreignWindow = QWindow::fromWinId(windowId);
    if (!foreignWindow)
    {
        return nullptr;
    }
    QWidget* container = QWidget::createWindowContainer(foreignWindow, parent);
#endif
    if (container)
    {
#ifndef Q_OS_WIN
        container->setProperty(
            "foreignWindow", QVariant::fromValue<qulonglong>(reinterpret_cast<quintptr>(foreignWindow)));
#endif
        container->setProperty("foreignId", QVariant::fromValue<qulonglong>(windowId));
#ifdef Q_OS_WIN
        container->setProperty("oldParent", QVariant::fromValue<qulonglong>(reinterpret_cast<quintptr>(oldParent)));
        container->setProperty("oldStyle", QVariant::fromValue<qlonglong>(style));
        container->setProperty("oldExStyle", QVariant::fromValue<qlonglong>(exStyle));
        container->setProperty("oldRect",
            QRect(original.left, original.top, original.right - original.left, original.bottom - original.top));
        SetWindowLongPtrW(hwnd, GWL_STYLE,
            (style & ~(WS_POPUP | WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX)) | WS_CHILD |
                WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN);
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE,
            exStyle &
                ~(WS_EX_APPWINDOW | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_DLGMODALFRAME | WS_EX_WINDOWEDGE |
                    WS_EX_CLIENTEDGE | WS_EX_STATICEDGE));
        SetLastError(ERROR_SUCCESS);
        const HWND previousParent = SetParent(hwnd, reinterpret_cast<HWND>(container->winId()));
        if (!previousParent && GetLastError() != ERROR_SUCCESS)
        {
            SetWindowLongPtrW(hwnd, GWL_STYLE, style);
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, exStyle);
            delete container;
            return nullptr;
        }
        if (!retained->registerInput())
        {
            detachForeignWindow(container);
            return nullptr;
        }
        ShowWindow(hwnd, SW_SHOWMAXIMIZED);
#endif
        container->setFocusPolicy(Qt::StrongFocus);
        container->show();
    }
    return container;
#else
    Q_UNUSED(parent);
    return nullptr;
#endif
}

void SplitViewerForeignWindowHelper::syncForeignWindow(QWidget* container, const QRect& geometry)
{
    if (!container)
    {
        return;
    }
    container->setGeometry(geometry);
    if (!geometry.isValid())
    {
        return;
    }
#ifdef Q_OS_WIN
    const HWND hwnd = reinterpret_cast<HWND>(static_cast<quintptr>(container->property("foreignId").toULongLong()));
    const HWND parent = reinterpret_cast<HWND>(container->winId());
    if (!foreignWindowValid(container) || !IsWindow(parent))
    {
        return;
    }
    // The native host owns child geometry; SetWindowPos delivers WM_SIZE
    // to the external application's event loop when its client size changes.
    if (GetParent(hwnd) != parent)
    {
        SetParent(hwnd, parent);
    }
    RECT client = {0};
    GetClientRect(parent, &client);
    const int width = (std::max)(1L, client.right);
    const int height = (std::max)(1L, client.bottom);
    RECT current = {0};
    GetWindowRect(hwnd, &current);
    MapWindowPoints(nullptr, parent, reinterpret_cast<POINT*>(&current), 2);
    if (current.left != 0 || current.top != 0 || current.right != width || current.bottom != height ||
        !IsWindowVisible(hwnd))
    {
        SetWindowPos(hwnd, HWND_TOP, 0, 0, width, height,
            SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_FRAMECHANGED | SWP_ASYNCWINDOWPOS);
    }
#elif defined(SPLITVIEWER_X11)
    SplitViewerX11::resize(container);
#else
    Q_UNUSED(container);
#endif
}

void SplitViewerForeignWindowHelper::detachForeignWindow(QWidget* container, bool restoreVisibility)
{
    if (!container)
    {
        return;
    }
#ifdef SPLITVIEWER_X11
    SplitViewerX11::detach(container, restoreVisibility);
    return;
#endif
    QWindow* foreign =
        reinterpret_cast<QWindow*>(static_cast<quintptr>(container->property("foreignWindow").toULongLong()));
#ifdef Q_OS_WIN
    SplitViewerForeignWindowIdentity* retained = identity(container);
    HWND hwnd = retained ? reinterpret_cast<HWND>(retained->windowId()) : nullptr;
    if (retained)
    {
        retained->unregisterInput();
    }
    const QRect rect = container->property("oldRect").toRect();
    const HWND parent = reinterpret_cast<HWND>(static_cast<quintptr>(container->property("oldParent").toULongLong()));
    const LONG_PTR style = static_cast<LONG_PTR>(container->property("oldStyle").toLongLong());
    const LONG_PTR exStyle = static_cast<LONG_PTR>(container->property("oldExStyle").toLongLong());
    if (!restoreVisibility && IsWindow(hwnd))
    {
        ShowWindow(hwnd, SW_HIDE);
    }
#endif
    if (foreign)
    {
        if (!restoreVisibility)
        {
            foreign->setVisible(false);
        }
        foreign->setParent(nullptr);
        container->setProperty("foreignWindow", QVariant());
        delete foreign;
    }
#ifdef Q_OS_WIN
    // Detach the borrowed HWND before destroying its native host, since
    // DestroyWindow also destroys any remaining native children.
    if (IsWindow(hwnd))
    {
        SetParent(hwnd, parent);
        SetWindowLongPtrW(hwnd, GWL_STYLE, restoreVisibility ? style : style & ~WS_VISIBLE);
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, exStyle);
        SetWindowPos(hwnd, nullptr, rect.x(), rect.y(), rect.width(), rect.height(),
            SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        if (restoreVisibility)
        {
            ShowWindow(hwnd, (style & WS_VISIBLE) ? SW_SHOWNOACTIVATE : SW_HIDE);
        }
    }
#endif
    delete container;
}

WId SplitViewerForeignWindowHelper::windowUnderCursor(WId ownWindowId)
{
#ifdef Q_OS_WIN
    POINT point;
    if (!GetCursorPos(&point))
    {
        return 0;
    }
    HWND window = WindowFromPoint(point);
    window = window ? GetAncestor(window, GA_ROOT) : nullptr;
    if (!window || reinterpret_cast<WId>(window) == ownWindowId)
    {
        return 0;
    }
    return reinterpret_cast<WId>(window);
#elif defined(SPLITVIEWER_X11)
    return SplitViewerX11::underCursor(ownWindowId);
#elif defined(Q_OS_MAC) || defined(Q_OS_MACX)
    Q_UNUSED(ownWindowId);
    return 0;
#else
    Q_UNUSED(ownWindowId);
    return 0;
#endif
}

QImage SplitViewerForeignWindowHelper::foreignWindowSnapshot(QWidget* container)
{
    if (!container)
    {
        return QImage();
    }
    const WId id = static_cast<WId>(container->property("foreignId").toULongLong());
#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(id);
    RECT rect;
    if (!foreignWindowValid(container) || !GetClientRect(hwnd, &rect) || rect.right <= 0 || rect.bottom <= 0)
    {
        return QImage();
    }
    QImage image(rect.right, rect.bottom, QImage::Format_RGB32);
    if (image.isNull())
    {
        return QImage();
    }
    image.fill(g_config.m_stageColor);
    HDC dc = GetDC(hwnd);
    if (!dc)
    {
        return QImage();
    }
    HDC memory = CreateCompatibleDC(dc);
    HBITMAP bitmap = CreateCompatibleBitmap(dc, rect.right, rect.bottom);
    if (!memory || !bitmap)
    {
        if (bitmap)
        {
            DeleteObject(bitmap);
        }
        if (memory)
        {
            DeleteDC(memory);
        }
        ReleaseDC(hwnd, dc);
        return QImage();
    }
    HGDIOBJ old = SelectObject(memory, bitmap);
    const bool selected = old != nullptr && old != HGDI_ERROR;
    // 抓取当前客户区像素，不向外部线程发送WM_PRINT；无响应外部窗口不得卡住宿主GUI。
    const BOOL ok = selected ? BitBlt(memory, 0, 0, rect.right, rect.bottom, dc, 0, 0, SRCCOPY) : FALSE;
    if (selected)
    {
        SelectObject(memory, old);
    }
    BITMAPINFO info = {0};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = rect.right;
    info.bmiHeader.biHeight = -rect.bottom;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    const int copied = ok ? GetDIBits(memory, bitmap, 0, rect.bottom, image.bits(), &info, DIB_RGB_COLORS) : 0;
    DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(hwnd, dc);
    return copied == rect.bottom ? image : QImage();
#elif defined(Q_OS_LINUX) || defined(Q_OS_MAC) || defined(Q_OS_MACX)
    if (!foreignWindowValid(container)) return QImage();
    QScreen* screen = QGuiApplication::primaryScreen();
    return screen ? screen->grabWindow(id).toImage() : QImage();
#else
    return QImage();
#endif
}

bool SplitViewerForeignWindowHelper::isExternalWindow(WId id, WId own)
{
#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(id);
    return hwnd && id != own && IsWindow(hwnd) && IsWindowVisible(hwnd) && hwnd != GetDesktopWindow() &&
        hwnd != GetShellWindow() && !(GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CHILD);
#elif defined(SPLITVIEWER_X11)
    return SplitViewerX11::external(id, own);
#else
    Q_UNUSED(id);
    Q_UNUSED(own);
    return false;
#endif
}

bool SplitViewerForeignWindowHelper::foreignWindowValid(QWidget* container)
{
    if (!container)
    {
        return false;
    }
#ifdef Q_OS_WIN
    const SplitViewerForeignWindowIdentity* retained = identity(container);
    return retained && retained->matches(static_cast<quintptr>(container->property("foreignId").toULongLong()));
#elif defined(SPLITVIEWER_X11)
    return SplitViewerX11::valid(container);
#else
    return true;
#endif
}

void SplitViewerForeignWindowHelper::moveDetachedWindow(WId id, const QPoint& center)
{
#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(id);
    RECT rect;
    if (IsWindow(hwnd) && GetWindowRect(hwnd, &rect))
    {
        SetWindowPos(hwnd, nullptr, center.x() - (rect.right - rect.left) / 2,
            center.y() - (rect.bottom - rect.top) / 2, 0, 0, SWP_NOZORDER | SWP_NOSIZE | SWP_NOACTIVATE);
    }
#elif defined(SPLITVIEWER_X11)
    SplitViewerX11::moveDetached(id, center);
#else
    Q_UNUSED(id);
    Q_UNUSED(center);
#endif
}
SplitViewerForeignWindowIdentity* SplitViewerForeignWindowHelper::identity(QWidget* container)
{
    if (container)
    {
        foreach (QObject* child, container->children())
        {
            SplitViewerForeignWindowIdentity* retained = dynamic_cast<SplitViewerForeignWindowIdentity*>(child);
            if (retained)
            {
                return retained;
            }
        }
    }
    return nullptr;
}