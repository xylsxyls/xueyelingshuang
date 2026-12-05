set -e

bit="${1:-64}"
linkage="${2:-lib}"
case "$linkage" in lib|dll) ;; *) echo "Expected lib or dll" >&2; exit 2 ;; esac
case "$bit" in 32|64|arm32|arm64) ;; *) echo "Expected 32, 64, arm32 or arm64" >&2; exit 2 ;; esac
if (( $# > 2 )); then echo "Unexpected extra SDK arguments" >&2; exit 2; fi

"$CLOUD_REBUILD" NetSender "$bit" "$linkage" release same
"$CLOUD_REBUILD" PlatformTest "$bit" "$linkage" release same
