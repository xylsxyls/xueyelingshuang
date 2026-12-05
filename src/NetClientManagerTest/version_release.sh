set -e

bit="${1:-64}"
linkage="${2:-lib}"
case "$bit" in 32|64|arm32|arm64|mac-intel64|mac-apple-silicon64) ;; *) echo "Unknown desktop SDK target: $bit" >&2; exit 2 ;; esac
case "$linkage" in lib|dll) ;; *) echo "Expected lib or dll" >&2; exit 2 ;; esac
if [ "$#" -gt 2 ]; then echo "Unexpected extra SDK arguments" >&2; exit 2; fi

host=$(bash "$(dirname "$0")/../../tools/thirdparty.sh" --host-platform)
case "$host:${1:-}" in
    mac-*:) bit="${host}64" ;;
    mac-*:64) bit=mac-intel64 ;;
    mac-*:arm64) bit=mac-apple-silicon64 ;;
esac

"$CLOUD_REBUILD" CSystem "$bit" "$linkage" release same
if [[ $host == windows && ( $bit == 32 || $bit == 64 ) ]]; then
    "$CLOUD_REBUILD" CDump "$bit" "$linkage" release same
fi
"$CLOUD_REBUILD" PlatformTest "$bit" "$linkage" release same
"$CLOUD_REBUILD" NetWork "$bit" "$linkage" release same
"$CLOUD_REBUILD" LibuvTcp "$bit" "$linkage" release same
"$CLOUD_REBUILD" NetSender "$bit" "$linkage" release same