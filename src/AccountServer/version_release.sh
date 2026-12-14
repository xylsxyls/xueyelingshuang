#!/bin/sh
account_bit=64
if [ "$(uname -s)" = Linux ]; then
    set -e
    case "$(uname -m)" in
        aarch64|arm64) account_bit=${1:-arm64} ;;
        x86_64|amd64) account_bit=${1:-64} ;;
        arm*) account_bit=${1:-arm32} ;;
        i?86) account_bit=${1:-32} ;;
    esac
fi
"$CLOUD_REBUILD" NetSender "$account_bit" lib release same
"$CLOUD_REBUILD" CDump "$account_bit" lib release same
"$CLOUD_REBUILD" Cini "$account_bit" lib release same
"$CLOUD_REBUILD" MysqlCpp "$account_bit" lib release same