#!/bin/sh
account_bit=${1:-64}
if [ "$(uname -s)" = Linux ]; then
    case "$(uname -m)" in
        aarch64|arm64) account_bit=${1:-arm64} ;;
        x86_64|amd64) account_bit=${1:-64} ;;
        arm*) account_bit=${1:-arm32} ;;
        i?86) account_bit=${1:-32} ;;
    esac
fi
"$CLOUD_REBUILD" Account "$account_bit" lib release same || exit $?
"$CLOUD_REBUILD" PlatformTest "$account_bit" lib release same || exit $?