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

thirdparty="${XUEYELINGSHUANG}tools/thirdparty.sh"
platform=$(bash "$thirdparty" --target-platform "$1") || exit 1
vendors=(ffmpeg soundtouch-2.4.1)
if [[ ( $platform == linux || $platform == arm ) && -n ${LUMAPLAYER_DEPS_ROOT:-} ]]; then
    # The player's Linux package supplies an SDK with replaceable shared media libraries.
    sdk=${CLOUD_REBUILD_SDK_ROOT:-$XUEYELINGSHUANG}
    mkdir -p "$sdk/include" "$sdk/lib" || exit 1
    for headers in ffmpeg soundtouch; do
        [[ -d "$LUMAPLAYER_DEPS_ROOT/include/$headers" ]] || exit 1
        if [[ ! "$sdk/include/$headers" -ef "$LUMAPLAYER_DEPS_ROOT/include/$headers" ]]; then
            mkdir -p "$sdk/include/$headers" || exit 1
            cp -R "$LUMAPLAYER_DEPS_ROOT/include/$headers/." "$sdk/include/$headers/" || exit 1
        fi
    done
    for name in avformat avcodec swscale swresample avutil SoundTouchDLL; do
        shared="$LUMAPLAYER_DEPS_ROOT/lib/lib$name.so"
        [[ -s "$shared" ]] || { echo "Missing Linux media SDK library: $shared" >&2; exit 1; }
        if [[ ! "$sdk/lib" -ef "$LUMAPLAYER_DEPS_ROOT/lib" ]]; then
            for file in "$shared" "$shared".*; do
                [[ -f "$file" ]] || continue
                real=$(readlink -f "$file") || exit 1
                cp -f "$real" "$sdk/lib/${real##*/}" || exit 1
                if [[ ${file##*/} != ${real##*/} ]]; then
                    ln -sfn "${real##*/}" "$sdk/lib/${file##*/}" || exit 1
                fi
            done
        fi
        librariesrely+=($'link\t'"lib$name.so")
    done
    vendors=()
elif [[ $platform == windows ]]; then
    #--------------------------------------------------------------------
    CStringManager_bit=$1
    CStringManager_dlllib=$2
    CStringManager_debugRelease=$3
    CStringManager_allSame=$4
    if [[ $4 != only ]]; then
        "$CLOUD_REBUILD" CStringManager "$CStringManager_bit" "$CStringManager_dlllib" "$CStringManager_debugRelease" "$CStringManager_allSame" || exit 1
    fi
    librariesrely+=($'project\tCStringManager\t'"$CStringManager_dlllib")
    linkage=dll
else
    linkage=lib
    vendors+=(openh264)
fi
# The x64 Release SDK supports both import libraries and explicitly named static archives.
if [[ $platform == windows && $1 == 64 && $2 == lib && $3 == release ]]; then
    for static_vendor in ffmpeg openh264 zlib; do
        bash "$thirdparty" --libraries-only "$static_vendor" "$1" lib "$3" "$4" || exit 1
    done
fi
for vendor in "${vendors[@]}"; do
    records=$(bash "$thirdparty" --print-rely "$vendor" "$1" "$linkage" "$3" "$4") || exit 1
    while IFS= read -r record; do
        if [[ -n $record ]]; then librariesrely+=("$record"); fi
    done <<< "$records"
done

printf 'CLOUD_REBUILD_LIBRARIESRELY\t%s\n' "${librariesrely[@]}" return