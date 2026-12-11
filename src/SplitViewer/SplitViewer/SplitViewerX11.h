#pragma once
#include "SplitViewerPlatform.h"

#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID) && !defined(Q_OS_WASM) && !defined(__EMSCRIPTEN__)
#define SPLITVIEWER_X11
namespace SplitViewerX11 {
bool external(WId window, WId host);
WId underCursor(WId host);
QWidget* embed(WId window, QWidget* parent);
bool valid(QWidget* container);
void resize(QWidget* container);
void detach(QWidget* container, bool visible);
void moveDetached(WId window, const QPoint& center);
void watch(QObject* owner, const std::function<void(int, const QPoint&, WId)>& callback);
void unwatch(QObject* owner);
}
#endif
