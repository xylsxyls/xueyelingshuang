#include "SplitViewerNativeMouseHelper.h"
#include "Config.h"
#include "SplitViewerX11.h"
#include "SplitViewerNativeMouseManager.h"
#include "SplitViewerNativeHookTask.h"
#include "CSystem/CSystemAPI.h"
#include "LogManager/LogManagerAPI.h"
#include <QtWidgets/QApplication>
#include <algorithm>
#include <cmath>

#ifdef Q_OS_WIN
void SplitViewerNativeMouseHelper::replayClick(HWND embedded, bool downOnly)
{
    if (!SplitViewerNativeMouseManager::instance().m_pendingClicks.contains(embedded))
    {
        return;
    }
    const SplitViewerNativeClick click = SplitViewerNativeMouseManager::instance().m_pendingClicks.take(embedded);
    const HWND target = reinterpret_cast<HWND>(click.m_target);
    if (reinterpret_cast<quintptr>(GetPropW(embedded, SplitViewerNativeMouseManager::instance().m_windowProperty.c_str())) != click.m_generation ||
        !IsWindow(target) || (target != embedded && !IsChild(embedded, target)))
    {
        return;
    }
    const LPARAM position = MAKELPARAM(click.m_clientPoint.x(), click.m_clientPoint.y());
    if (!downOnly)
    {
        // Keep a completed click in the target's input queue. A synchronous
        // press can establish capture before the release is sent and insert
        // a cursor-position move between the two deferred Qt mouse events.
        if (!PostMessageW(target, WM_LBUTTONDOWN, MK_LBUTTON | click.m_modifiers, position))
        {
            LOGERROR("Native click press queue failed; target=%p error=%lu", target, GetLastError());
            return;
        }
        if (!PostMessageW(target, WM_LBUTTONUP, click.m_modifiers, position))
        {
            LOGERROR("Native click release queue failed; target=%p error=%lu", target, GetLastError());
            DWORD_PTR result = 0;
            SendMessageTimeoutW(target, WM_LBUTTONUP, click.m_modifiers, position, SMTO_ABORTIFHUNG | SMTO_BLOCK,
                SplitViewerNativeMouseManager::instance().m_clickTimeoutMs, &result);
        }
        return;
    }
    // An ongoing physical drag needs capture before its next native move.
    // Bound the wait so an unresponsive player cannot block the host UI.
    DWORD_PTR result = 0;
    const UINT flags = SMTO_ABORTIFHUNG | SMTO_BLOCK;
    SetLastError(ERROR_SUCCESS);
    if (!SendMessageTimeoutW(target, WM_LBUTTONDOWN, MK_LBUTTON | click.m_modifiers, position, flags,
            SplitViewerNativeMouseManager::instance().m_clickTimeoutMs, &result))
    {
        LOGERROR("Native click press failed; target=%p error=%lu downOnly=%d", target, GetLastError(), downOnly);
    }
}

#endif
#ifdef Q_OS_WIN
void SplitViewerNativeMouseHelper::expireClicks()
{
    SplitViewerNativeMouseManager& manager = SplitViewerNativeMouseManager::instance();
    if (!manager.m_subscription.load())
    {
        manager.m_suppressRightButtonUp = false;
        manager.m_hasMove = false;
    }
    if (manager.m_hasMove)
    {
        manager.enqueue(manager.m_move);
        manager.m_hasMove = false;
    }
    for (auto it = manager.m_gestureTokens.begin(); it != manager.m_gestureTokens.end();)
    {
        if (manager.m_subscription.load() == 0 ||
            reinterpret_cast<quintptr>(GetPropW(it.key(), manager.m_windowProperty.c_str())) != it.value())
        {
            manager.m_pendingClicks.remove(it.key());
            manager.m_lastClickTicks.remove(it.key());
            manager.m_lastClickPoints.remove(it.key());
            manager.m_suppressButtonUp.remove(it.key());
            it = manager.m_gestureTokens.erase(it);
        }
        else
        {
            ++it;
        }
    }
    QList<HWND> pending;
    {
        if (manager.m_pendingClicks.isEmpty())
        {
            return;
        }
        const uint32_t time = CSystem::GetTickCount();
        for (auto it = manager.m_pendingClicks.constBegin(); it != manager.m_pendingClicks.constEnd(); ++it)
        {
            if (it.value().m_released && static_cast<uint32_t>(time - it.value().m_releasedAt) >= GetDoubleClickTime())
            {
                pending.push_back(it.key());
            }
        }
    }
    // 与mouseHook同一执行者，期间不会生成新点击；重放前仍要核对当前嵌入身份。
    foreach (HWND window, pending)
    {
        replayClick(window, false);
    }
}

HWND SplitViewerNativeMouseHelper::embeddedAncestor(HWND window)
{
    HWND current = window;
    while (current)
    {
        if (GetPropW(current, SplitViewerNativeMouseManager::instance().m_windowProperty.c_str()))
        {
            return current;
        }
        current = GetParent(current);
    }
    return nullptr;
}

#endif
#ifdef Q_OS_WIN
LRESULT CALLBACK SplitViewerNativeMouseHelper::mouseHook(int code, WPARAM message, LPARAM data)
{
    bool suppress = false;
    try
    {
        if (code == HC_ACTION &&
            (message == WM_LBUTTONDOWN || message == WM_MOUSEMOVE || message == WM_LBUTTONUP || message == WM_RBUTTONDOWN ||
                message == WM_RBUTTONUP))
        {
            const quint64 subscription = SplitViewerNativeMouseManager::instance().m_subscription.load();
            if (!subscription)
            {
                return CallNextHookEx(nullptr, code, message, data);
            }
            const MSLLHOOKSTRUCT* mouse = reinterpret_cast<const MSLLHOOKSTRUCT*>(data);
            const QPoint point(mouse->pt.x, mouse->pt.y);
            const HWND sourceWindow = WindowFromPoint(mouse->pt);
            const HWND embedded = SplitViewerNativeMouseHelper::embeddedAncestor(sourceWindow);
            HWND window = sourceWindow;
            window = window ? GetAncestor(window, GA_ROOT) : nullptr;
            const WId id = reinterpret_cast<WId>(window);
            const int event = message == WM_LBUTTONDOWN ? 1
                : message == WM_MOUSEMOVE               ? 2
                : message == WM_LBUTTONUP               ? 3
                : message == WM_RBUTTONDOWN             ? 4
                                                        : 5;
            if (message == WM_RBUTTONDOWN && embedded)
            {
                SplitViewerNativeMouseManager::instance().m_suppressRightButtonUp = true;
                suppress = true;
            }
            else if (message == WM_RBUTTONUP && SplitViewerNativeMouseManager::instance().m_suppressRightButtonUp)
            {
                SplitViewerNativeMouseManager::instance().m_suppressRightButtonUp = false;
                suppress = true;
            }
            else if (embedded && message == WM_LBUTTONDOWN)
            {
                SplitViewerNativeMouseManager& owner = SplitViewerNativeMouseManager::instance();
                const quintptr token = reinterpret_cast<quintptr>(GetPropW(embedded, owner.m_windowProperty.c_str()));
                if (!token)
                {
                    return CallNextHookEx(nullptr, code, message, data);
                }
                if (owner.m_gestureTokens.value(embedded) != token)
                {
                    owner.m_pendingClicks.remove(embedded);
                    owner.m_lastClickTicks.remove(embedded);
                    owner.m_suppressButtonUp.remove(embedded);
                    owner.m_gestureTokens.insert(embedded, token);
                }
                const DWORD now = CSystem::GetTickCount();
                const DWORD lastTick = SplitViewerNativeMouseManager::instance().m_lastClickTicks.value(embedded, 0);
                const QPoint lastPoint = SplitViewerNativeMouseManager::instance().m_lastClickPoints.value(embedded);
                const int doubleClickWidth = (std::max)(1, GetSystemMetrics(SM_CXDOUBLECLK));
                const int doubleClickHeight = (std::max)(1, GetSystemMetrics(SM_CYDOUBLECLK));
                if (lastTick != 0 && now - lastTick <= GetDoubleClickTime() &&
                    std::abs(point.x() - lastPoint.x()) <= doubleClickWidth &&
                    std::abs(point.y() - lastPoint.y()) <= doubleClickHeight)
                {
                    SplitViewerNativeMouseManager::instance().m_pendingClicks.remove(embedded);
                    SplitViewerNativeMouseManager::instance().m_suppressButtonUp.insert(embedded);
                    suppress = true;
                    SplitViewerNativeMouseManager::instance().m_lastClickTicks.remove(embedded);
                    SplitViewerNativeMouseManager::instance().m_lastClickPoints.remove(embedded);
                }
                else
                {
                    // A single click is delivered only after the double-click
                    // interval. Otherwise a player's deferred play/pause action
                    // can fire even though the second press was consumed here.
                    SplitViewerNativeMouseHelper::replayClick(embedded, false);
                    if (reinterpret_cast<quintptr>(GetPropW(embedded, owner.m_windowProperty.c_str())) != token)
                    {
                        return CallNextHookEx(nullptr, code, message, data);
                    }
                    POINT local = mouse->pt;
                    ScreenToClient(sourceWindow, &local);
                    SplitViewerNativeClick click;
                    click.m_target = reinterpret_cast<WId>(sourceWindow);
                    click.m_screenPoint = point;
                    click.m_clientPoint = QPoint(local.x, local.y);
                    click.m_modifiers = ((GetAsyncKeyState(VK_SHIFT) & 0x8000) ? MK_SHIFT : 0) |
                        ((GetAsyncKeyState(VK_CONTROL) & 0x8000) ? MK_CONTROL : 0);
                    click.m_released = false;
                    click.m_generation = token;
                    SplitViewerNativeMouseManager::instance().m_pendingClicks.insert(embedded, click);
                    suppress = true;
                    SplitViewerNativeMouseManager::instance().m_lastClickTicks.insert(embedded, now);
                    SplitViewerNativeMouseManager::instance().m_lastClickPoints.insert(embedded, point);
                }
            }
            else if (message == WM_LBUTTONUP && !SplitViewerNativeMouseManager::instance().m_suppressButtonUp.isEmpty())
            {
                SplitViewerNativeMouseManager::instance().m_suppressButtonUp.clear();
                suppress = true;
            }
            else if (message == WM_MOUSEMOVE || message == WM_LBUTTONUP)
            {
                const QList<HWND> pendingWindows = SplitViewerNativeMouseManager::instance().m_pendingClicks.keys();
                foreach (HWND pending, pendingWindows)
                {
                    auto entry = SplitViewerNativeMouseManager::instance().m_pendingClicks.find(pending);
                    if (entry == SplitViewerNativeMouseManager::instance().m_pendingClicks.end())
                    {
                        continue;
                    }
                    SplitViewerNativeClick& click = entry.value();
                    if (click.m_released)
                    {
                        continue;
                    }
                    if (message == WM_MOUSEMOVE &&
                        (point - click.m_screenPoint).manhattanLength() >= SplitViewerNativeMouseManager::instance().m_dragDistance)
                    {
                        SplitViewerNativeMouseHelper::replayClick(pending, true);
                        SplitViewerNativeMouseManager::instance().m_lastClickTicks.remove(pending);
                    }
                    else if (message == WM_LBUTTONUP)
                    {
                        click.m_released = true;
                        click.m_releasedAt = CSystem::GetTickCount();
                        suppress = true;
                    }
                }
            }
            // 不在系统钩子内嵌套改父窗口；复制通知，交回各接收者所属的GUI事件循环。
            SplitViewerNativeMouseManager& manager = SplitViewerNativeMouseManager::instance();
            const SplitViewerNativeEvent notification = {subscription, event, point, id};
            if (event == 2)
            {
                manager.m_move = notification;
                manager.m_hasMove = true;
            }
            else
            {
                if (manager.m_hasMove)
                {
                    manager.enqueue(manager.m_move);
                    manager.m_hasMove = false;
                }
                manager.enqueue(notification);
            }
        }
    }
    catch (...)
    {
        LOGERROR("Native input admission failed");
    }
    if (suppress)
    {
        return 1;
    }
    return CallNextHookEx(nullptr, code, message, data);
}

#endif
void SplitViewerNativeMouseHelper::watchNativeMouse(
    QObject* owner, const std::function<void(int, const QPoint&, WId)>& callback)
{
#ifdef Q_OS_WIN
    if (owner == nullptr || !callback)
    {
        return;
    }
    SplitViewerNativeMouseManager& manager = SplitViewerNativeMouseManager::instance();
    if (!manager.start())
    {
        LOGERROR("Native mouse hook task was not accepted");
        return;
    }
    {
        manager.m_mouseClients.insert(owner, callback);
        manager.m_clientGenerations.insert(owner, ++manager.m_clientGeneration);
        manager.m_subscription.store(manager.m_clientGeneration);
    }
    manager.updateTimer();
#elif defined(SPLITVIEWER_X11)
    SplitViewerX11::watch(owner, callback);
#else
    Q_UNUSED(owner);
    Q_UNUSED(callback);
#endif
}

void SplitViewerNativeMouseHelper::unwatchNativeMouse(QObject* owner)
{
#ifdef Q_OS_WIN
    SplitViewerNativeMouseManager::instance().m_mouseClients.remove(owner);
    SplitViewerNativeMouseManager::instance().m_clientGenerations.remove(owner);
    SplitViewerNativeMouseManager& manager = SplitViewerNativeMouseManager::instance();
    manager.m_subscription.store(manager.m_mouseClients.isEmpty() ? 0 : manager.m_clientGeneration);
    SplitViewerNativeMouseManager::instance().updateTimer();
#elif defined(SPLITVIEWER_X11)
    SplitViewerX11::unwatch(owner);
#else
    Q_UNUSED(owner);
#endif
}