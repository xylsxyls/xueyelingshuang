#!/usr/bin/env bash
# 仅声明本库直接使用的库；only 复用宿主准备的提供方。
librariesrely=()
# 原生手机宿主选择 NetWork；Wasm 采用单线程 NetPeer。
case "$1" in
    wasm32|wasm64) provider=NetPeer ;;
    *) provider=${SPLITVIEWER_NETWORK_PROVIDER:-NetSender} ;;
esac
case "$provider" in
    NetSender|NetWork|NetPeer) ;;
    *) printf 'Unknown SplitViewer gateway provider: %s\n' "$provider" >&2; exit 2 ;;
esac
for library in CStringManager CSystem LogManager LockFreeQueue CorrespondParam NetInterface "$provider" Account; do
    if [[ $4 != only ]]; then
        "$CLOUD_REBUILD" "$library" "$1" "$2" "$3" "$4" || exit $?
    fi
    librariesrely+=($'project\t'"$library"$'\t'"$2")
done
printf 'CLOUD_REBUILD_LIBRARIESRELY\t%s\n' "${librariesrely[@]}" return
