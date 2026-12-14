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
"$CLOUD_REBUILD" PdfEngine "$bit" dll debug same
"$CLOUD_REBUILD" ReadWriteMutex "$bit" dll debug same
"$CLOUD_REBUILD" IntDateTime "$bit" dll debug only
"$CLOUD_REBUILD" LogManager "$bit" dll debug only
"$CLOUD_REBUILD" CDump "$bit" dll debug same
"$CLOUD_REBUILD" CTaskThreadManager "$bit" dll debug same
"$CLOUD_REBUILD" LockFreeQueue "$bit" dll debug same
# Account client-only on MSBuild; do not package server storage with the desktop UI.
"$CLOUD_REBUILD" NetSender "$bit" dll debug same
"$CLOUD_REBUILD" Account "$bit" dll debug only
"$CLOUD_REBUILD" PdfReaderCore "$bit" dll debug only
"$CLOUD_REBUILD" QssString "$bit" dll debug only
"$CLOUD_REBUILD" EO_XmlSax2Parser "$bit" dll debug same
"$CLOUD_REBUILD" QtControls "$bit" dll debug only
"$CLOUD_REBUILD" ManagerBase "$bit" dll debug same
"$CLOUD_REBUILD" DialogManager "$bit" dll debug only