#include "SplitViewerX11.h"
#ifdef SPLITVIEWER_X11
#include "QtControls/Widget.h"
#include "Config.h"
#include <QApplication>
#include <QAbstractNativeEventFilter>
#include <QtGui/5.5.1/QtGui/qpa/qplatformnativeinterface.h>
#include <QCursor>
#include <QHash>
#include <QPointer>
#include <X11/keysym.h>
#include <QTimer>
#include <QVariant>
#include <QVector>
#include <QWindow>
#include <xcb/xcb.h>
#include <algorithm>
#include <cstdlib>
#include <memory>

namespace {
template<class T> using Reply = std::unique_ptr<T, decltype(&std::free)>;
template<class T> Reply<T> reply(T* p) { return Reply<T>(p, &std::free); }

struct Display : QAbstractNativeEventFilter {
    xcb_connection_t* connection = nullptr;
    xcb_window_t root = XCB_NONE;
    QHash<QByteArray, xcb_atom_t> atoms;
    QHash<xcb_window_t, QPointer<QWidget>> shortcutHosts;
    xcb_keycode_t fullscreenKey = 0;
    xcb_keycode_t escapeKey = 0;

    Display() {
        if (QGuiApplication::platformName() != QStringLiteral("xcb")) return;
        // Use the connection selected by Qt, including its -display argument and screen.
        auto* native = QGuiApplication::platformNativeInterface();
        if (!native) return;
        connection = static_cast<xcb_connection_t*>(native->nativeResourceForIntegration("connection"));
        if (!connection || xcb_connection_has_error(connection)) return;
        root = static_cast<xcb_window_t>(reinterpret_cast<quintptr>(native->nativeResourceForIntegration("rootwindow")));
        if (!root) return;
        qApp->installNativeEventFilter(this);
        const auto setup = xcb_get_setup(connection);
        const int count = setup->max_keycode - setup->min_keycode + 1;
        auto map = reply(xcb_get_keyboard_mapping_reply(connection,
            xcb_get_keyboard_mapping(connection, setup->min_keycode, count), nullptr));
        if (!map || !map->keysyms_per_keycode) return;
        const auto symbols = xcb_get_keyboard_mapping_keysyms(map.get());
        for (int i = 0; i < count; ++i) {
            const auto symbol = symbols[i * map->keysyms_per_keycode];
            if (symbol == XK_F11) fullscreenKey = setup->min_keycode + i;
            if (symbol == XK_Escape) escapeKey = setup->min_keycode + i;
        }
    }


    void shortcut(xcb_window_t window, xcb_keycode_t key, bool enable) {
        if (!key) return;
        for (uint16_t mask : {0, int(XCB_MOD_MASK_LOCK), int(XCB_MOD_MASK_2),
                int(XCB_MOD_MASK_LOCK | XCB_MOD_MASK_2)}) {
            if (enable) {
                checked(xcb_grab_key_checked(connection, false, window, mask, key, XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC));
            } else {
                checked(xcb_ungrab_key_checked(connection, key, window, mask));
            }
        }
        xcb_flush(connection);
    }
    bool nativeEventFilter(const QByteArray& type, void* message, long*) override {
        if (type != "xcb_generic_event_t") return false;
        const auto key = static_cast<const xcb_key_press_event_t*>(message);
        if ((key->response_type & 0x7f) != XCB_KEY_PRESS) return false;
        const auto host = shortcutHosts.value(key->event);
        if (!host || !host->isVisible() || QApplication::activeModalWidget() || QApplication::activePopupWidget()) return false;
        if (key->detail == fullscreenKey)
            return QMetaObject::invokeMethod(host, "toggleFullscreen", Qt::QueuedConnection);
        if (key->detail == escapeKey && host->isFullScreen())
            return QMetaObject::invokeMethod(host, "leaveFullscreen", Qt::QueuedConnection);
        return false;
    }

    xcb_atom_t atom(const QByteArray& name) {
        if (!atoms.contains(name)) {
            auto a = reply(xcb_intern_atom_reply(connection,
                xcb_intern_atom(connection, false, name.size(), name.constData()), nullptr));
            if (a) atoms.insert(name, a->atom);
        }
        return atoms.value(name);
    }

    QVector<quint32> property(xcb_window_t w, const char* name, xcb_atom_t type) {
        auto r = reply(xcb_get_property_reply(connection,
            xcb_get_property(connection, false, w, atom(name), type, 0, 16384), nullptr));
        if (!r || r->type != type || r->format != 32 || r->bytes_after) return {};
        const quint32* first = static_cast<const quint32*>(xcb_get_property_value(r.get()));
        QVector<quint32> values(r->value_len);
        std::copy(first, first + r->value_len, values.begin());
        return values;
    }

    bool checked(xcb_void_cookie_t cookie) { return !reply(xcb_request_check(connection, cookie)); }
    auto attributes(xcb_window_t w) -> Reply<xcb_get_window_attributes_reply_t> {
        return reply(xcb_get_window_attributes_reply(connection, xcb_get_window_attributes(connection, w), nullptr));
    }
    QRect bounds(xcb_window_t w) {
        auto geometry = xcb_get_geometry(connection, w);
        auto translate = xcb_translate_coordinates(connection, w, root, 0, 0);
        auto g = reply(xcb_get_geometry_reply(connection, geometry, nullptr));
        auto t = reply(xcb_translate_coordinates_reply(connection, translate, nullptr));
        return g && t ? QRect(t->dst_x, t->dst_y, g->width, g->height) : QRect();
    }

    // A window manager may put title bars outside the actual client XID.
    xcb_window_t frame(xcb_window_t w) {
        while (w && w != root) {
            auto t = reply(xcb_query_tree_reply(connection, xcb_query_tree(connection, w), nullptr));
            if (!t) break;
            if (t->parent == root) return w;
            w = t->parent;
        }
        return XCB_NONE;
    }
    bool pointerOverEmbedded(xcb_window_t child) {
        while (child) {
            if (!property(child, "_SPLITVIEWER_EMBED_HOST", XCB_ATOM_WINDOW).isEmpty()) return true;
            auto p = reply(xcb_query_pointer_reply(connection, xcb_query_pointer(connection, child), nullptr));
            child = p ? p->child : static_cast<xcb_window_t>(XCB_NONE);
        }
        return false;
    }

    xcb_window_t client(xcb_window_t top) {
        if (!top) return XCB_NONE;
        auto clients = property(root, "_NET_CLIENT_LIST_STACKING", XCB_ATOM_WINDOW);
        if (clients.contains(top)) return top;
        for (auto it = clients.constEnd(); it != clients.constBegin();) {
            const xcb_window_t w = *--it;
            if (frame(w) == top) return w;
        }
        return XCB_NONE;
    }
};
Display& display() { static Display d; return d; }

const char timerName[] = "SplitViewerX11Drag";
xcb_window_t foreign(QWidget* host) { return host->property("foreignId").toUInt(); }
bool owned(QWidget* host) {
    auto& d = display();
    if (!host || !d.root) return false;
    auto owner = d.property(foreign(host), "_SPLITVIEWER_EMBED_HOST", XCB_ATOM_WINDOW);
    return owner.size() == 1 && owner.first() == host->effectiveWinId();
}

class DragWatcher : public QTimer {
public:
    DragWatcher(QWidget* host, const std::function<void(int, const QPoint&, WId)>& callback)
        : QTimer(host), host(host), send(callback) {
        setObjectName(QLatin1String(timerName));
        connect(this, &QTimer::timeout, this, &DragWatcher::sample);
        start(g_config.m_nativeHookPollMs);
    }
private:
    QWidget* host;
    std::function<void(int, const QPoint&, WId)> send;
    bool pressed = false;
    WId source = 0;
    QPoint lastPoint;
    QRect original;
    void cancelDrag() {
        const bool notify = source != 0;
        source = 0;
        pressed = false;
        if (notify) {
            const auto callback = send;
            callback(0, QPoint(), 0);
        }
    }
    void sample() {
        if (!host->isVisible() || host->isMinimized() || QApplication::activeModalWidget() || QApplication::activePopupWidget()) {
            cancelDrag();
            return;
        }
        auto& d = display();
        auto q = reply(xcb_query_pointer_reply(d.connection, xcb_query_pointer(d.connection, d.root), nullptr));
        if (!q || !q->same_screen) { cancelDrag(); return; }
        const bool down = (q->mask & XCB_BUTTON_MASK_1) != 0;
        if (!down && !pressed) return;
        const bool started = down && !pressed;
        pressed = down;
        const QPoint point = QCursor::pos();
        const WId own = host->winId();
        if (started) {
            source = d.client(q->child);
            if (source == own && !d.pointerOverEmbedded(q->child)) source = 0;
            if (source && source != own && !SplitViewerX11::external(source, own)) source = 0;
            if (source) {
                original = d.bounds(source);
                lastPoint = point;
                const auto callback = send;
                callback(1, point, source);
            }
        } else if (down && source && point != lastPoint) {
            lastPoint = point;
            const auto callback = send;
            callback(2, point, source);
        } else if (!down && source) {
            // A file or text drag must never take its source application's window.
            bool accept = true;
            if (source != own) {
                const WId at = d.client(q->child);
                accept = (at == own || at == source) && d.bounds(source).topLeft() != original.topLeft();
                // Check the actual drop target below the dragged window, including WM frames.
                if (accept && at == source) {
                    const auto stack = d.property(d.root, "_NET_CLIENT_LIST_STACKING", XCB_ATOM_WINDOW);
                    accept = false;
                    for (int i = stack.size() - 1; i >= 0; --i) {
                        auto w = stack[i];
                        if (w == source || !d.bounds(d.frame(w)).contains(q->root_x, q->root_y)) continue;
                        const auto a = d.attributes(w);
                        if (!a || a->map_state != XCB_MAP_STATE_VIEWABLE) continue;
                        accept = w == own;
                        break;
                    }
                }
            }
            const WId released = source;
            source = 0;
            const auto callback = send;
            callback(accept ? 3 : 0, point, released);
        }
    }
};
}

namespace SplitViewerX11 {
bool external(WId w, WId host) {
    auto& d = display();
    if (!d.root || !w || w == host || QWidget::find(w) || w == d.root ||
        !d.property(d.root, "_NET_CLIENT_LIST_STACKING", XCB_ATOM_WINDOW).contains(w)) return false;
    const auto a = d.attributes(w);
    const auto types = d.property(w, "_NET_WM_WINDOW_TYPE", XCB_ATOM_ATOM);
    return a && !a->override_redirect && a->map_state == XCB_MAP_STATE_VIEWABLE &&
        (types.isEmpty() || types.contains(d.atom("_NET_WM_WINDOW_TYPE_NORMAL"))) &&
        d.property(w, "_SPLITVIEWER_EMBED_HOST", XCB_ATOM_WINDOW).isEmpty();
}

WId underCursor(WId host) {
    auto& d = display();
    if (!d.root) return 0;
    auto p = reply(xcb_query_pointer_reply(d.connection, xcb_query_pointer(d.connection, d.root), nullptr));
    const WId w = p ? d.client(p->child) : 0;
    return external(w, host) ? w : 0;
}

QWidget* embed(WId w, QWidget* parent) {
    if (!parent || !external(w, parent->window()->winId())) return nullptr;
    auto& d = display();
    const QRect rect = d.bounds(w);
    if (!rect.isValid()) return nullptr;
    std::unique_ptr<QWidget> container(new Widget(parent));
    container->setAttribute(Qt::WA_NativeWindow);
    container->setFocusPolicy(Qt::StrongFocus);
    const xcb_window_t host = container->winId();
    const xcb_atom_t marker = d.atom("_SPLITVIEWER_EMBED_HOST");
    if (!host || !marker) return nullptr;
    if (!d.checked(xcb_change_save_set_checked(d.connection, XCB_SET_MODE_INSERT, w))) return nullptr;
    if (!d.checked(xcb_change_property_checked(d.connection, XCB_PROP_MODE_REPLACE, w, marker,
            XCB_ATOM_WINDOW, 32, 1, &host))) {
        xcb_change_save_set(d.connection, XCB_SET_MODE_DELETE, w);
        xcb_flush(d.connection);
        return nullptr;
    }
    // Withdraw the top-level from the window manager before adopting its client.
    // Reparenting alone lets a reparenting WM (e.g. Mutter) frame the client again.
    const uint32_t bypassWm = 1;
    if (!d.checked(xcb_change_window_attributes_checked(d.connection, w, XCB_CW_OVERRIDE_REDIRECT, &bypassWm))) {
        xcb_delete_property(d.connection, w, marker);
        xcb_change_save_set(d.connection, XCB_SET_MODE_DELETE, w);
        xcb_flush(d.connection);
        return nullptr;
    }
    xcb_unmap_window(d.connection, w);
    union { xcb_unmap_notify_event_t unmap; char wire[32]; } withdraw = {};
    withdraw.unmap.response_type = XCB_UNMAP_NOTIFY;
    withdraw.unmap.event = d.root;
    withdraw.unmap.window = w;
    xcb_send_event(d.connection, false, d.root,
        XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT | XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY,
        withdraw.wire);
    if (!d.checked(xcb_reparent_window_checked(d.connection, w, host, 0, 0))) {
        const uint32_t managed = 0;
        xcb_change_window_attributes(d.connection, w, XCB_CW_OVERRIDE_REDIRECT, &managed);
        xcb_map_window(d.connection, w);
        xcb_delete_property(d.connection, w, marker);
        xcb_change_save_set(d.connection, XCB_SET_MODE_DELETE, w);
        xcb_flush(d.connection);
        return nullptr;
    }
    xcb_map_window(d.connection, w);
    xcb_flush(d.connection);
    container->setProperty("foreignId", uint(w));
    container->setProperty("oldRect", rect);
    container->setProperty("withdrawing", true);
    d.shortcutHosts.insert(w, parent->window());
    d.shortcut(w, d.fullscreenKey, true);
    container->show();
    return container.release();
}

bool valid(QWidget* host) { return owned(host); }

void resize(QWidget* host) {
    if (!owned(host)) return;
    auto& d = display();
    const xcb_window_t w = foreign(host);
    const bool fullscreen = host->window()->isFullScreen();
    if (fullscreen != host->property("grabEscape").toBool()) {
        d.shortcut(w, d.escapeKey, fullscreen);
        host->setProperty("grabEscape", fullscreen);
    }
    auto tree = reply(xcb_query_tree_reply(d.connection, xcb_query_tree(d.connection, w), nullptr));
    if (!tree) return;
    if (tree->parent != host->winId()) {
        xcb_reparent_window(d.connection, w, host->winId(), 0, 0);
        xcb_map_window(d.connection, w);
    }
    else if (host->property("withdrawing").toBool() &&
             !d.property(d.root, "_NET_CLIENT_LIST", XCB_ATOM_WINDOW).contains(w)) {
        // Once the WM releases its frame, the client can use normal save-set recovery again.
        const uint32_t managed = 0;
        xcb_change_window_attributes(d.connection, w, XCB_CW_OVERRIDE_REDIRECT, &managed);
        host->setProperty("withdrawing", false);
    }
    const auto clientGeometry = xcb_get_geometry(d.connection, w);
    const auto hostGeometry = xcb_get_geometry(d.connection, host->winId());
    auto actual = reply(xcb_get_geometry_reply(d.connection, clientGeometry, nullptr));
    auto target = reply(xcb_get_geometry_reply(d.connection, hostGeometry, nullptr));
    if (actual && target && (actual->x || actual->y || actual->width != target->width || actual->height != target->height)) {
        const uint32_t values[] = {0, 0, target->width, target->height};
        xcb_configure_window(d.connection, w, XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y |
            XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, values);
    }
    xcb_flush(d.connection);
}

void detach(QWidget* host, bool visible) {
    auto& d = display();
    const xcb_window_t w = foreign(host);
    d.shortcutHosts.remove(w);
    if (owned(host)) {
        d.shortcut(w, d.fullscreenKey, false);
        if (host->property("grabEscape").toBool()) d.shortcut(w, d.escapeKey, false);
        const QRect rect = host->property("oldRect").toRect();
        xcb_unmap_window(d.connection, w);
        xcb_reparent_window(d.connection, w, d.root, rect.x(), rect.y());
        const uint32_t size[] = {uint32_t(rect.width()), uint32_t(rect.height())};
        xcb_configure_window(d.connection, w, XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, size);
        const uint32_t managed = 0;
        xcb_change_window_attributes(d.connection, w, XCB_CW_OVERRIDE_REDIRECT, &managed);
        xcb_delete_property(d.connection, w, d.atom("_SPLITVIEWER_EMBED_HOST"));
        xcb_change_save_set(d.connection, XCB_SET_MODE_DELETE, w);
        if (visible) xcb_map_window(d.connection, w);
        xcb_flush(d.connection);
    }
    delete host;
}

void moveDetached(WId w, const QPoint& center) {
    auto& d = display();
    if (!d.root) return;
    const QRect r = d.bounds(w);
    if (!r.isValid()) return;

    auto pos = reply(xcb_query_pointer_reply(d.connection, xcb_query_pointer(d.connection, d.root), nullptr));
    const QPoint p = pos ? QPoint(pos->root_x, pos->root_y) + (center - QCursor::pos()) : center;
    const uint32_t xy[] = {uint32_t(p.x() - r.width()/2), uint32_t(p.y() - r.height()/2)};
    xcb_configure_window(d.connection, w, XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y, xy);
    xcb_flush(d.connection);
}

void watch(QObject* owner, const std::function<void(int, const QPoint&, WId)>& callback) {
    QWidget* host = qobject_cast<QWidget*>(owner);
    unwatch(owner);
    if (host && callback && display().root) new DragWatcher(host, callback);
}
void unwatch(QObject* owner) {
    if (!owner) return;
    QTimer* timer = owner->findChild<QTimer*>(QLatin1String(timerName), Qt::FindDirectChildrenOnly);
    if (timer) {
        timer->stop();
        timer->setObjectName(QString());
        timer->deleteLater();
    }
}
}
#endif
