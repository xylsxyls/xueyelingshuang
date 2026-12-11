librariesrely=()

:<<!EOF!
#--------------------------------------------------------------------
DllRelyTest_bit=$1
DllRelyTest_dlllib=$2
DllRelyTest_debugRelease=$3
DllRelyTest_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" DllRelyTest "$DllRelyTest_bit" "$DllRelyTest_dlllib" "$DllRelyTest_debugRelease" "$DllRelyTest_allSame"
fi
librariesrely+=($'project\tDllRelyTest\t'"$DllRelyTest_dlllib")
!EOF!

#--------------------------------------------------------------------
CStringManager_bit=$1
CStringManager_dlllib=$2
CStringManager_debugRelease=$3
CStringManager_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" CStringManager "$CStringManager_bit" "$CStringManager_dlllib" "$CStringManager_debugRelease" "$CStringManager_allSame"
fi
librariesrely+=($'project\tCStringManager\t'"$CStringManager_dlllib")

#--------------------------------------------------------------------
CSystem_bit=$1
CSystem_dlllib=$2
CSystem_debugRelease=$3
CSystem_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" CSystem "$CSystem_bit" "$CSystem_dlllib" "$CSystem_debugRelease" "$CSystem_allSame"
fi
librariesrely+=($'project\tCSystem\t'"$CSystem_dlllib")

sdk=${CLOUD_REBUILD_SDK_ROOT:-${XUEYELINGSHUANG:?}}
if [[ -n ${PDFIUM_LIBRARY:-} && ( "${OS:-}" != Windows_NT || "$1" != 32 && "$1" != 64 ) ]]; then
    [[ -f "$PDFIUM_LIBRARY" ]] || { echo "Missing prepared PDFIUM_LIBRARY" >&2; exit 1; }
    headers=${PDFIUM_HEADERS:-${PDFIUM_TOOLS_DIR:-${XUEYELINGSHUANG%/}/tools}/pdfium/include}
    [[ -s $headers/fpdfview.h ]] || { echo "Missing PDFium headers in $headers" >&2; exit 1; }
    mkdir -p "$sdk/lib" || exit 1
    if [[ ! "$PDFIUM_LIBRARY" -ef "$sdk/lib/${PDFIUM_LIBRARY##*/}" ]]; then
        cp -L -- "$PDFIUM_LIBRARY" "$sdk/lib/" || exit 1
    fi
else
    thirdparty="${PDFIUM_TOOLS_DIR:-${XUEYELINGSHUANG}tools}/thirdparty.sh"
    # Standalone packagers identify x86 Linux explicitly, including on cross-build hosts.
    case "$1" in
        linux-amd64) selection=(linux dynamic x64 "$3") ;;
        linux-i386) selection=(linux dynamic x86 "$3") ;;
        *) selection=("$1" dll "$3" "$4") ;;
    esac
    records=$(bash "$thirdparty" --print-rely pdfium "${selection[@]}") || exit 1
    while IFS= read -r record; do
        if [[ -n $record ]]; then librariesrely+=("$record"); fi
    done <<< "$records"
fi

printf 'CLOUD_REBUILD_LIBRARIESRELY\t%s\n' "${librariesrely[@]}" return
