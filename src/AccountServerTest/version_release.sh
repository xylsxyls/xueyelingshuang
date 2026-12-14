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
case "$account_bit" in
    x64) account_bit=64 ;;
    Win32) account_bit=32 ;;
    32|64|arm32|arm64|mac-intel64|mac-apple-silicon64) ;;
    *) echo "Unsupported AccountServer target: $account_bit" >&2; exit 2 ;;
esac
"$CLOUD_REBUILD" LibuvTcp "$account_bit" lib release same || exit $?
"$CLOUD_REBUILD" NetWork "$account_bit" lib release same || exit $?
"$CLOUD_REBUILD" NetPeer "$account_bit" lib release only || exit $?
"$CLOUD_REBUILD" NetSender "$account_bit" lib release same || exit $?
"$CLOUD_REBUILD" CDump "$account_bit" lib release same || exit $?
"$CLOUD_REBUILD" Cini "$account_bit" lib release same || exit $?
"$CLOUD_REBUILD" MysqlCpp "$account_bit" dll release librely || exit $?
"$CLOUD_REBUILD" Account "$account_bit" lib release only || exit $?