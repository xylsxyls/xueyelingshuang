bit=${1:-}
if [ -z "$bit" ]; then
    case "$(uname -s)-$(uname -m)" in
        Linux-aarch64|Linux-arm64) bit=arm64 ;;
        Linux-armv*|Linux-arm) bit=arm32 ;;
        Linux-x86_64|Linux-amd64) bit=64 ;;
        Linux-i?86) bit=32 ;;
        *) bit=64 ;;
    esac
fi
case "$bit" in 32|64|arm32|arm64) ;; *) echo "Unsupported architecture: $bit" >&2; exit 2 ;; esac
"$CLOUD_REBUILD" NetSender "$bit" lib release same || exit $?
"$CLOUD_REBUILD" CDump "$bit" lib release same || exit $?
"$CLOUD_REBUILD" PdfEngine "$bit" lib release same || exit $?
"$CLOUD_REBUILD" LogManager "$bit" lib release same || exit $?
"$CLOUD_REBUILD" Account "$bit" lib release only || exit $?
"$CLOUD_REBUILD" PdfReaderCore "$bit" lib release only || exit $?