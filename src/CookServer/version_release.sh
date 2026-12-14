#!/bin/sh
set -e
cook_bit=64
cook_database_link=dll
cook_database_scope=librely
case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) cook_database_link=lib; cook_database_scope=same ;; esac
if [ "$(uname -s)" = Linux ]; then
    case "$(uname -m)" in aarch64|arm64) cook_bit=arm64 ;; esac
    cook_bit=${1:-$cook_bit}
    case "$cook_bit" in
        64|arm64) cook_database_link=lib; cook_database_scope=same ;;
    esac
fi

"$CLOUD_REBUILD" CStringManager "$cook_bit" lib release same
"$CLOUD_REBUILD" CSystem "$cook_bit" lib release same
"$CLOUD_REBUILD" Semaphore "$cook_bit" lib release same
"$CLOUD_REBUILD" SharedMemory "$cook_bit" lib release same
"$CLOUD_REBUILD" LockFreeQueue "$cook_bit" lib release same
"$CLOUD_REBUILD" LockFreeMap "$cook_bit" lib release same
"$CLOUD_REBUILD" LockFreeHashMap "$cook_bit" lib release same
"$CLOUD_REBUILD" CTaskThreadManager "$cook_bit" lib release same
"$CLOUD_REBUILD" Compress "$cook_bit" lib release same
"$CLOUD_REBUILD" CorrespondParam "$cook_bit" lib release same
"$CLOUD_REBUILD" ProcessWork "$cook_bit" lib release same
"$CLOUD_REBUILD" CDump "$cook_bit" lib release same
"$CLOUD_REBUILD" Variant "$cook_bit" lib release same
"$CLOUD_REBUILD" ProtoMessageManager "$cook_bit" lib release same
"$CLOUD_REBUILD" NetChannel "$cook_bit" lib release same
"$CLOUD_REBUILD" CEncodeDecode "$cook_bit" lib release same
"$CLOUD_REBUILD" NetInterface "$cook_bit" lib release same
"$CLOUD_REBUILD" LibuvTcp "$cook_bit" lib release same
"$CLOUD_REBUILD" NetPeer "$cook_bit" lib release same
"$CLOUD_REBUILD" NetWork "$cook_bit" lib release same
"$CLOUD_REBUILD" NetSender "$cook_bit" lib release same
"$CLOUD_REBUILD" Cini "$cook_bit" lib release same
"$CLOUD_REBUILD" IntDateTime "$cook_bit" lib release same
"$CLOUD_REBUILD" LogManager "$cook_bit" lib release same
"$CLOUD_REBUILD" RapidJsonCpp "$cook_bit" lib release same
"$CLOUD_REBUILD" HttpService "$cook_bit" lib release same
"$CLOUD_REBUILD" MysqlCpp "$cook_bit" "$cook_database_link" release "$cook_database_scope"
"$CLOUD_REBUILD" FFmpegCpp "$cook_bit" lib release same
"$CLOUD_REBUILD" HiRedis "$cook_bit" "$cook_database_link" release "$cook_database_scope"

if [ "$(uname -s)" = Linux ] && [ "$cook_database_link" = lib ]; then
    # Build CivetWeb against static OpenSSL and enable PNG/JPEG covers in FFmpeg.
    (
        set -eu
        cook_work=$(mktemp -d)
        trap 'rm -rf -- "$cook_work"' EXIT
        case "$cook_bit" in 64) cook_arch=x86_64 ;; arm64) cook_arch=aarch64 ;; esac
        root=$(cd "$(dirname "$0")/../.." && pwd)
        sdk=$(cd "${CLOUD_REBUILD_SDK_ROOT:-$root}" && pwd)
        prefix=
        if [ "$(uname -m)" != "$cook_arch" ]; then prefix="$cook_arch-linux-gnu-"; fi
        cc=${CMAKE_C_COMPILER:-${CC:-${prefix}gcc}}
        cxx=${CMAKE_CXX_COMPILER:-${CXX:-${prefix}g++}}
        bash "$root/tools/thirdparty.sh" zlib "$cook_bit" lib release same

        set --
        if [ -n "${CMAKE_SYSROOT:-}" ]; then set -- "--sysroot=$CMAKE_SYSROOT"; fi
        tar -xJf "$root/tools/civetweb/civetweb-1.11.tar.xz" -C "$cook_work"
        "$cc" "$@" -c -O2 -fPIC -DUSE_WEBSOCKET -DNO_SSL_DL -I"$sdk/include" \
            -I"$cook_work/civetweb-1.11/include" "$cook_work/civetweb-1.11/src/civetweb.c" -o "$cook_work/civetweb.o"
        "${AR:-${prefix}ar}" rcs "$cook_work/libcivetweb.a" "$cook_work/civetweb.o"
        tar -xJf "$root/tools/ffmpeg/ffmpeg-6.1.6.tar.xz" -C "$cook_work" --strip-components=1
        cd "$cook_work"
        # The source package was archived on Windows and has no Unix execute bits.
        chmod +x configure ffbuild/*.sh
        cat > openh264.pc <<PC
Name: openh264
Description: OpenH264
Version: 2.6.0
Libs: -L"$sdk/lib" -lopenh264
Cflags: -I"$sdk/include/openh264"
PC
        export PKG_CONFIG_LIBDIR="$cook_work" PKG_CONFIG_PATH=
        ./configure "$@" --prefix="$cook_work/install" --enable-cross-compile --target-os=linux --arch="$cook_arch" \
            --cc="$cc" --cxx="$cxx" --ld="$cxx" --ar="${AR:-${prefix}ar}" --ranlib="${RANLIB:-${prefix}ranlib}" \
            --extra-cflags="-I$sdk/include/zlib" --extra-ldflags="-L$sdk/lib" --extra-libs="-lm -lpthread" \
            --enable-pic --enable-static --disable-shared --disable-autodetect --disable-doc --disable-programs \
            --disable-debug --disable-avfilter --disable-avdevice --disable-postproc --disable-everything \
            --enable-libopenh264 --enable-zlib --enable-protocol=file,pipe \
            --enable-demuxer=aac,avi,flv,h264,hevc,image2,image2pipe,image_png_pipe,image_jpeg_pipe,image_bmp_pipe,matroska,mjpeg,mov,mp3,mpegts,mpegvideo,wav \
            --enable-muxer=adts,avi,flv,image2,matroska,mjpeg,mov,mp3,mp4,mpegts,null,wav \
            --enable-decoder=aac,bmp,h264,hevc,mjpeg,mp3,mpeg4,pcm_s16be,pcm_s16le,pcm_u8,png,rawvideo \
            --enable-encoder=aac,bmp,mjpeg,mpeg4,pcm_s16be,pcm_s16le,pcm_u8,png,rawvideo,libopenh264 \
            --enable-parser=aac,h264,hevc,mjpeg,mpegaudio,mpeg4video,png \
            --enable-bsf=aac_adtstoasc,extract_extradata,h264_mp4toannexb,hevc_mp4toannexb
        make -j"${CMAKE_BUILD_PARALLEL_LEVEL:-4}"
        make install-libs
        for name in avcodec avformat avutil swscale swresample; do
            install -m 0644 "install/lib/lib$name.a" "$sdk/lib/lib$name.a"
        done
        install -m 0644 "$cook_work/libcivetweb.a" "$sdk/lib/libcivetweb.a"
    )
fi
