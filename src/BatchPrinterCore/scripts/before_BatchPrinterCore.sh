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

# The selected SDK owns the unique NetSender/NetSenderAPI.h entry.
case "$1" in
    android*|iOS-*) default_sender=NetWork ;;
    *) default_sender=NetSender ;;
esac
batchprinter_sender=${BATCHPRINTER_SENDER_TARGET:-$default_sender}
case "$batchprinter_sender" in
    NetSender|NetWork) ;;
    *) echo "Unsupported BatchPrinterCore gateway provider: $batchprinter_sender" >&2; exit 2 ;;
esac

#--------------------------------------------------------------------
CStringManager_bit=$1
CStringManager_dlllib=$2
CStringManager_debugRelease=$3
CStringManager_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" CStringManager "$CStringManager_bit" "$CStringManager_dlllib" "$CStringManager_debugRelease" "$CStringManager_allSame" || exit 1
fi
librariesrely+=($'project\tCStringManager\t'"$CStringManager_dlllib")

#--------------------------------------------------------------------
CSystem_bit=$1
CSystem_dlllib=$2
CSystem_debugRelease=$3
CSystem_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" CSystem "$CSystem_bit" "$CSystem_dlllib" "$CSystem_debugRelease" "$CSystem_allSame" || exit 1
fi
librariesrely+=($'project\tCSystem\t'"$CSystem_dlllib")

#--------------------------------------------------------------------
PdfEngine_bit=$1
PdfEngine_dlllib=$2
PdfEngine_debugRelease=$3
PdfEngine_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" PdfEngine "$PdfEngine_bit" "$PdfEngine_dlllib" "$PdfEngine_debugRelease" "$PdfEngine_allSame" || exit 1
fi
librariesrely+=($'project\tPdfEngine\t'"$PdfEngine_dlllib")

#--------------------------------------------------------------------
LogManager_bit=$1
LogManager_dlllib=$2
LogManager_debugRelease=$3
LogManager_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" LogManager "$LogManager_bit" "$LogManager_dlllib" "$LogManager_debugRelease" "$LogManager_allSame" || exit 1
fi
librariesrely+=($'project\tLogManager\t'"$LogManager_dlllib")

#--------------------------------------------------------------------
LockFreeMap_bit=$1
LockFreeMap_dlllib=$2
LockFreeMap_debugRelease=$3
LockFreeMap_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" LockFreeMap "$LockFreeMap_bit" "$LockFreeMap_dlllib" "$LockFreeMap_debugRelease" "$LockFreeMap_allSame" || exit 1
fi
librariesrely+=($'project\tLockFreeMap\t'"$LockFreeMap_dlllib")

#--------------------------------------------------------------------
LockFreeQueue_bit=$1
LockFreeQueue_dlllib=$2
LockFreeQueue_debugRelease=$3
LockFreeQueue_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" LockFreeQueue "$LockFreeQueue_bit" "$LockFreeQueue_dlllib" "$LockFreeQueue_debugRelease" "$LockFreeQueue_allSame" || exit 1
fi
librariesrely+=($'project\tLockFreeQueue\t'"$LockFreeQueue_dlllib")

#--------------------------------------------------------------------
Semaphore_bit=$1
Semaphore_dlllib=$2
Semaphore_debugRelease=$3
Semaphore_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" Semaphore "$Semaphore_bit" "$Semaphore_dlllib" "$Semaphore_debugRelease" "$Semaphore_allSame" || exit 1
fi
librariesrely+=($'project\tSemaphore\t'"$Semaphore_dlllib")

#--------------------------------------------------------------------
CTaskThreadManager_bit=$1
CTaskThreadManager_dlllib=$2
CTaskThreadManager_debugRelease=$3
CTaskThreadManager_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" CTaskThreadManager "$CTaskThreadManager_bit" "$CTaskThreadManager_dlllib" "$CTaskThreadManager_debugRelease" "$CTaskThreadManager_allSame" || exit 1
fi
librariesrely+=($'project\tCTaskThreadManager\t'"$CTaskThreadManager_dlllib")

#--------------------------------------------------------------------
CorrespondParam_bit=$1
CorrespondParam_dlllib=$2
CorrespondParam_debugRelease=$3
CorrespondParam_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" CorrespondParam "$CorrespondParam_bit" "$CorrespondParam_dlllib" "$CorrespondParam_debugRelease" "$CorrespondParam_allSame" || exit 1
fi
librariesrely+=($'project\tCorrespondParam\t'"$CorrespondParam_dlllib")

#--------------------------------------------------------------------
NetInterface_bit=$1
NetInterface_dlllib=$2
NetInterface_debugRelease=$3
NetInterface_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" NetInterface "$NetInterface_bit" "$NetInterface_dlllib" "$NetInterface_debugRelease" "$NetInterface_allSame" || exit 1
fi
librariesrely+=($'project\tNetInterface\t'"$NetInterface_dlllib")

if [[ $batchprinter_sender == NetWork ]]; then
    #--------------------------------------------------------------------
    NetWork_bit=$1
    NetWork_dlllib=$2
    NetWork_debugRelease=$3
    NetWork_allSame=$4
    if [[ $4 != only ]]; then
        "$CLOUD_REBUILD" NetWork "$NetWork_bit" "$NetWork_dlllib" "$NetWork_debugRelease" "$NetWork_allSame" || exit 1
    fi
    librariesrely+=($'project\tNetWork\t'"$NetWork_dlllib")
else
    #--------------------------------------------------------------------
    NetSender_bit=$1
    NetSender_dlllib=$2
    NetSender_debugRelease=$3
    NetSender_allSame=$4
    if [[ $4 != only ]]; then
        "$CLOUD_REBUILD" NetSender "$NetSender_bit" "$NetSender_dlllib" "$NetSender_debugRelease" "$NetSender_allSame" || exit 1
    fi
    librariesrely+=($'project\tNetSender\t'"$NetSender_dlllib")
fi

#--------------------------------------------------------------------
Account_bit=$1
Account_dlllib=$2
Account_debugRelease=$3
Account_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" Account "$Account_bit" "$Account_dlllib" "$Account_debugRelease" "$Account_allSame" || exit 1
fi
librariesrely+=($'project\tAccount\t'"$Account_dlllib")

case "$1" in
    32|64)
        if [[ "${OS:-}" == Windows_NT || "$OSTYPE" == msys* ]]; then
            thirdparty="${XUEYELINGSHUANG}tools/thirdparty.sh"
            records=$(bash "$thirdparty" --print-rely zlib "$1" lib "$3" "$4") || exit 1
            while IFS= read -r record; do
                if [[ -n $record ]]; then librariesrely+=("$record"); fi
            done <<< "$records"
        fi
        ;;
esac
printf 'CLOUD_REBUILD_LIBRARIESRELY\t%s\n' "${librariesrely[@]}" return
