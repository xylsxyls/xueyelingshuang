#!/bin/bash
set -e
# 发布公共头和消费 Macro.h；内部布局仅供本库和独立白盒工程使用。
script_root=$(cd -- "$(dirname -- "$0")/../../.." && pwd) || exit 1
sdk_root="${CLOUD_REBUILD_SDK_ROOT:-$script_root}"
sdk_root="${sdk_root//\\//}"
source_header="$sdk_root/include/NetWork/NetSenderAPI.h"
sender_directory="$sdk_root/include/NetSender"

[[ -s "$source_header" && -f "$sdk_root/include/NetWork/NetWorkMacro.h" ]] || exit 1
rm -f -- "$sdk_root/include/NetWork/NetDirectorySnapshot.h"
rm -f -- "$sdk_root/include/NetWork/NetEndpointFileStream.h"
rm -f -- "$sdk_root/include/NetWork/NetEndpointRouterState.h"
rm -f -- "$sdk_root/include/NetWork/NetFileTransferState.h"
rm -f -- "$sdk_root/include/NetWork/NetGatewayClientChannelState.h"
rm -f -- "$sdk_root/include/NetWork/NetGatewayDirectoryStoreState.h"
rm -f -- "$sdk_root/include/NetWork/NetGatewayDiscoveryState.h"
rm -f -- "$sdk_root/include/NetWork/NetHostSocketState.h"
rm -f -- "$sdk_root/include/NetWork/NetLinkTransportState.h"
rm -f -- "$sdk_root/include/NetWork/NetNativeFileIo.h"
rm -f -- "$sdk_root/include/NetWork/NetNativeFileIoState.h"
rm -f -- "$sdk_root/include/NetWork/NetRelayTransportState.h"
rm -f -- "$sdk_root/include/NetWork/NetSenderCState.h"
rm -f -- "$sdk_root/include/NetWork/NetSessionState.h"
rm -f -- "$sdk_root/include/NetWork/NetTransportEntropy.h"
rm -f -- "$sdk_root/include/NetWork/NetTransportState.h"
rm -f -- "$sdk_root/include/NetWork/NetWorkClientState.h"
rm -f -- "$sdk_root/include/NetWork/NetWorkHostBridge.h"
rm -f -- "$sdk_root/include/NetWork/NetWorkMacroDll.h"
rm -f -- "$sdk_root/include/NetWork/NetWorkMacroLib.h"
rm -f -- "$sdk_root/include/NetWork/NetWorkSenderState.h"
rm -f -- "$sdk_root/include/NetWork/NetWorkWorker.h"
rm -f -- "$sdk_root/include/NetWork/NetWorkTicket.h"
rm -f -- "$sdk_root/include/NetWork/NetWorkTicket.inl"
[[ ! -d "$sender_directory/NetSenderAPI.h" ]] || exit 1
mkdir -p -- "$sender_directory" || exit 1
staged_header=$(mktemp "$sender_directory/.NetSenderAPI.XXXXXX") || exit 1
trap 'rm -f -- "$staged_header"' EXIT
cp -p -- "$source_header" "$staged_header" && mv -f -- "$staged_header" "$sender_directory/NetSenderAPI.h"