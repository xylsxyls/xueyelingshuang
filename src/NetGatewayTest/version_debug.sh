set -e

test_root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
host=$(bash "$test_root/../../tools/thirdparty.sh" --host-platform)
bit="${1:-64}"
case "$host:${1:-}" in
    mac-*:) bit="${host}64" ;;
    mac-*:64) bit=mac-intel64 ;;
    mac-*:arm64) bit=mac-apple-silicon64 ;;
esac
case "$bit" in
    32|64|arm32|arm64|wasm32|wasm64|android32|android64|mac-intel64|mac-apple-silicon64|iOS-arm64|iOS-intel-simulator64|iOS-apple-silicon-simulator64) ;;
    *) echo "Unsupported target BIT: $bit" >&2; exit 2 ;;
esac
if (( $# > 1 )); then echo "Unexpected extra SDK arguments" >&2; exit 2; fi

# 移动端和 Wasm 测共享协议；桌面端还测本机 IPC、网关进程和发送服务。
mode=desktop
case "$bit" in wasm*) mode=wasm ;; android*|iOS-*) mode=portable ;; esac
if [[ "$mode" == portable ]]; then
    # 手机 SDK 由目标工具链生成，CloudRebuild 在该目标上只准备依赖。
    "$CLOUD_REBUILD" --before NetPeer "$bit" lib debug only
    "$CLOUD_REBUILD" --before PlatformTest "$bit" lib debug only
elif [[ "$mode" == wasm ]]; then
    "$CLOUD_REBUILD" NetPeer "$bit" lib debug same
else
    "$CLOUD_REBUILD" NetWork "$bit" lib debug same
    "$CLOUD_REBUILD" LibuvTcp "$bit" lib debug same
    if [[ "$host" == windows && ( "$bit" == 32 || "$bit" == 64 ) ]]; then
        "$CLOUD_REBUILD" CDump "$bit" lib debug same
    fi
    "$CLOUD_REBUILD" NetSender "$bit" lib debug same
fi
if [[ "$mode" != portable ]]; then
    "$CLOUD_REBUILD" PlatformTest "$bit" lib debug same
fi

bash "$test_root/version_release.sh" --headers-only "${CLOUD_REBUILD_SDK_ROOT:-$test_root/../..}" "$mode"