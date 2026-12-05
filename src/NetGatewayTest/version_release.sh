set -e

test_root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
prepare_gateway_test_headers() {
    if (( $# < 1 || $# > 2 )) || [[ -z "$1" ]]; then echo "Usage: version_release.sh --headers-only <target-sdk> [desktop|portable|wasm]" >&2; return 2; fi
    local mode="${2:-desktop}"
    case "$mode" in desktop|portable|wasm) ;; *) echo "Invalid header mode" >&2; return 2 ;; esac
    local source_root="$test_root/../.."
    local sdk_root="${1//\\//}"
    local sdk_include="$sdk_root/include"
    if [[ "$mode" == wasm ]]; then sdk_include="$sdk_include/wasm"; fi
    [[ -f "$sdk_include/NetPeer/NetPeerMacro.h" && -f "$sdk_include/NetInterface/NetInterfaceMacro.h" ]] || { echo "Missing NetPeer SDK in $sdk_root" >&2; return 1; }

    # NetInterface 的白盒布局仅在测试 SDK 中补齐。
    local interface_headers="$source_root/src/NetInterface/NetInterface/src"
    cp -f -- "$interface_headers/NetEndpointFileStream.h" "$interface_headers/NetEndpointRouterState.h" \
        "$interface_headers/NetGatewayClientChannelState.h" "$interface_headers/NetSessionState.h" \
        "$sdk_include/NetInterface/"

    # NetPeer 的公开 SDK 不发布内部布局；仅在本白盒工程的依赖全部就绪后补齐所需头。
    local peer_headers="$source_root/src/NetPeer/NetPeer/src"
    cp -f -- "$peer_headers/NetDirectorySnapshot.h" "$peer_headers/NetEndpointFileStream.h" \
        "$peer_headers/NetEndpointRouterState.h" "$peer_headers/NetFileTransferState.h" \
        "$peer_headers/NetGatewayClientChannelState.h" "$peer_headers/NetGatewayDirectoryStoreState.h" \
        "$peer_headers/NetGatewayDiscoveryState.h" "$peer_headers/NetHostSocketState.h" \
        "$peer_headers/NetLinkTransportState.h" "$peer_headers/NetPeerClientState.h" \
        "$peer_headers/NetRelayTransportState.h" "$peer_headers/NetSessionState.h" \
        "$peer_headers/NetTransportState.h" "$sdk_include/NetPeer/"

    # 各端白盒协议用例直接使用生成的消息声明。
    cp -f -- "$source_root/src/ProtoMessageManager/ProtoMessageManager/src/ProtoMessage.pb.h" \
        "$sdk_include/ProtoMessageManager/"
    if [[ "$mode" != desktop ]]; then return 0; fi

    [[ -f "$sdk_root/include/NetSender/NetSenderMacro.h" ]] || { echo "Missing NetSender SDK in $sdk_root" >&2; return 1; }

    # 此集成白盒工程只准备其直接包含的 NetWork 内部头。
    local work_headers="$source_root/src/NetWork/NetWork/src"
    cp -f -- "$work_headers/NetEndpointFileStream.h" "$work_headers/NetEndpointRouterState.h" \
        "$work_headers/NetNativeFileIo.h" "$work_headers/NetNativeFileIoState.h" \
        "$work_headers/NetWorkClientState.h" "$work_headers/NetWorkHostBridge.h" \
        "$sdk_root/include/NetWork/"
    local headers="$source_root/src/ProcessWork/ProcessWork/src"
    cp -f -- "$headers/ProcessWorkSharedQueue.h" "$headers/ProcessWorkSharedQueue.inl" \
        "$headers/ProcessWorkStorage.h" "$headers/ProcessWorkStorage.inl" \
        "$sdk_root/include/ProcessWork/"

    local sender_headers="$source_root/src/NetSender/NetSender/src"
    cp -p -- "$sender_headers/NetSenderGatewayLaunch.h" \
        "$sender_headers/NetSenderLinkState.h" \
        "$sender_headers/NetSenderLocalBuffer.h" \
        "$sender_headers/NetSenderLocalHub.h" \
        "$sender_headers/NetSenderLocalState.h" \
        "$sender_headers/NetSenderServiceGatewayState.h" \
        "$sender_headers/NetSenderServiceManaged.h" \
        "$sender_headers/NetSenderServiceProxyState.h" \
        "$sender_headers/NetSenderServiceQueue.h" \
        "$sender_headers/NetSenderServiceState.h" \
        "$sdk_root/include/NetSender/"
}

if [[ "${1:-}" == --headers-only ]]; then
    shift
    prepare_gateway_test_headers "$@"
    exit $?
fi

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
    "$CLOUD_REBUILD" --before NetPeer "$bit" lib release only
    "$CLOUD_REBUILD" --before PlatformTest "$bit" lib release only
elif [[ "$mode" == wasm ]]; then
    "$CLOUD_REBUILD" NetPeer "$bit" lib release same
else
    "$CLOUD_REBUILD" NetWork "$bit" lib release same
    "$CLOUD_REBUILD" LibuvTcp "$bit" lib release same
    if [[ "$host" == windows && ( "$bit" == 32 || "$bit" == 64 ) ]]; then
        "$CLOUD_REBUILD" CDump "$bit" lib release same
    fi
    "$CLOUD_REBUILD" NetSender "$bit" lib release same
fi
if [[ "$mode" != portable ]]; then
    "$CLOUD_REBUILD" PlatformTest "$bit" lib release same
fi

prepare_gateway_test_headers "${CLOUD_REBUILD_SDK_ROOT:-$test_root/../..}" "$mode"