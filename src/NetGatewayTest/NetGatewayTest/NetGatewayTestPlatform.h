#pragma once

#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

// 网关宿主进程及本机IPC只在桌面运行；移动端和Wasm共用协议测试。
#if defined(NET_GATEWAY_PORTABLE_ONLY) || defined(__EMSCRIPTEN__) || defined(__ANDROID__) || (defined(__APPLE__) && TARGET_OS_IPHONE)
#define NET_GATEWAY_TEST_DESKTOP 0
#else
#define NET_GATEWAY_TEST_DESKTOP 1
#endif