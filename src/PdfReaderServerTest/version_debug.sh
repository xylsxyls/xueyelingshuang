bit=${1:-}
if [ -z "$bit" ]; then
    case "$(uname -s)-$(uname -m)" in
        Linux-aarch64|Linux-arm64) bit=arm64 ;;
        Linux-armv*|Linux-arm) bit=arm32 ;;
        Linux-x86_64|Linux-amd64) bit=64 ;;
        Linux-i?86) bit=32 ;;
        *) bit=32 ;;
    esac
fi
case "$bit" in 32|64|arm32|arm64) ;; *) echo "Unsupported architecture: $bit" >&2; exit 2 ;; esac
"$CLOUD_REBUILD" NetSender "$bit" dll debug same || exit $?
"$CLOUD_REBUILD" CDump "$bit" dll debug same || exit $?
"$CLOUD_REBUILD" PdfEngine "$bit" dll debug same || exit $?
"$CLOUD_REBUILD" LogManager "$bit" dll debug same || exit $?
"$CLOUD_REBUILD" Account "$bit" dll debug only || exit $?
"$CLOUD_REBUILD" PdfReaderCore "$bit" dll debug only || exit $?