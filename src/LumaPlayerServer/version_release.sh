#!/bin/sh
set -e
bit=64
if [ "$(uname -s)" = Linux ]; then
    if [ -n "${1:-}" ]; then
        bit=$1
    else
        case "$(uname -m)" in
            aarch64|arm64) bit=arm64 ;;
            arm|armv*l) bit=arm32 ;;
            i[3-6]86) bit=32 ;;
        esac
    fi
fi
case "$bit" in 32|64|arm32|arm64) ;; *) echo "Expected 32, 64, arm32 or arm64: $bit" >&2; exit 1 ;; esac
"$CLOUD_REBUILD" NetSender "$bit" lib release same
"$CLOUD_REBUILD" CDump "$bit" lib release same
