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

# 手工维护 Windows x64 MT 播放库。常规 version 构建使用下方的预编译库复制步骤。
if [[ ${1:-} == --rebuild-playback-ffmpeg ]]; then
    set -eu
    if [[ $# != 2 || -z ${2:-} ]]; then
        echo 'Usage: bash before_LumaPlayerCore.sh --rebuild-playback-ffmpeg <build-directory> (VS2013 x64 developer shell)' >&2
        exit 2
    fi
    for tool in cl nasm pkg-config make cygpath; do
        command -v "$tool" >/dev/null || { echo "Missing: $tool" >&2; exit 1; }
    done
    root=$(cd "$(dirname "$0")/../../.." && pwd)
    mkdir -p -- "$2"
    work=$(mktemp -d "$2/lumaplayer-ffmpeg.XXXXXXXX")
    work=$(cd "$work" && pwd)
    tar -xf "$root/tools/ffmpeg/ffmpeg-6.1.6.tar.xz" -C "$work"
    mkdir "$work/build"
    cd "$work/build"
    include_path=$(cygpath -m "$root/tools/openh264/include")
    library_path=$(cygpath -m "$root/tools/openh264/lib/windows/mt/static/x64")
    cat > "$work/openh264.pc" <<EOF
Name: openh264
Description: OpenH264
Version: 2.6.0
Libs: -L"$library_path" -lopenh264
Cflags: -I"$include_path"
EOF
    export PKG_CONFIG_PATH
    PKG_CONFIG_PATH=$(cygpath -m "$work")
    bash ../ffmpeg-6.1.6/configure --prefix="$PWD/install" \
        --toolchain=msvc --arch=x86_64 --target-os=win64 --enable-cross-compile \
        --enable-shared --disable-static --disable-programs --disable-doc --disable-debug \
        --enable-x86asm --enable-w32threads --extra-cflags='-MT -D__func__=__FUNCTION__' \
        --disable-autodetect --disable-avdevice --disable-avfilter --disable-postproc \
        --disable-hwaccels --disable-mediafoundation --disable-d3d11va --disable-dxva2 \
        --disable-bzlib --disable-iconv --disable-lzma --disable-zlib --disable-everything \
        --enable-avcodec --enable-avformat --enable-avutil --enable-swresample --enable-swscale \
        --enable-protocol=file,pipe \
        --enable-demuxer=aac,avi,flv,h264,hevc,image2,image2pipe,matroska,mjpeg,mov,mp3,mpegts,mpegvideo,wav \
        --enable-muxer=adts,avi,flv,image2,image2pipe,matroska,mjpeg,mp3,mp4,mpegts,null,wav \
        --enable-decoder=aac,bmp,h264,hevc,mjpeg,mp3,mpeg4,pcm_s16be,pcm_s16le,pcm_u8,rawvideo \
        --enable-libopenh264 --enable-encoder=aac,bmp,mjpeg,mpeg4,pcm_s16be,pcm_s16le,pcm_u8,rawvideo,libopenh264 \
        --enable-parser=aac,h264,hevc,mjpeg,mpeg4video,mpegaudio \
        --enable-bsf=aac_adtstoasc,extract_extradata,h264_mp4toannexb,hevc_mp4toannexb
    grep -qx '#define HAVE_X86ASM 1' config.h && grep -qx '#define HAVE_W32THREADS 1' config.h || exit 1
    # 中文 VS2013 的 RC 无法解析本地化的编译器标识。保留编译器版本数字。
    sed -E -i 's/^#define CC_IDENT .* ([0-9]+\.[0-9]+\.[0-9]+).*$/#define CC_IDENT "Microsoft C\/C++ \1"/' config.h
    # VS2013 CRT 缺少线程等待所需的 timespec。此声明只用于编译本组 FFmpeg DLL。
    cat > vs12-time.h <<'EOF'
#if defined(_MSC_VER) && _MSC_VER < 1900
#include <time.h>
struct timespec { time_t tv_sec; long tv_nsec; };
#endif
EOF
    export CL="-FIvs12-time.h"
    make -j"${JOBS:-4}" install-libs
    printf 'LumaPlayer FFmpeg DLLs: %s/install/bin\n' "$PWD"
    exit 0
fi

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
FFmpegCpp_bit=$1
FFmpegCpp_dlllib=$2
FFmpegCpp_debugRelease=$3
FFmpegCpp_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" FFmpegCpp "$FFmpegCpp_bit" "$FFmpegCpp_dlllib" "$FFmpegCpp_debugRelease" "$FFmpegCpp_allSame"
fi
librariesrely+=($'project\tFFmpegCpp\t'"$FFmpegCpp_dlllib")

#--------------------------------------------------------------------
CTaskThreadManager_bit=$1
CTaskThreadManager_dlllib=$2
CTaskThreadManager_debugRelease=$3
CTaskThreadManager_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" CTaskThreadManager "$CTaskThreadManager_bit" "$CTaskThreadManager_dlllib" "$CTaskThreadManager_debugRelease" "$CTaskThreadManager_allSame"
fi
librariesrely+=($'project\tCTaskThreadManager\t'"$CTaskThreadManager_dlllib")

#--------------------------------------------------------------------
LockFreeQueue_bit=$1
LockFreeQueue_dlllib=$2
LockFreeQueue_debugRelease=$3
LockFreeQueue_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" LockFreeQueue "$LockFreeQueue_bit" "$LockFreeQueue_dlllib" "$LockFreeQueue_debugRelease" "$LockFreeQueue_allSame"
fi
librariesrely+=($'project\tLockFreeQueue\t'"$LockFreeQueue_dlllib")

#--------------------------------------------------------------------
LockFreeHashMap_bit=$1
LockFreeHashMap_dlllib=$2
LockFreeHashMap_debugRelease=$3
LockFreeHashMap_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" LockFreeHashMap "$LockFreeHashMap_bit" "$LockFreeHashMap_dlllib" "$LockFreeHashMap_debugRelease" "$LockFreeHashMap_allSame"
fi
librariesrely+=($'project\tLockFreeHashMap\t'"$LockFreeHashMap_dlllib")

#--------------------------------------------------------------------
LogManager_bit=$1
LogManager_dlllib=$2
LogManager_debugRelease=$3
LogManager_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" LogManager "$LogManager_bit" "$LogManager_dlllib" "$LogManager_debugRelease" "$LogManager_allSame"
fi
librariesrely+=($'project\tLogManager\t'"$LogManager_dlllib")

#--------------------------------------------------------------------
KissFFTCpp_bit=$1
KissFFTCpp_dlllib=$2
KissFFTCpp_debugRelease=$3
KissFFTCpp_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" KissFFTCpp "$KissFFTCpp_bit" "$KissFFTCpp_dlllib" "$KissFFTCpp_debugRelease" "$KissFFTCpp_allSame"
fi
librariesrely+=($'project\tKissFFTCpp\t'"$KissFFTCpp_dlllib")

#--------------------------------------------------------------------
Semaphore_bit=$1
Semaphore_dlllib=$2
Semaphore_debugRelease=$3
Semaphore_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" Semaphore "$Semaphore_bit" "$Semaphore_dlllib" "$Semaphore_debugRelease" "$Semaphore_allSame"
fi
librariesrely+=($'project\tSemaphore\t'"$Semaphore_dlllib")

#--------------------------------------------------------------------
CSystem_bit=$1
CSystem_dlllib=$2
CSystem_debugRelease=$3
CSystem_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" CSystem "$CSystem_bit" "$CSystem_dlllib" "$CSystem_debugRelease" "$CSystem_allSame"
fi
librariesrely+=($'project\tCSystem\t'"$CSystem_dlllib")

thirdparty="${XUEYELINGSHUANG}tools/thirdparty.sh"
platform=$(bash "$thirdparty" --target-platform "$1") || exit 1
if [[ $platform == windows && $1 != 64 ]]; then
    echo 'The bundled ONNX Runtime requires Windows x64.' >&2
    exit 1
fi
root=$(cd "$(dirname "$thirdparty")/.." && pwd) || exit 1
sdk=${CLOUD_REBUILD_SDK_ROOT:-$root}
assets="$root/tools/karaoke"

bash "$thirdparty" --headers-only miniaudio "$@" || exit 1
mkdir -p "$sdk/lib" || exit 1
cp -f -- "$assets/model/UVR-MDX-NET-Inst_HQ_5.onnx" "$sdk/lib/" || exit 1
# Release x64 的 FFmpegCpp 默认链接 MT。五个 FFmpeg DLL 必须来自同一配置。
if [[ $platform == windows && $1 == 64 && $3 == release && ${THIRDPARTY_CRT:-mt} == mt ]]; then
    playback="$root/tools/ffmpeg/lib/windows/mt/dynamic/x64/lumaplayer"
    for component in avcodec-60 avformat-60 avutil-58 swresample-4 swscale-7; do
        cp -f -- "$playback/$component.dll" "$sdk/lib/" || exit 1
    done
fi
if [[ $platform == windows ]]; then
    THIRDPARTY_CRT=md bash "$thirdparty" onnxruntime "$1" dll "$3" "$4" || exit 1
    cp -f -- "$root/tools/directml/lib/windows/md/dynamic/x64/release/DirectML.dll" "$sdk/lib/" || exit 1
elif [[ $platform == linux || $platform == arm ]]; then
    bash "$thirdparty" onnxruntime "$1" dll "$3" "$4" || exit 1
    # The ARM32 distribution already publishes its unversioned SONAME.
    if [[ $1 != arm32 ]]; then
        ln -sfn libonnxruntime.so.1.24.4 "$sdk/lib/libonnxruntime.so.1" || exit 1
        ln -sfn libonnxruntime.so.1 "$sdk/lib/libonnxruntime.so" || exit 1
    fi
else
    # These kits supply the runtime separately and use the same public C API.
    mkdir -p "$sdk/include/onnxruntime" || exit 1
    cp -f -- "$root/tools/onnxruntime/include/"*.h "$sdk/include/onnxruntime/" || exit 1
fi

printf 'CLOUD_REBUILD_LIBRARIESRELY\t%s\n' "${librariesrely[@]}" return
