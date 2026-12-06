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
    "$CLOUD_REBUILD" CStringManager "$CStringManager_bit" "$CStringManager_dlllib" "$CStringManager_debugRelease" "$CStringManager_allSame" || exit 1
fi
librariesrely+=($'project\tCStringManager\t'"$CStringManager_dlllib")

#--------------------------------------------------------------------
FFmpegCpp_bit=$1
FFmpegCpp_dlllib=$2
FFmpegCpp_debugRelease=$3
FFmpegCpp_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" FFmpegCpp "$FFmpegCpp_bit" "$FFmpegCpp_dlllib" "$FFmpegCpp_debugRelease" "$FFmpegCpp_allSame" || exit 1
fi
librariesrely+=($'project\tFFmpegCpp\t'"$FFmpegCpp_dlllib")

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
LockFreeQueue_bit=$1
LockFreeQueue_dlllib=$2
LockFreeQueue_debugRelease=$3
LockFreeQueue_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" LockFreeQueue "$LockFreeQueue_bit" "$LockFreeQueue_dlllib" "$LockFreeQueue_debugRelease" "$LockFreeQueue_allSame" || exit 1
fi
librariesrely+=($'project\tLockFreeQueue\t'"$LockFreeQueue_dlllib")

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
KissFFTCpp_bit=$1
KissFFTCpp_dlllib=$2
KissFFTCpp_debugRelease=$3
KissFFTCpp_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" KissFFTCpp "$KissFFTCpp_bit" "$KissFFTCpp_dlllib" "$KissFFTCpp_debugRelease" "$KissFFTCpp_allSame" || exit 1
fi
librariesrely+=($'project\tKissFFTCpp\t'"$KissFFTCpp_dlllib")

thirdparty="${XUEYELINGSHUANG}tools/thirdparty.sh"
platform=$(bash "$thirdparty" --target-platform "$1") || exit 1
if [[ $platform == windows && $1 != 64 ]]; then
    echo 'The bundled ONNX Runtime requires Windows x64.' >&2
    exit 1
fi
root=$(cd "$(dirname "$thirdparty")/.." && pwd) || exit 1
sdk=${CLOUD_REBUILD_SDK_ROOT:-$root}
assets="$root/tools/karaoke"
karaoke="$sdk/lib/karaoke"

bash "$thirdparty" --headers-only miniaudio "$@" || exit 1
mkdir -p "$sdk/lib" || exit 1
cp -f -- "$assets/models/UVR-MDX-NET-Inst_HQ_5.onnx" "$sdk/lib/" || exit 1
if [[ $platform == windows ]]; then
    # 运行库按名称动态加载，私有部署目录中还需保留模型和许可证。
    mkdir -p "$karaoke" || exit 1
    staging=$(mktemp -d "$karaoke/.runtime.XXXXXXXX") || exit 1
    trap 'rm -rf -- "$staging"' EXIT
    CLOUD_REBUILD_SDK_ROOT="$staging" THIRDPARTY_CRT=md THIRDPARTY_INCLUDE_NAME=onnxruntime \
        bash "$thirdparty" directml-1.24.4 "$1" dll "$3" "$4" || exit 1
    if [[ -d $staging/lib ]]; then
        mkdir -p "$sdk/include/onnxruntime" "$karaoke/licenses" || exit 1
        mv -f -- "$staging/include/onnxruntime/"*.h "$sdk/include/onnxruntime/" || exit 1
        mv -f -- "$staging/lib/"*.txt "$karaoke/licenses/" || exit 1
        mv -f -- "$staging/lib/"* "$karaoke/" || exit 1
    fi
else
    bash "$thirdparty" --headers-only onnxruntime "$@" || exit 1
fi

printf 'CLOUD_REBUILD_LIBRARIESRELY\t%s\n' "${librariesrely[@]}" return
