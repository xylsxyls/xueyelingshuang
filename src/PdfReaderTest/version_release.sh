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
"$CLOUD_REBUILD" PdfEngine "$bit" dll release same
"$CLOUD_REBUILD" ReadWriteMutex "$bit" dll release same
"$CLOUD_REBUILD" IntDateTime "$bit" dll release only
"$CLOUD_REBUILD" LogManager "$bit" dll release only
"$CLOUD_REBUILD" CTaskThreadManager "$bit" dll release same
"$CLOUD_REBUILD" LockFreeQueue "$bit" dll release same
# Account client-only on MSBuild; do not package server storage with the desktop UI.
"$CLOUD_REBUILD" NetSender "$bit" dll release same
"$CLOUD_REBUILD" Account "$bit" dll release only
"$CLOUD_REBUILD" PdfReaderCore "$bit" dll release only
"$CLOUD_REBUILD" QssString "$bit" dll release only
"$CLOUD_REBUILD" EO_XmlSax2Parser "$bit" dll release same
"$CLOUD_REBUILD" QtControls "$bit" dll release only
"$CLOUD_REBUILD" ManagerBase "$bit" dll release same
"$CLOUD_REBUILD" DialogManager "$bit" dll release only