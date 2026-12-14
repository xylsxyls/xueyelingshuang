#!/bin/sh
# Repository entry: build a native or explicitly selected target and publish beside this script.
# Copies beside compiled products can also package those products directly.
[ -n "${BASH_VERSION:-}" ] || exec bash "$0" "$@"
set -eu

base=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)
host=$(uname -s)
version=1.1
stage=
pending_output=
work=
output_dir=$base

fail()
{
    printf 'Packaging failed: %s\n' "$*" >&2
    exit 1
}

cleanup()
{
    if [ -n "$pending_output" ]; then
        rm -f -- "$pending_output" || return 1
    fi
    if [ -n "$stage" ]; then
        case "$stage" in
            "$base"/.luma-setup.*)
                [ ! -L "$stage" ] && rm -rf -- "$stage" || return 1
                ;;
        esac
    fi
    if [ -n "$work" ]; then
        if [ "$status" -eq 0 ]; then
            rm -rf -- "$work"
        else
            printf 'Build files retained in %s\n' "$work" >&2
        fi
    fi
}
finish()
{
    status=$?
    trap - EXIT
    if ! cleanup; then
        printf 'Packaging failed: temporary directory cleanup failed\n' >&2
        if [ "$status" -eq 0 ]; then
            status=1
        fi
    fi
    if [ "$status" -ne 0 ]; then
        printf 'Packaging exited with status %s.\n' "$status" >&2
    fi
    exit "$status"
}
trap finish EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

require_file()
{
    [ -s "$1" ] || fail "Required local input missing: $1"
}

require_tool()
{
    command -v "$1" >/dev/null 2>&1 || fail "Required packaging tool missing: $1"
}

copy_file()
{
    require_file "$1"
    mkdir -p "$(dirname "$2")"
    cp -p "$1" "$2"
}

require_pe_x64()
{
    require_file "$1"
    set -- "$1" $(od -An -tu1 -j60 -N4 "$1")
    [ "$#" -eq 5 ] || fail 'Invalid PE input'
    offset=$(($2 + $3 * 256 + $4 * 65536 + $5 * 16777216))
    signature=$(od -An -tx1 -j"$offset" -N6 "$1" | tr -d ' \r\n')
    [ "$signature" = 504500006486 ] || fail "Expected a Windows x64 binary: $1"
}

pack_windows()
{
    require_tool cygpath
    require_file "$base/LumaPlayer.iss"
    require_pe_x64 "$base/LumaPlayer1.1.exe"
    # Preflight the same SDK paths used by the Inno script before opening its IDE.
    qt=$(cygpath -u "${QTDIR:-${SystemDrive:-C:}/Qt/Qt5.5.1_64_2013/5.5/msvc2013_64}")
    if [ -n "${VC120DIR:-}" ]; then
        crt=$(cygpath -u "$VC120DIR")
    elif [ -n "${VS120COMNTOOLS:-}" ]; then
        crt=$(cygpath -u "$VS120COMNTOOLS/../../VC/redist/x64/Microsoft.VC120.CRT")
    else
        crt=$(cygpath -u "${SystemDrive:-C:}/Program Files (x86)/Microsoft Visual Studio 12.0/VC/redist/x64/Microsoft.VC120.CRT")
    fi
    for name in Qt5Core Qt5Gui Qt5Widgets Qt5Multimedia Qt5Network Qt5Xml libEGL libGLESv2 opengl32sw; do
        require_pe_x64 "$qt/bin/$name.dll"
    done
    for plugin in platforms/qwindows audio/qtaudio_windows imageformats/qico imageformats/qjpeg; do
        require_pe_x64 "$qt/plugins/$plugin.dll"
    done
    for name in msvcp120 msvcr120; do
        require_pe_x64 "$crt/$name.dll"
    done
    crt14=${VC14DIR:-$tools/平台库/v14/x64}
    crt14=$(cygpath -u "$crt14")
    for name in msvcp140 msvcp140_1 vcruntime140 vcruntime140_1; do
        require_pe_x64 "$crt14/$name.dll"
    done
    QTDIR=$(cygpath -w "$qt")
    VC120DIR=$(cygpath -w "$crt")
    VC14DIR=$(cygpath -w "$crt14")
    LUMAPLAYER_TOOLS=$(cygpath -w "$tools")
    export QTDIR VC120DIR VC14DIR LUMAPLAYER_TOOLS
    compiler=${INNO_COMPILER:-}
    if [ -n "$compiler" ]; then
        compiler=$(cygpath -u "$compiler")
    else
        for location in "${ProgramW6432:-${ProgramFiles:-C:/Program Files}}" \
            "${SystemDrive:-C:}/Program Files (x86)" "${LOCALAPPDATA:-}/Programs"; do
            location=$(cygpath -u "$location")
            for release in 6 7; do
                for name in ISIDE.exe ISCC.exe; do
                    if [ -f "$location/Inno Setup $release/$name" ]; then
                        compiler="$location/Inno Setup $release/$name"
                        break 3
                    fi
                done
            done
        done
        if [ -z "$compiler" ]; then
            compiler=$(command -v ISIDE.exe || command -v ISCC.exe || :)
        fi
    fi
    [ -n "$compiler" ] && [ -f "$compiler" ] ||
        fail 'Install Inno Setup 6.3+ or set INNO_COMPILER to ISIDE.exe/ISCC.exe'
    script=$(cygpath -w "$base/LumaPlayer.iss")
    case "$compiler" in
        *[Ii][Ss][Ii][Dd][Ee].[Ee][Xx][Ee])
            MSYS2_ARG_CONV_EXCL='*' "$compiler" /cc "$script" ||
                fail 'Inno compilation failed; an older installer is not this build'
            ;;
        *[Ii][Ss][Cc][Cc].[Ee][Xx][Ee])
            MSYS2_ARG_CONV_EXCL='*' "$compiler" "$script" ||
                fail 'Inno compilation failed; an older installer is not this build'
            ;;
        *) fail 'INNO_COMPILER must point to ISIDE.exe or ISCC.exe' ;;
    esac
    result="$base/LumaPlayer-$version-Windows-x64-Setup.exe"
}

find_tools()
{
    tools=${LUMAPLAYER_TOOLS:-}
    if [ -n "$tools" ]; then
        case "$host" in MINGW*|MSYS*|CYGWIN*) tools=$(cygpath -u "$tools") ;; esac
    else
        for relative in ../tools ../../tools; do
            if [ -s "$base/$relative/protobuf-3.3.0/LICENSE" ]; then
                tools="$base/$relative"
                break
            fi
        done
    fi
    [ -n "$tools" ] || fail 'Set LUMAPLAYER_TOOLS to the repository tools directory'
    require_file "$tools/protobuf-3.3.0/LICENSE"
}

copy_resources()
{
    destination=$1
    [ -d "$base/res" ] || fail 'Missing local res directory'
    mkdir -p "$destination/res"
    cp -pR "$base/res/." "$destination/res/"
    copy_file "$base/UVR-MDX-NET-Inst_HQ_5.onnx" "$destination/UVR-MDX-NET-Inst_HQ_5.onnx"
    copy_file "$tools/onnxruntime/licenses/onnxruntime-LICENSE.txt" "$destination/licenses/onnxruntime-LICENSE.txt"
    copy_file "$tools/onnxruntime/licenses/onnxruntime-ThirdPartyNotices.txt" "$destination/licenses/onnxruntime-ThirdPartyNotices.txt"
    copy_file "$tools/ffmpeg/LICENSE" "$destination/licenses/FFmpeg-LICENSE.txt"
    copy_file "$tools/kissfft/kissfft-BSD-3-Clause.txt" "$destination/licenses/kissfft-BSD-3-Clause.txt"
    rm -f -- "$destination/res/LGPL库替换及权利说明.txt"
    copy_file "$tools/平台库/Qt5.5.1/licenses/Qt-LGPL_EXCEPTION.txt" "$destination/licenses/Qt-LGPL_EXCEPTION.txt"
    copy_file "$tools/平台库/Qt5.5.1/licenses/Qt-LICENSE.LGPLv21.txt" "$destination/licenses/Qt-LICENSE.LGPLv21.txt"
    copy_file "$tools/平台库/Qt5.5.1/licenses/Qt-LICENSE.LGPLv3.txt" "$destination/licenses/Qt-LICENSE.LGPLv3.txt"
    copy_file "$tools/平台库/Qt5.5.1/licenses/freetype/FTL.TXT" "$destination/licenses/Qt/freetype/FTL.TXT"
    copy_file "$tools/平台库/Qt5.5.1/licenses/harfbuzz/COPYING" "$destination/licenses/Qt/harfbuzz/COPYING"
    copy_file "$tools/平台库/Qt5.5.1/licenses/harfbuzz-ng/COPYING" "$destination/licenses/Qt/harfbuzz-ng/COPYING"
    copy_file "$tools/平台库/Qt5.5.1/licenses/libjpeg/README" "$destination/licenses/Qt/libjpeg/README"
    copy_file "$tools/平台库/Qt5.5.1/licenses/libpng/LICENSE" "$destination/licenses/Qt/libpng/LICENSE"
    copy_file "$tools/平台库/Qt5.5.1/licenses/pcre/LICENCE" "$destination/licenses/Qt/pcre/LICENCE"
    copy_file "$tools/平台库/Qt5.5.1/licenses/zlib/README" "$destination/licenses/Qt/zlib/README"
    copy_file "$tools/平台库/Qt5.5.1/licenses/libtiff/COPYRIGHT" "$destination/licenses/Qt/libtiff/COPYRIGHT"
    copy_file "$tools/平台库/Qt5.5.1/licenses/libwebp/COPYING" "$destination/licenses/Qt/libwebp/COPYING"
    copy_file "$tools/soundtouch-2.4.1/LICENSE" "$destination/licenses/SoundTouch-LICENSE.txt"
    copy_file "$tools/karaoke/LICENSE" "$destination/licenses/UVR-MIT.txt"
    for vendor in protobuf-3.3.0 mbedtls libuv zlib zstandard openh264; do
        copy_file "$tools/$vendor/LICENSE" "$destination/licenses/$vendor/LICENSE"
    done
    copy_file "$tools/libuv/LICENSE-extra" "$destination/licenses/libuv/LICENSE-extra"
    copy_file "$tools/mbedtls/NOTICE.txt" "$destination/licenses/mbedtls/NOTICE.txt"
    copy_file "$tools/miniaudio/LICENSE" "$destination/licenses/miniaudio/LICENSE"
    if [ -n "${LUMA_VENDOR_SDK:-}" ] && [ -d "$LUMA_VENDOR_SDK/licenses" ]; then
        mkdir -p "$destination/licenses/target-sdk"
        cp -R "$LUMA_VENDOR_SDK/licenses/." "$destination/licenses/target-sdk/"
    fi
    case "${target:-}:$host" in
        arm*:*|linux-*:*|:Linux)
            for notice in icu/license.html jasper/LICENSE libmng/LICENSE xkbcommon/COPYING; do
                copy_file "$tools/平台库/Qt5.5.1/licenses/$notice" "$destination/licenses/Qt/$notice"
            done ;;
    esac
}

# Loadable Qt plugins are outside the executable dependency graph.
deploy_linux_qt()
{
    qmake=${LUMAPLAYER_QMAKE:-${qt_sdk:+$qt_sdk/bin/}qmake}
    require_tool "$qmake"
    [ "$("$qmake" -query QT_VERSION)" = 5.5.1 ] || fail 'Select Qt 5.5.1 with LUMAPLAYER_QMAKE'
    qtlib=$(qt_directory QT_INSTALL_LIBS)
    qt_machine=$(od -An -tx1 -j18 -N2 "$qtlib/libQt5Core.so.5" | tr -d ' \r\n')
    [ "$qt_machine" = "$machine" ] || fail "Qt SDK architecture differs from $executable"
    qtplugins=$(qt_directory QT_INSTALL_PLUGINS)
    # Playback uses FFmpeg and QAudioOutput. X11, input methods and image readers
    # are loaded as plugins and are invisible to ldd on the player.
    for plugin in "$qtplugins"/platforms/libqxcb.so "$qtplugins"/audio/*.so \
        "$qtplugins"/xcbglintegrations/*.so "$qtplugins"/platforminputcontexts/*.so \
        "$qtplugins"/imageformats/*.so; do
        [ -f "$plugin" ] || continue
        copy_file "$plugin" "$appdir/usr/plugins/${plugin#"$qtplugins"/}"
    done
    require_file "$appdir/usr/plugins/platforms/libqxcb.so"
    set -- "$appdir/usr/plugins/audio/"*.so
    require_file "$1"
    printf '[Paths]\nPrefix=..\nPlugins=plugins\n' > "$appbin/qt.conf"

    [ -z "${elf_helper:-}" ] || return 0
    for binary in "$appbin/LumaPlayer" "$appbin/libonnxruntime.so" "$appdir"/usr/plugins/*/*.so; do
        LC_ALL=C LD_LIBRARY_PATH="$base:$qtlib" ldd "$binary" > "$stage/dependencies.txt" ||
            fail "Dependency inspection failed: $binary"
        if grep -q 'not found' "$stage/dependencies.txt"; then
            cat "$stage/dependencies.txt" >&2
            fail "Unresolved dependencies: $binary"
        fi
        awk '$2 == "=>" {print $1}' "$stage/dependencies.txt" > "$stage/sonames.txt"
        while IFS= read -r soname; do
            [ ! -e "$appdir/usr/lib/$soname" ] || continue
            if [ -f "$base/$soname" ]; then
                copy_file "$base/$soname" "$appdir/usr/lib/$soname"
            elif [ -f "$qtlib/$soname" ]; then
                copy_file "$qtlib/$soname" "$appdir/usr/lib/$soname"
            fi
        done < "$stage/sonames.txt"
    done
}

build_linux_amd64_release()
{
    for tool in bash cmake dpkg-deb dpkg-shlibdeps dpkg-gensymbols; do require_tool "$tool"; done
    if [ -n "${LUMAPLAYER_QMAKE:-}" ]; then
        qmake=$LUMAPLAYER_QMAKE
    elif [ -n "${QT5GCC64:-}" ]; then
        qmake="$QT5GCC64/bin/qmake"
    elif [ -x "${HOME:-}/Qt5.5.1_64/5.5/gcc_64/bin/qmake" ]; then
        qmake="$HOME/Qt5.5.1_64/5.5/gcc_64/bin/qmake"
    else
        qmake=qmake
    fi
    require_tool "$qmake"
    [ "$("$qmake" -query QT_VERSION)" = 5.5.1 ] || fail 'The amd64 Release build requires Qt 5.5.1'
    QT5GCC64=$("$qmake" -query QT_INSTALL_PREFIX)
    LUMAPLAYER_QMAKE="$QT5GCC64/bin/qmake"
    qt_machine=$(od -An -tx1 -j18 -N2 "$QT5GCC64/lib/libQt5Core.so.5" | tr -d ' \r\n')
    [ "$qt_machine" = 3e00 ] || fail "Expected an x86-64 Qt SDK: $QT5GCC64"
    export QT5GCC64 LUMAPLAYER_QMAKE

    new_work
    printf 'Building LumaPlayer %s amd64 with Qt %s in %s\n' "$version" "$QT5GCC64" "$work"
    # Keep the FFmpeg and SoundTouch ABI replaceable on desktop Linux.
    if [[ -z ${LUMAPLAYER_DEPS_ROOT:-} ]]; then
        build_vendor_sdk "$target" "$tools" "$work/vendor-build" "$work/vendor" media
        LUMAPLAYER_DEPS_ROOT=$work/vendor
    fi
    LUMAPLAYER_DEPS_ROOT=$(cd "$LUMAPLAYER_DEPS_ROOT" && pwd -P)
    export LUMAPLAYER_DEPS_ROOT

    # CloudRebuild creates src/temp and protoc writes beside ProtoMessage.proto.
    # Give both a private tree for this run, using the live sources for all other projects.
    mkdir -p "$work/src" "$work/include" "$work/lib"
    for project in "$root"/src/*; do
        case "${project##*/}" in
            temp) continue ;;
            ProtoMessageManager) cp -R -- "$project" "$work/src/" ;;
            *) ln -s -- "$project" "$work/src/" ;;
        esac
    done
    ln -s -- "$root/tools" "$work/tools"
    XUEYELINGSHUANG="$work/"
    CLOUD_REBUILD_SDK_ROOT=$work
    CLOUD_REBUILD=${CLOUD_REBUILD:-$root/common/CloudRebuild/CloudRebuild1.2}
    require_tool "$CLOUD_REBUILD"
    export XUEYELINGSHUANG CLOUD_REBUILD_SDK_ROOT CLOUD_REBUILD

    # version_release.sh can request the same dependency through multiple parents.
    if command -v ccache >/dev/null 2>&1; then
        CCACHE_DIR=${CCACHE_DIR:-$work/ccache}
        CMAKE_C_COMPILER_LAUNCHER=${CMAKE_C_COMPILER_LAUNCHER:-ccache}
        CMAKE_CXX_COMPILER_LAUNCHER=${CMAKE_CXX_COMPILER_LAUNCHER:-ccache}
        export CCACHE_DIR CMAKE_C_COMPILER_LAUNCHER CMAKE_CXX_COMPILER_LAUNCHER
    fi

    if [ -z "${CMAKE_TOOLCHAIN_FILE:-}" ]; then
        CMAKE_TOOLCHAIN_FILE="$work/toolchain.cmake"
        printf '%s\n' 'set(CMAKE_SYSTEM_NAME Linux)' 'set(CMAKE_SYSTEM_PROCESSOR x86_64)' > "$CMAKE_TOOLCHAIN_FILE"
        export CMAKE_TOOLCHAIN_FILE
    fi
    bash -e "$root/src/LumaPlayer/version_release.sh" </dev/null
    cmake -S "$root/src/LumaPlayer/LumaPlayer" -B "$work/player" \
        -DBIT=64 -DDEBUGRELEASE=release "-DSDK_ROOT=$work" "-DCMAKE_TOOLCHAIN_FILE=$CMAKE_TOOLCHAIN_FILE"
    cmake --build "$work/player" --config Release --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-$(nproc)}"
    base="$work/lib"
}

pack_linux()
{
    require_tool dpkg-deb
    if [ -z "${elf_helper:-}" ]; then require_tool dpkg-shlibdeps; fi
    require_tool cmake
    if [ -z "${elf_helper:-}" ]; then require_tool ldd; fi
    executable="$base/LumaPlayer${version}"
    require_file "$executable"
    [ "$(od -An -tx1 -N4 "$executable" | tr -d ' \r\n')" = 7f454c46 ] || fail 'Linux packaging requires a native ELF player'
    machine=$(od -An -tx1 -j18 -N2 "$executable" | tr -d ' \r\n')
    case "$machine" in
        3e00) architecture=amd64; qt_sdk=${QT5GCC64:-} ;;
        b700) architecture=arm64; qt_sdk=${QT5GCCARM64:-} ;;
        0300) architecture=i386; qt_sdk=${QT5GCC32:-} ;;
        2800) architecture=armhf; qt_sdk=${QT5GCCARM32:-} ;;
        *) fail "Unsupported ELF machine: $machine" ;;
    esac
    require_file "$base/LumaPlayer.png"
    require_file "$base/libonnxruntime.so"
    stage=$(mktemp -d "$base/.luma-setup.XXXXXX")
    package="$stage/debian/lumaplayer"
    appdir="$package/opt/LumaPlayer"
    appbin="$appdir/usr/bin"
    mkdir -p "$appbin" "$appdir/usr/lib" "$appdir/usr/share/applications" "$appdir/usr/share/icons/hicolor/256x256/apps"
    copy_file "$executable" "$appbin/LumaPlayer"
    copy_resources "$appbin"
    printf '%s\n' '本包动态链接 FFmpeg 和 SoundTouch。可在 /opt/LumaPlayer/usr/lib 下替换为同架构、兼容 ABI 的共享库；请保留原有 SONAME。' > "$appbin/licenses/媒体库替换说明.txt"
    # The native build uses FFmpegCpp.so; the kit build links its objects into the player.
    media_consumer="$base/libFFmpegCpp.so"
    [ -f "$media_consumer" ] || media_consumer=$executable
    require_tool readelf
    LC_ALL=C readelf -dW "$media_consumer" > "$stage/media-needed"
    for component in avformat avcodec avutil swresample swscale SoundTouchDLL; do
        grep -Eq "\\(NEEDED\\).*\\[lib${component}\\.so(\\.[^]]+)?\\]" "$stage/media-needed" ||
            fail "Expected a replaceable lib$component.so dependency in $media_consumer"
    done
    for name in CStringManager CSystem CTaskThreadManager Semaphore IntDateTime LogManager CDump QssString QtControls DialogManager EO_XmlSax2Parser LumaPlayerCore KissFFTCpp FFmpegCpp SoundTouchDLL Account NetSender NetChannel NetInterface Compress ProcessWork SharedMemory CEncodeDecode CorrespondParam ProtoMessageManager Variant; do
        for library in "$base/lib$name.so"*; do
            [ ! -e "$library" ] || cp -pP "$library" "$appdir/usr/lib/"
        done
    done
    for library in "$base"/libavcodec.so* "$base"/libavformat.so* "$base"/libavutil.so* "$base"/libswresample.so* "$base"/libswscale.so*; do
        [ ! -e "$library" ] || cp -pP "$library" "$appdir/usr/lib/"
    done
    for library in "$base"/libonnxruntime*.so*; do
        [ ! -e "$library" ] || cp -pP "$library" "$appbin/"
    done
    copy_file "$base/LumaPlayer.png" "$appdir/usr/share/icons/hicolor/256x256/apps/LumaPlayer.png"
    printf '[Desktop Entry]\nType=Application\nName=LumaPlayer\nExec=LumaPlayer %%f\nIcon=LumaPlayer\nTerminal=false\nCategories=AudioVideo;Player;\n' > "$appdir/usr/share/applications/LumaPlayer.desktop"
    if [ -n "${LINUXDEPLOYQT:-}" ] && [ -z "${elf_helper:-}" ]; then
        LD_LIBRARY_PATH="$appdir/usr/lib:$base${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
            "$LINUXDEPLOYQT" "$appdir/usr/share/applications/LumaPlayer.desktop" \
                "-executable=$appbin/libonnxruntime.so" -bundle-non-qt-libs -no-strip -always-overwrite ||
            fail 'Linux runtime deployment failed'
    else
        deploy_linux_qt
    fi

    if [ -n "${elf_helper:-}" ]; then
        case "$architecture" in
            amd64) triplet=x86_64-linux-gnu ;; i386) triplet=i386-linux-gnu ;;
            armhf) triplet=arm-linux-gnueabihf ;; arm64) triplet=aarch64-linux-gnu ;;
        esac
        sysroot=${LUMAPLAYER_SYSROOT:-/}
        depends=$("$elf_helper" "$appdir" "$base" "$qtlib" "$sysroot" "$architecture" "$triplet") ||
            fail "Unable to deploy $architecture runtime libraries from $sysroot"
    fi

    if [ -f "$appdir/usr/plugins/platforminputcontexts/libfcitxplatforminputcontextplugin.so" ]; then
        copy_file "$tools/平台库/Qt5.5.1/licenses/fcitx-qt5/copyright" "$appbin/licenses/Qt/fcitx-qt5/copyright"
    fi

    # Drop build-machine RPATHs before checking the actual package closure.
    cat > "$stage/rpath.cmake" <<'CMAKE'
file(GLOB_RECURSE binaries "${bundle}/usr/*.so*")
list(APPEND binaries "${bundle}/usr/bin/LumaPlayer")
foreach(binary IN LISTS binaries)
    if(NOT IS_SYMLINK "${binary}")
        file(RPATH_REMOVE FILE "${binary}")
    endif()
endforeach()
CMAKE
    cmake "-Dbundle=$appdir" -P "$stage/rpath.cmake"
    mkdir -p "$package/usr/bin" "$package/usr/share/applications" \
        "$package/usr/share/icons/hicolor/256x256/apps" "$package/DEBIAN"
    printf 'Source: lumaplayer\n\nPackage: lumaplayer\nArchitecture: any\n' > "$stage/debian/control"
    set -- "$appbin/LumaPlayer"
    for binary in "$appbin"/libonnxruntime*.so* "$appdir"/usr/lib/*.so* "$appdir"/usr/plugins/*/*.so; do
        [ -f "$binary" ] && [ ! -L "$binary" ] || continue
        set -- "$@" "$binary"
    done
    if [ -z "${elf_helper:-}" ] || { [ "$sysroot" = / ] && [ "$architecture" = "$(dpkg --print-architecture)" ]; }; then
        for binary do
            LC_ALL=C LD_LIBRARY_PATH="$appdir/usr/lib:$appbin" ldd -r "$binary" > "$stage/dependencies.txt" 2>&1 ||
                fail "Dependency inspection failed: $binary"
            if grep -E 'not found|undefined symbol' "$stage/dependencies.txt" >&2; then
                fail "Unresolved dependencies: $binary"
            fi
        done
        # Private SONAMEs such as libIntDateTime.so need a symbols map. A shlibs
        # table can only describe versioned SONAMEs. This map is build-only.
        (
            cd "$stage"
            set --
            for library in debian/lumaplayer/opt/LumaPlayer/usr/lib/*.so*; do
                [ -f "$library" ] && [ ! -L "$library" ] || continue
                set -- "$@" "-e$library"
            done
            dpkg-gensymbols -plumaplayer -Pdebian/lumaplayer -v"$version" -c0 -q "$@"
        )
        # Resolve the canonical loader owner on merged-/usr systems. Its legacy
        # /lib64 path may be diverted even though libc6 supplies the actual ELF.
        interp=$(LC_ALL=C readelf -lW "$appbin/LumaPlayer" | sed -n 's/.*Requesting program interpreter: \([^]]*\)].*/\1/p')
        require_file "$interp"
        mkdir "$package/loader"
        ln -s "$(readlink -f "$interp")" "$package/loader/"
        (
            cd "$stage"
            analyze() {
                dpkg-shlibdeps -O -xlumaplayer -Sdebian/lumaplayer \
                    -l/opt/LumaPlayer/usr/lib -l/opt/LumaPlayer/usr/bin -l/loader "$@"
            }
            # Check our linkage with the normal avoidable-dependency diagnostics.
            # Prebuilt Qt/ICU/ORT also target older glibc, where pthread, rt and
            # dl are separate libraries. Check their symbols and dependencies.
            set -- "$appbin/LumaPlayer"
            for library in "$appdir"/usr/lib/*.so; do
                [ -f "$library" ] && [ ! -L "$library" ] || continue
                set -- "$@" "$library"
            done
            analyze "$@" >/dev/null
        )
        (cd "$stage" && dpkg-shlibdeps --warnings=1 -O -xlumaplayer -Sdebian/lumaplayer \
            -l/opt/LumaPlayer/usr/lib -l/opt/LumaPlayer/usr/bin -l/loader "$@") > "$stage/substvars"
        rm "$package/DEBIAN/symbols" "$package/loader/${interp##*/}"
        rmdir "$package/loader"
        depends=$(sed -n 's/^shlibs:Depends=//p' "$stage/substvars")
    fi
    [ -n "$depends" ] || fail 'Missing Debian runtime dependencies'
    cp -p "$appdir/usr/share/icons/hicolor/256x256/apps/LumaPlayer.png" "$package/usr/share/icons/hicolor/256x256/apps/"
    cp -p "$appdir/usr/share/applications/LumaPlayer.desktop" "$package/usr/share/applications/"
    # Preserve paths passed from another working directory before switching to resources.
    printf '%s\n' '#!/bin/sh' 'app=/opt/LumaPlayer/usr' \
        'for argument do' \
        '    case "$argument" in' \
        '        /*) ;;' \
        '        *) [ ! -f "$argument" ] || argument="$PWD/$argument" ;;' \
        '    esac' \
        '    set -- "$@" "$argument"' \
        '    shift' \
        'done' \
        'export LD_LIBRARY_PATH="$app/lib:$app/bin${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"' \
        'cd "$app/bin" || exit 1' \
        'exec "$app/bin/LumaPlayer" "$@"' > "$package/usr/bin/LumaPlayer"
    chmod 755 "$package/usr/bin/LumaPlayer" "$package/opt/LumaPlayer/usr/bin/LumaPlayer"
    printf 'Package: lumaplayer\nVersion: %s\nSection: video\nPriority: optional\nArchitecture: %s\nMaintainer: LumaPlayer\nDepends: %s\nDescription: LumaPlayer video player with karaoke\n' "$version" "$architecture" "$depends" > "$package/DEBIAN/control"
    dpkg-deb --build --root-owner-group -Zxz -z9 "$package" "$stage/installer.deb" || fail 'dpkg-deb failed'
    dpkg-deb --info "$stage/installer.deb" >/dev/null || fail 'Invalid Debian package'
    publish "$stage/installer.deb" "LumaPlayer-${version}-Linux-${architecture}.deb"
}

pack_macos()
{
    require_tool ditto
    require_tool file
    deploy=${MACDEPLOYQT:-macdeployqt}
    require_tool "$deploy"
    bundle="$base/LumaPlayer${version}.app"
    require_file "$bundle/Contents/Info.plist"
    require_file "$base/libonnxruntime.dylib"
    executable=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleExecutable' "$bundle/Contents/Info.plist")
    case "$executable" in ''|*/*|..|.) fail 'Invalid CFBundleExecutable' ;; esac
    file "$bundle/Contents/MacOS/$executable" | grep -q 'Mach-O' || fail 'macOS packaging requires a native Mach-O bundle'
    stage=$(mktemp -d "$base/.luma-setup.XXXXXX")
    app="$stage/LumaPlayer.app"
    ditto "$bundle" "$app"
    appbin="$app/Contents/MacOS"
    copy_resources "$appbin"
    if [ -n "$work" ]; then
        for library in "$work/runtime/"*.dylib; do
            [ -f "$library" ] || continue
            xcrun lipo -verify_arch "$apple_arch" "$library"
            cp -pL "$library" "$appbin/"
        done
    else
        for library in "$base"/libonnxruntime*.dylib; do
            [ ! -e "$library" ] || cp -pP "$library" "$appbin/"
        done
        for name in CStringManager CSystem CTaskThreadManager Semaphore IntDateTime LogManager CDump QssString QtControls DialogManager EO_XmlSax2Parser LumaPlayerCore KissFFTCpp FFmpegCpp SoundTouchDLL Account NetSender NetChannel NetInterface Compress ProcessWork SharedMemory CEncodeDecode CorrespondParam ProtoMessageManager Variant avcodec avformat avutil swresample swscale; do
            for library in "$base/lib$name.dylib" "$base/lib$name."[0-9]*.dylib; do
                [ ! -e "$library" ] || cp -pP "$library" "$appbin/"
            done
        done
    fi
    set -- "$app" -dmg -no-strip -always-overwrite -verbose=1
    for library in "$appbin/"*.dylib; do
        [ ! -e "$library" ] || set -- "$@" "-executable=$library"
    done
    DYLD_LIBRARY_PATH="$base${DYLD_LIBRARY_PATH:+:$DYLD_LIBRARY_PATH}" \
        "$deploy" "$@" ||
        fail 'macOS deployment failed; verify native Qt/macdeployqt and dependencies'
    require_file "$stage/LumaPlayer.dmg"
    result="$base/LumaPlayer-${version}-macOS.dmg"
    mv "$stage/LumaPlayer.dmg" "$result"
}

native_target()
{
    case "$host:$(uname -m)" in
        MINGW*:*|MSYS*:*|CYGWIN*:*) echo windows-x64 ;;
        Linux:x86_64|Linux:amd64) echo linux-amd64 ;;
        Linux:i?86) echo linux-i386 ;;
        Linux:aarch64|Linux:arm64) echo arm64 ;;
        Linux:armv*|Linux:arm) echo arm32 ;;
        Darwin:x86_64) echo mac-intel64 ;;
        Darwin:arm64) echo mac-apple-silicon64 ;;
        *) fail "Cannot identify native desktop target for $host $(uname -m)" ;;
    esac
}

new_work()
{
    mkdir -p "$root/lib"
    work=$(mktemp -d "$root/lib/LumaPlayer-$target.XXXXXX")
}

build_windows()
{
    require_tool cygpath
    msbuild=${MSBUILD:-${MSBUILD_EXE_PATH:-MSBuild.exe}}
    msbuild=$(cygpath -u "$msbuild")
    if ! command -v "$msbuild" >/dev/null 2>&1; then
        msbuild=$(cygpath -u "${ProgramFiles_x86:-${SystemDrive:-C:}/Program Files (x86)}/MSBuild/12.0/Bin/MSBuild.exe")
    fi
    require_tool "$msbuild"
    MSBUILD_EXE_PATH=$(cygpath -w "$(command -v "$msbuild")")
    export MSBUILD_EXE_PATH
    driver=$(cygpath -u "${CLOUD_REBUILD:-$root/common/CloudRebuild/CloudRebuild1.2.exe}")
    require_file "$driver"
    # VS2013 project and dependency scripts use the repository include/ and lib/.
    # Use their established directories on Windows, then run the original Inno recipe.
    export CLOUD_REBUILD="$driver" XUEYELINGSHUANG="$(cygpath -m "$root")/"
    export CLOUD_REBUILD_SDK_ROOT="$(cygpath -m "$root")"
    QTDIR=$(cygpath -w "${QTDIR:-${SystemDrive:-C:}/Qt/Qt5.5.1_64_2013/5.5/msvc2013_64}")
    export QTDIR
    bash "$root/src/LumaPlayer/version_release.sh" </dev/null
    MSYS2_ARG_CONV_EXCL='*' "$msbuild" "$(cygpath -w "$root/src/LumaPlayer/LumaPlayer.sln")" /t:Rebuild /p:Configuration=Release /p:Platform=x64
    base="$root/lib"
}

qt_directory()
{
    # Cross qmake can report the on-device prefix. Use the host-visible target SDK.
    for property in "$1/get" "$1"; do
        directory=$("$qmake" -query "$property") || continue
        if [ -d "$directory" ]; then (cd "$directory" && pwd -P); return; fi
    done
    fail "Target Qt SDK directory unavailable: $1 ($qmake)"
}

select_kit()
{
    sdk_hint=
    case "$target" in
        arm32) sdk_hint=${QT5GCCARM32:-}; architecture=armhf; machine=2800 ;;
        arm64) sdk_hint=${QT5GCCARM64:-}; architecture=arm64; machine=b700 ;;
        linux-i386) sdk_hint=${QT5GCC32:-}; architecture=i386; machine=0300 ;;
        android32|android64)
            ANDROID_SDK_ROOT=${ANDROID_SDK_ROOT:-${ANDROID_HOME:-}}
            ANDROID_NDK_ROOT=${ANDROID_NDK_ROOT:-${ANDROID_NDK_HOME:-}}
            [ -d "$ANDROID_NDK_ROOT" ] && [ -d "$ANDROID_NDK_ROOT/toolchains" ] || fail "$target requires an installed Android NDK (ANDROID_NDK_ROOT)"
            [ -d "$ANDROID_SDK_ROOT/build-tools" ] || fail "$target requires an installed Android SDK (ANDROID_SDK_ROOT)"
            case "$target" in
                android32) ANDROID_TARGET_ARCH=armeabi-v7a; machine=2800 ;;
                android64) ANDROID_TARGET_ARCH=arm64-v8a; machine=b700 ;;
            esac
            export ANDROID_SDK_ROOT ANDROID_NDK_ROOT ANDROID_TARGET_ARCH
            require_tool unzip
            require_tool java
            require_tool ant
            ;;
        mac-*|iOS-*)
            require_tool xcrun
            case "$target" in
                mac-*) apple_sdk=macosx ;;
                iOS-arm64) apple_sdk=iphoneos ;;
                *) apple_sdk=iphonesimulator ;;
            esac
            case "$target" in *intel*) apple_arch=x86_64 ;; *) apple_arch=arm64 ;; esac
            xcrun --sdk "$apple_sdk" --show-sdk-path >/dev/null || fail "Missing Xcode SDK: $apple_sdk"
            xcrun --sdk "$apple_sdk" --find clang++ >/dev/null || fail "Missing $apple_sdk compiler"
            ;;
    esac
    # Use a separately installed kit when the caller did not select one.
    if [ -z "$sdk_hint" ] && [ -z "${LUMAPLAYER_QMAKE:-}" ]; then
        case "$target" in
            linux-i386) candidate="${HOME:-}/Qt5.5.1_32/5.5/gcc" ;;
            arm32|arm64) candidate="$root/lib/lumaplayer-toolchains/$architecture/qt5.5.1" ;;
            *) candidate= ;;
        esac
        if [ -n "$candidate" ] && [ -x "$candidate/bin/qmake" ]; then sdk_hint=$candidate; fi
    fi
    qmake=${LUMAPLAYER_QMAKE:-${sdk_hint:+$sdk_hint/bin/}qmake}
    require_tool "$qmake"
    qmake=$(command -v "$qmake")
    qmake=$(cd "$(dirname "$qmake")" && pwd -P)/$(basename "$qmake")
    [ "$("$qmake" -query QT_VERSION)" = 5.5.1 ] || fail "$target requires a Qt 5.5.1 target kit (LUMAPLAYER_QMAKE)"
    spec=$("$qmake" -query QMAKE_XSPEC)
    qtlib=$(qt_directory QT_INSTALL_LIBS)
    qtbin=$("$qmake" -query QT_HOST_BINS)
    # Validate the target SDK itself before writing intermediates. qmake runs on the host.
    case "$target:$spec" in
        android*:android*) verify_elf "$qtlib/libQt5Core.so" ;;
        arm*:linux*|arm*:devices/*|linux-i386:linux*) verify_elf "$qtlib/libQt5Core.so.5" ;;
        mac-*:macx-ios*) fail "Expected a macOS Qt kit, found $spec" ;;
        mac-*:macx-*) require_tool "${MACDEPLOYQT:-$qtbin/macdeployqt}"
            core="$qtlib/QtCore.framework/QtCore"
            [ -f "$core" ] || core="$qtlib/libQt5Core.dylib"
            xcrun lipo -verify_arch "$apple_arch" "$core" || fail "Qt kit lacks $apple_arch macOS QtCore" ;;
        iOS-*:macx-ios*) require_tool xcodebuild ;;
        *) fail "$target cannot use the $spec Qt kit. Set LUMAPLAYER_QMAKE to its target qmake." ;;
    esac
    export LUMAPLAYER_QMAKE="$qmake"
    case "$target" in
        linux-i386)
            if [ -z "${LUMAPLAYER_SYSROOT:-}" ] && [ -f "$root/lib/lumaplayer-toolchains/i386/root/var/lib/dpkg/status" ]; then
                export LUMAPLAYER_SYSROOT="$root/lib/lumaplayer-toolchains/i386/root"
            fi ;;
        arm32|arm64)
            if [ -z "${LUMAPLAYER_SYSROOT:-}" ]; then
                kit_root=$("$qmake" -query QT_SYSROOT)
                if [ -n "$kit_root" ] && [ -f "$kit_root/var/lib/dpkg/status" ]; then
                    export LUMAPLAYER_SYSROOT="$kit_root"
                fi
            fi
            if [ "$qmake" = "$root/lib/lumaplayer-toolchains/$architecture/qt5.5.1/bin/qmake" ]; then
                export PATH="$root/lib/lumaplayer-toolchains/gcc/usr/bin:$PATH"
            fi ;;
    esac
    case "$target" in
        android*)
            androiddeploy=${ANDROIDDEPLOYQT:-$qtbin/androiddeployqt}
            require_tool "$androiddeploy"
            apksigner=${APKSIGNER:-$(command -v apksigner || :)}
            if [ -z "$apksigner" ]; then
                for candidate in "$ANDROID_SDK_ROOT"/build-tools/*/apksigner; do
                    [ ! -x "$candidate" ] || apksigner=$candidate
                done
            fi
            require_tool "${apksigner:-apksigner}"
            zipalign=${ZIPALIGN:-$(dirname "$apksigner")/zipalign}
            require_tool "$zipalign"
            require_file "${LUMAPLAYER_ANDROID_KEYSTORE:?Set LUMAPLAYER_ANDROID_KEYSTORE to the release signing keystore}"
            ;;
        iOS-arm64) require_file "${LUMAPLAYER_IOS_EXPORT_OPTIONS:?Set LUMAPLAYER_IOS_EXPORT_OPTIONS to the Xcode export options plist}" ;;
        arm*|linux-*) require_tool dpkg-deb; require_tool readelf; require_tool dpkg-query ;;
    esac
}

verify_elf()
{
    require_file "$1"
    magic=$(od -An -tx1 -N4 "$1" | tr -d ' \r\n')
    actual=$(od -An -tx1 -j18 -N2 "$1" | tr -d ' \r\n')
    [ "$magic:$actual" = "7f454c46:$machine" ] || fail "Expected $target ELF, got a different SDK or binary: $1"
}


deploy_elf() {
    python3 - "$@" <<'DEPLOY_ELF'
"""Resolve DT_NEEDED against the target Debian installation without running its ELF files."""
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path


def main():
    app, build, qt, sysroot = map(Path, sys.argv[1:5])
    arch, triplet = sys.argv[5:7]
    machine = {"amd64": 62, "i386": 3, "armhf": 40, "arm64": 183}[arch]
    admin = sysroot / "var/lib/dpkg"
    if not (admin / "status").is_file():
        sys.exit(f"Missing target Debian package database: {admin}/status")
    system = [sysroot / prefix / triplet for prefix in ("lib", "usr/lib")]
    system += [sysroot / "lib", sysroot / "usr/lib"]
    private = [app / "usr/bin", app / "usr/lib", build, qt]
    # The loader, glibc, and libraries that load OS drivers/configuration are
    # installed by apt together with their matching plugins and data.
    os_abi = re.compile(r"(ld-linux[^/]*|lib(c|m|dl|rt|pthread|resolv|util|anl|nss_\w+|"
                        r"GL\w*|EGL\w*|asound|pulse\w*|fontconfig|X11))\.so(\..*)?$")
    needed_packages = {}
    owners = {}
    permissive_env = dict(os.environ, LC_ALL="C")
    seen = set()
    queue = [p for p in (app / "usr").rglob("*") if p.is_file() and not p.is_symlink()
             and (".so" in p.name or p.name == "LumaPlayer")]

    # Resolve absolute symlinks inside the target root, including merged-/usr layouts.
    def rooted(path):
        path = path.relative_to(sysroot)
        resolved = sysroot
        parts = list(path.parts)
        links = 0
        while parts:
            part = parts.pop(0)
            if part == "..":
                resolved = resolved.parent if resolved != sysroot else sysroot
                continue
            resolved = resolved / part
            if resolved.is_symlink():
                links += 1
                if links > 40:
                    raise ValueError(f"Too many symlinks: {path}")
                link = Path(os.readlink(resolved))
                resolved = sysroot if link.is_absolute() else resolved.parent
                parts[:0] = [p for p in link.parts if p != "/"]
        return resolved

    def owner(path):
        key = path.name
        if key not in owners:
            names = ["/" + str(path.relative_to(sysroot))]
            if names[0].startswith("/usr/lib/"):
                names.append(names[0][4:])
            elif names[0].startswith("/lib/"):
                names.append("/usr" + names[0])
            for name in names:
                query = subprocess.run(["dpkg-query", f"--admindir={admin}", "-S", name],
                                       capture_output=True, text=True, env=permissive_env)
                if query.returncode == 0:
                    owners[key] = query.stdout.splitlines()[0].rsplit(": ", 1)[0]
                    break
            else:
                raise ValueError(f"No target Debian package owns {path}")
        return owners[key]

    def package_dependency(package, soname):
        # shlibs gives the target distribution's supported ABI floor, including
        # t64 transitions and epochs, independently of its latest patch release.
        table = subprocess.run(["dpkg-query", f"--admindir={admin}", "--control-show",
                                package, "shlibs"], capture_output=True, text=True, env=permissive_env)
        library, _, abi = soname.rpartition(".so.")
        for line in table.stdout.splitlines():
            fields = (line[5:] if line.startswith("deb: ") else line).split(None, 2)
            if len(fields) == 3 and fields[:2] == [library, abi]:
                return fields[2]
        version = subprocess.check_output(["dpkg-query", f"--admindir={admin}", "-W",
                                           "-f=${Version}", package], text=True).strip()
        return f"{package.split(':')[0]} (>= {version})"

    def system_license(package):
        name = package.split(":")[0]
        dest = app / "usr/bin/licenses/system" / name / "copyright"
        if dest.exists():
            return
        src = rooted(sysroot / "usr/share/doc" / name / "copyright")
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(src, dest)
        for license_name in re.findall(r"/usr/share/common-licenses/([A-Za-z0-9.+-]+)", src.read_text(errors="replace")):
            common = rooted(sysroot / "usr/share/common-licenses" / license_name.rstrip("."))
            if common.is_file():
                dest_common = dest.parent.parent / "common-licenses"
                dest_common.mkdir(exist_ok=True)
                shutil.copyfile(common, dest_common / common.name)

    def verify(path):
        with path.open("rb") as stream:
            header = stream.read(52)
        if (header[:4] != b"\x7fELF" or header[5:6] != b"\x01"
                or int.from_bytes(header[18:20], "little") != machine
                or header[4] != (2 if arch in ("amd64", "arm64") else 1)):
            raise ValueError(f"Expected {arch} ELF: {path}")
        if arch == "armhf" and not int.from_bytes(header[36:40], "little") & 0x400:
            raise ValueError(f"Expected ARM hard-float ABI: {path}")

    while queue:
        binary = queue.pop()
        if binary in seen:
            continue
        seen.add(binary)
        verify(binary)
        dynamic = subprocess.check_output(["readelf", "-dW", binary], text=True, env=permissive_env)
        for soname in re.findall(r"\(NEEDED\).*?\[([^\]]+)\]", dynamic):
            if "/" in soname or soname in (".", ".."):
                raise ValueError(f"Invalid DT_NEEDED {soname} in {binary}")
            src = next((p / soname for p in private if (p / soname).is_file()), None)
            if src is None:
                src = next((p for p in (rooted(d / soname) for d in system) if p.is_file()), None)
                if src is None:
                    raise ValueError(f"Cannot resolve {soname} needed by {binary} in target sysroot {sysroot}")
                verify(src)
                pkg = owner(src)
                if os_abi.fullmatch(soname):
                    if soname not in needed_packages:
                        needed_packages[soname] = package_dependency(pkg, soname)
                    continue
                system_license(pkg)
            if src.parent in private[:2]:
                queue.append(src.resolve())
            else:
                dest = private[1] / soname
                shutil.copyfile(src, dest)
                queue.append(dest)
    if not needed_packages:
        raise ValueError("No target system ABI dependencies found")
    print(", ".join(sorted(set(needed_packages.values()))))


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
DEPLOY_ELF
}

linux_toolchain_args()
{
    linux_args=()
    if [[ -n ${CMAKE_TOOLCHAIN_FILE:-} ]]; then
        linux_args+=("-DCMAKE_TOOLCHAIN_FILE=$CMAKE_TOOLCHAIN_FILE")
    fi
    if [[ -n ${LUMAPLAYER_SYSROOT:-} ]]; then
        linux_args+=("-DCMAKE_SYSROOT=$LUMAPLAYER_SYSROOT")
    fi
    case "$target" in
        linux-i386) linux_args+=(-DCMAKE_C_FLAGS=-m32 -DCMAKE_CXX_FLAGS=-m32) ;;
        arm32|arm64)
            [[ -z ${CMAKE_TOOLCHAIN_FILE:-} ]] || return 0
            case "$target:$(uname -m)" in
                arm32:arm|arm32:armv*l|arm64:aarch64|arm64:arm64) return 0 ;;
            esac
            local cpu=arm triple=arm-linux-gnueabihf
            if [[ $target == arm64 ]]; then cpu=aarch64; triple=aarch64-linux-gnu; fi
            linux_args+=(-DCMAKE_SYSTEM_NAME=Linux "-DCMAKE_SYSTEM_PROCESSOR=$cpu"
                "-DCMAKE_C_COMPILER=${CC:-$triple-gcc}" "-DCMAKE_CXX_COMPILER=${CXX:-$triple-g++}") ;;
    esac
}

build_vendor_sdk() (
set -euo pipefail
target=$1 tools=$2 work=$3 sdk=$4
jobs=${CMAKE_BUILD_PARALLEL_LEVEL:-$(getconf _NPROCESSORS_ONLN)}
mkdir -p "$work/sources" "$work/toolchain" "$sdk/include" "$sdk/lib"
tools=$(cd "$tools" && pwd -P)
cd "$work/sources"
for vendor in ffmpeg openh264 soundtouch-2.4.1 kissfft protobuf-3.3.0 mbedtls zstandard; do
    mkdir "$vendor"
    tar -xf "$tools/$vendor/"*.tar.xz -C "$vendor" --strip-components=1
done

cmake "-DVENDOR_SOURCE=$PWD" -P "$root/src/LumaPlayer/LumaPlayer/CMakeLists.txt"
cp "$tools/protobuf-3.3.0/include/google/protobuf/repeated_field.h" protobuf-3.3.0/src/google/protobuf/

# The repository FFmpeg tarball preserves file contents but omits executable bits.
chmod +x ffmpeg/configure ffmpeg/ffbuild/*.sh
args=(-DCMAKE_BUILD_TYPE=Release -DCMAKE_POSITION_INDEPENDENT_CODE=ON
      "-DCMAKE_ARCHIVE_OUTPUT_DIRECTORY=$sdk/lib" "-DCMAKE_LIBRARY_OUTPUT_DIRECTORY=$sdk/lib" -DCMAKE_EXPORT_COMPILE_COMMANDS=ON)
ffmpeg_linkage=()
ffmpeg_asm=(--disable-asm)
case "$target" in
    android*)
        os=android
        if [[ $target == android32 ]]; then arch=arm; else arch=aarch64; fi
        args+=(-DCMAKE_SYSTEM_NAME=Android "-DCMAKE_ANDROID_NDK=$ANDROID_NDK_ROOT"
            "-DCMAKE_ANDROID_ARCH_ABI=$ANDROID_TARGET_ARCH" "-DANDROID_ABI=$ANDROID_TARGET_ARCH")
        if [[ -f $ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake ]]; then
            args+=("-DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake")
        fi
        if [[ -n ${ANDROID_PLATFORM:-} ]]; then args+=("-DANDROID_PLATFORM=$ANDROID_PLATFORM" "-DCMAKE_SYSTEM_VERSION=${ANDROID_PLATFORM#android-}"); fi
        if [[ -n ${ANDROID_STL:-} ]]; then args+=("-DANDROID_STL=$ANDROID_STL" "-DCMAKE_ANDROID_STL_TYPE=$ANDROID_STL"); fi ;;
    mac-*|iOS-*)
        os=darwin
        case "$target" in *intel*) arch=x86_64 ;; *) arch=arm64 ;; esac
        case "$target" in mac-*) system=Darwin; apple=macosx ;; iOS-arm64) system=iOS; apple=iphoneos ;; *) system=iOS; apple=iphonesimulator ;; esac
        args+=("-DCMAKE_SYSTEM_NAME=$system" "-DCMAKE_OSX_ARCHITECTURES=$arch"
            "-DCMAKE_OSX_SYSROOT=$(xcrun --sdk "$apple" --show-sdk-path)"
            -DCMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED=NO) ;;
    arm32|arm64)
        os=linux
        if [[ $target == arm32 ]]; then arch=arm; else arch=aarch64; fi ;;
    linux-i386) os=linux; arch=x86; cp "$tools/zlib/lib/linux/static/x86/libz.a" "$sdk/lib/" ;;
    linux-amd64) os=linux; arch=x86_64 ;;
    *) echo "Unsupported vendor SDK target: $target" >&2; exit 1 ;;
esac
if [[ $os == linux ]]; then
    linux_toolchain_args
    args+=("${linux_args[@]}")
    ffmpeg_linkage=(--enable-shared --disable-static)
    ffmpeg_asm=()
    if [[ $arch == x86* ]] && ! command -v nasm >/dev/null && ! command -v yasm >/dev/null; then
        ffmpeg_asm=(--disable-x86asm)
    fi
elif [[ -n ${CMAKE_TOOLCHAIN_FILE:-} ]]; then
    args+=("-DCMAKE_TOOLCHAIN_FILE=$CMAKE_TOOLCHAIN_FILE")
fi

# Use portable AES implementations on the baseline CPU supported by the kit.
sed '/^#define MBEDTLS_AESNI_C/d; /^#define MBEDTLS_AESCE_C/d' "$tools/mbedtls/include/mbedtls_sdk_config.h" > "$work/mbedtls_sdk_config.h"
cmake -S "$root/src/LumaPlayer/LumaPlayer" "-DLUMA_VENDOR_SOURCES=$PWD" -B "$work/toolchain" "${args[@]}" "-DMBEDTLS_CONFIG_FILE=$work/mbedtls_sdk_config.h"
vendor_targets=(SoundTouchDLL)
if [[ ${5:-all} != media ]]; then vendor_targets+=(kissfft libprotobuf-lite libzstd_static mbedtls); fi
cmake --build "$work/toolchain" --parallel "$jobs" --target "${vendor_targets[@]}"
# Upstream projects can choose their own output directory.
for name in kissfft SoundTouchDLL SoundTouch protobuf-lite zstd mbedtls mbedcrypto mbedx509 everest p256m; do
    [[ ! -s "$sdk/lib/lib$name.a" ]] || continue
    archive=$(find "$work/toolchain" -type f -name "lib$name.a" -print | sed -n '1p')
    if [[ -n $archive ]]; then cp "$archive" "$sdk/lib/"; fi
done

python3 - "$work/toolchain" <<'PY'
import json, os, shlex, sys
from pathlib import Path
build = Path(sys.argv[1])
for unit in json.loads((build/'compile_commands.json').read_text()):
    name = Path(unit['file']).name
    if name not in ('probe.c', 'probe.cpp'):
        continue
    command = shlex.split(unit['command'])
    output = command.index('-o')
    del command[output:output+2]
    command.remove('-c')
    command.remove(unit['file'])
    script = build / ('cc' if name == 'probe.c' else 'cxx')
    script.write_text('#!/bin/sh\nexec ' + ' '.join(map(shlex.quote, command)) + ' "$@"\n')
    os.chmod(script, 0o755)
PY
cc="$work/toolchain/cc" cxx="$work/toolchain/cxx"
ar=$(cat "$work/toolchain/ar") ranlib=$(cat "$work/toolchain/ranlib")
if [[ $os == linux ]]; then
    ffmpeg_linkage+=("--nm=$(cat "$work/toolchain/nm")" "--strip=$(cat "$work/toolchain/strip")")
fi
h264_os=linux
[[ $os != darwin ]] || h264_os=darwin
# Only the static codec target is needed. The wrappers carry the actual OS ABI.
make -C openh264 -j"$jobs" OS="$h264_os" ARCH="$arch" USE_ASM=No CC="$cc" CXX="$cxx" AR="$ar" libopenh264.a
cp openh264/libopenh264.a "$sdk/lib/"
mkdir -p "$sdk/include/wels" "$sdk/lib/pkgconfig"
cp openh264/codec/api/wels/*.h "$sdk/include/wels/"
cat > "$sdk/lib/pkgconfig/openh264.pc" <<PC
Name: openh264
Description: OpenH264 target codec
Version: 2.6.0
Libs: -L"$sdk/lib" -lopenh264
Cflags: -I"$sdk/include"
PC
mkdir "$work/ffmpeg"
(
    cd "$work/ffmpeg"
    export PKG_CONFIG_LIBDIR="$sdk/lib/pkgconfig" PKG_CONFIG_PATH=
    system_libs="-lm -lpthread"
    [[ $os != android ]] || system_libs=-lm
    bash "$work/sources/ffmpeg/configure" --prefix="$sdk" --incdir="$sdk/include/ffmpeg" \
        --enable-cross-compile "${ffmpeg_linkage[@]}" --target-os="$os" --arch="$arch" --cc="$cc" --cxx="$cxx" --ar="$ar" --ranlib="$ranlib" \
        --pkg-config=pkg-config --ld="$cxx" --extra-libs="$system_libs" --enable-pic "${ffmpeg_asm[@]}" --disable-autodetect \
        --disable-doc --disable-programs --disable-debug --disable-avfilter --disable-avdevice --disable-postproc \
        --disable-everything --enable-libopenh264 --enable-protocol=file,pipe \
        --enable-demuxer=aac,avi,flv,h264,hevc,image2,image2pipe,matroska,mjpeg,mov,mp3,mpegts,mpegvideo,wav \
        --enable-muxer=adts,avi,flv,image2,image2pipe,matroska,mjpeg,mov,mp3,mp4,mpegts,null,wav \
        --enable-decoder=aac,bmp,h264,hevc,mjpeg,mp3,mpeg4,pcm_s16be,pcm_s16le,pcm_u8,rawvideo \
        --enable-encoder=aac,bmp,mjpeg,mpeg4,pcm_s16be,pcm_s16le,pcm_u8,rawvideo,libopenh264 \
        --enable-parser=aac,h264,hevc,mjpeg,mpegaudio,mpeg4video --enable-bsf=aac_adtstoasc,extract_extradata,h264_mp4toannexb,hevc_mp4toannexb
    make -j"$jobs" install-libs install-headers
)
for vendor in mbedtls kissfft soundtouch-2.4.1 protobuf-3.3.0 zstandard miniaudio; do
    name=${vendor%%-[0-9]*}
    mkdir -p "$sdk/include/$name"
    cp -R "$tools/$vendor/include/." "$sdk/include/$name/"
done
cp "$work/mbedtls_sdk_config.h" "$sdk/include/mbedtls/"

)

prepare_cross_sources()
{
    mkdir -p "$work/include" "$work/player" "$work/lib" "$work/runtime"
    for project in Account CDump CEncodeDecode CStringManager CSystem CTaskThreadManager Compress CorrespondParam DialogManager EO_XmlSax2Parser FFmpegCpp IntDateTime KissFFTCpp LockFreeHashMap LockFreeMap LockFreeQueue LogManager LumaPlayerCore ManagerBase NetChannel NetInterface NetSender ProcessWork QssString QtControls Semaphore SharedMemory Variant; do
        ln -s "$root/src/$project/$project/src" "$work/include/$project"
    done
    proto="$work/include/ProtoMessageManager"
    cp -R "$root/src/ProtoMessageManager/ProtoMessageManager/src" "$proto"
    # protoc is a host executable. Generated sources belong to this target's build.
    protoc=${PROTOC:-}
    if [ -z "$protoc" ]; then
        host_tool=$(bash "$tools/thirdparty.sh" --host-tool protobuf-3.3.0 protoc 2>/dev/null) &&
            protoc="$tools/protobuf-3.3.0/$host_tool" || protoc=protoc
    fi
    require_tool "$protoc"
    [ "$("$protoc" --version)" = 'libprotoc 3.3.0' ] || fail 'Host protoc must match protobuf 3.3.0 (PROTOC)'
    "$protoc" -I="$proto" --cpp_out="$proto" "$proto/ProtoMessage.proto"
    LUMA_BUILD=$work
    LUMA_VENDOR_SDK=${LUMAPLAYER_DEPS_ROOT:-$work/vendor}
    runtime_dir=${LUMAPLAYER_RUNTIME_DIR:-$LUMA_VENDOR_SDK/lib}
    local platform width bit=$target linkage=dynamic
    case "$target" in
        linux-i386) bit=32 ;;
        linux-amd64) bit=64 ;;
        iOS-*) linkage=static ;;
    esac
    platform=$(bash "$tools/thirdparty.sh" --target-platform "$bit")
    case "$bit" in *32) width=x86 ;; *) width=x64 ;; esac
    local repo_runtime="$tools/onnxruntime/lib/$platform/$linkage/$width"
    for candidate in "$runtime_dir" "$repo_runtime/release" "$repo_runtime"; do
        case "$target" in
            iOS-*)
                [ -s "$candidate/libonnxruntime.a" ] || continue
                cp "$candidate/libonnxruntime.a" "$work/runtime/"
                break ;;
            mac-*) runtime=libonnxruntime.dylib ;;
            *) runtime=libonnxruntime.so ;;
        esac
        if [ ! -s "$candidate/$runtime" ]; then
            [ "$runtime" = libonnxruntime.so ] && [ -s "$candidate/$runtime.1.24.4" ] || continue
        fi
        for library in "$candidate"/libonnxruntime*; do
            case "$library" in
                *.so|*.so.*|*.dylib) cp -pL "$library" "$work/runtime/" ;;
            esac
        done
        case "$target" in
            arm*|linux-*)
                if [ -f "$work/runtime/$runtime.1.24.4" ]; then
                    for alias in "$runtime" "$runtime.1"; do
                        ln -sf "$runtime.1.24.4" "$work/runtime/$alias"
                    done
                fi ;;
        esac
        break
    done
    case "$target" in
        iOS-*) require_file "$work/runtime/libonnxruntime.a"
            xcrun lipo -verify_arch "$apple_arch" "$work/runtime/libonnxruntime.a"
            cp "$work/include/LumaPlayerCore/KaraokeMiniaudio.cpp" "$work/KaraokeMiniaudio.mm" ;;
        mac-*) xcrun lipo -verify_arch "$apple_arch" "$work/runtime/$runtime" ;;
        *) verify_elf "$work/runtime/$runtime" ;;
    esac
    if [ -z "${LUMAPLAYER_DEPS_ROOT:-}" ]; then
        vendors='ffmpeg soundtouch-2.4.1 openh264 kissfft mbedtls protobuf-3.3.0 zstandard'
        from_source=no
        if [[ $target == arm* || $target == linux-* ]]; then
            # The local fallback builds the media libraries as shared objects.
            from_source=yes
        fi
        for vendor in $vendors; do
            [ -d "$tools/$vendor/lib/$platform/static/$width" ] || from_source=yes
        done
        if [ "$from_source" = yes ]; then
            build_vendor_sdk "$target" "$tools" "$work/vendor-build" "$LUMA_VENDOR_SDK"
        else
            for vendor in $vendors; do
                CLOUD_REBUILD_SDK_ROOT="$LUMA_VENDOR_SDK" bash "$tools/thirdparty.sh" "$vendor" "$bit" lib release only </dev/null
            done
            CLOUD_REBUILD_SDK_ROOT="$LUMA_VENDOR_SDK" bash "$tools/thirdparty.sh" --headers-only miniaudio "$bit" lib release only
        fi
        mkdir -p "$LUMA_VENDOR_SDK/include/onnxruntime"
        cp -p "$tools/onnxruntime/include/"*.h "$LUMA_VENDOR_SDK/include/onnxruntime/"
    fi
    LUMA_VENDOR_SDK=$(cd "$LUMA_VENDOR_SDK" && pwd -P)
    export LUMA_BUILD LUMA_VENDOR_SDK
    for library in "$LUMA_VENDOR_SDK"/lib/*.so* "$LUMA_VENDOR_SDK"/lib/*.dylib; do
        [ -f "$library" ] || continue
        case "$target" in
            iOS-*) fail 'The iOS build uses static vendor archives; select a static iOS target SDK' ;;
            android*) case "$library" in *.so) verify_elf "$library" ;; *) fail "Android needs unversioned .so SONAMEs: $library" ;; esac ;;
        esac
        case "$target" in
            arm32|arm64|linux-*)
                real=$(readlink -f "$library")
                if [[ ! -e "$work/runtime/${real##*/}" ]]; then cp -p "$real" "$work/runtime/"; fi
                if [[ ${library##*/} != ${real##*/} ]]; then ln -sfn "${real##*/}" "$work/runtime/${library##*/}"; fi ;;
            *) cp -pL "$library" "$work/runtime/" ;;
        esac
    done
    for library in "$work/runtime"/*.so* "$work/runtime"/*.dylib; do
        [ ! -f "$library" ] || cp -pP "$library" "$work/lib/"
    done
    base="$work/lib"
    mkdir -p "$base/res"
    cp -R "$output_dir/res/." "$base/res/"
    cp -R "$root/src/DialogManager/DialogManager/src/res/." "$base/res/"
    copy_file "$tools/karaoke/model/UVR-MDX-NET-Inst_HQ_5.onnx" "$base/UVR-MDX-NET-Inst_HQ_5.onnx"
}

publish()
{
    require_file "$1"
    result="$output_dir/$2"
    pending_output=$(mktemp "$output_dir/.LumaPlayer-output.XXXXXX")
    cp "$1" "$pending_output"
    chmod 644 "$pending_output"
    mv -f "$pending_output" "$result"
    pending_output=
}

build_cross()
{
    select_kit
    case "$target" in
        arm*|linux-*)
            elf_helper=deploy_elf
            require_tool python3
            if [ -n "${LUMAPLAYER_SYSROOT:-}" ]; then
                require_file "$LUMAPLAYER_SYSROOT/var/lib/dpkg/status"
            elif ! dpkg-query -W -f='${db:Status-Abbrev}' "libc6:$architecture" 2>/dev/null | grep -q '^ii'; then
                fail "$target needs its Debian sysroot (LUMAPLAYER_SYSROOT) or installed multiarch libraries"
            fi ;;
    esac
    require_tool make
    new_work
    prepare_cross_sources
    export QT_APP_SOURCE="$root/src/LumaPlayer/LumaPlayer"
    pro="$work/LumaPlayer.pro"
    jobs=${CMAKE_BUILD_PARALLEL_LEVEL:-$(getconf _NPROCESSORS_ONLN || echo 2)}
    kit_args=()
    case "$target" in
        linux-i386|arm32|arm64) linux_toolchain_args; kit_args+=("${linux_args[@]}") ;;
        mac-*|iOS-*)
            local system=Darwin
            [[ $target != iOS-* ]] || system=iOS
            kit_args+=("-DCMAKE_SYSTEM_NAME=$system" "-DCMAKE_OSX_ARCHITECTURES=$apple_arch" "-DCMAKE_OSX_SYSROOT=$(xcrun --sdk "$apple_sdk" --show-sdk-path)") ;;
        android*)
            kit_args+=(-DCMAKE_SYSTEM_NAME=Android "-DCMAKE_ANDROID_NDK=$ANDROID_NDK_ROOT" "-DCMAKE_ANDROID_ARCH_ABI=$ANDROID_TARGET_ARCH")
            [[ ! -f $ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake ]] || kit_args+=("-DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake" "-DANDROID_ABI=$ANDROID_TARGET_ARCH")
            [[ -z ${ANDROID_STL:-} ]] || kit_args+=("-DCMAKE_ANDROID_STL_TYPE=$ANDROID_STL" "-DANDROID_STL=$ANDROID_STL")
            [[ -z ${ANDROID_NDK_PLATFORM:-} ]] || kit_args+=("-DCMAKE_SYSTEM_VERSION=${ANDROID_NDK_PLATFORM#android-}") ;;
    esac
    cmake -S "$QT_APP_SOURCE" -B "$work/kit-objects" -DQT_KIT_OBJECTS=ON \
        -DCMAKE_BUILD_TYPE=Release "-DWORK=$work" "-DSDK=$LUMA_VENDOR_SDK" "-DQt5_DIR=$qtlib/cmake/Qt5" "${kit_args[@]}"
    cmake --build "$work/kit-objects" --config Release --parallel "$jobs"
    case "$target" in
        mac-*|iOS-*|android*) cmake "-DQT_DEPLOY_PROJECT=$pro" -P "$QT_APP_SOURCE/CMakeLists.txt" ;;
    esac
    case "$target" in
        mac-*|iOS-*)
            template=$(qt_directory QT_HOST_DATA)/mkspecs/$spec/Info.plist.app
            copy_file "$template" "$work/Info.plist"
            plist=/usr/libexec/PlistBuddy
            "$plist" -c 'Add :NSMicrophoneUsageDescription string LumaPlayer uses the microphone for karaoke recording.' "$work/Info.plist" ||
                "$plist" -c 'Set :NSMicrophoneUsageDescription LumaPlayer uses the microphone for karaoke recording.' "$work/Info.plist"
            for key in CFBundleShortVersionString CFBundleVersion; do
                "$plist" -c "Set :$key $version" "$work/Info.plist" 2>/dev/null ||
                    "$plist" -c "Add :$key string $version" "$work/Info.plist"
            done ;;
    esac
    case "$target" in
        iOS-*)
            copy_resources "$work/assets"
            (cd "$work/player" && "$qmake" "$pro" -spec macx-xcode "QMAKE_IOS_DEVICE_ARCHS=$apple_arch" "QMAKE_IOS_SIMULATOR_ARCHS=$apple_arch")
            set -- -project "$work/player/LumaPlayer.xcodeproj" -scheme LumaPlayer -derivedDataPath "$work/DerivedData" -configuration Release -sdk "$apple_sdk" "ARCHS=$apple_arch" ONLY_ACTIVE_ARCH=NO
            if [ -n "${LUMAPLAYER_IOS_TEAM:-}" ]; then set -- "$@" "DEVELOPMENT_TEAM=$LUMAPLAYER_IOS_TEAM"; fi
            if [ "$apple_sdk" = iphoneos ]; then
                xcodebuild "$@" -archivePath "$work/LumaPlayer.xcarchive" archive
                ios_app="$work/LumaPlayer.xcarchive/Products/Applications/LumaPlayer.app"
                xcrun lipo -verify_arch "$apple_arch" "$ios_app/LumaPlayer"
                require_file "$ios_app/UVR-MDX-NET-Inst_HQ_5.onnx"
                require_file "$ios_app/licenses/onnxruntime-LICENSE.txt"
                xcodebuild -exportArchive -archivePath "$work/LumaPlayer.xcarchive" -exportPath "$work/export" -exportOptionsPlist "$LUMAPLAYER_IOS_EXPORT_OPTIONS"
                set -- "$work/export/"*.ipa
                [ "$#" = 1 ] || fail 'Expected one exported IPA'
                publish "$1" "LumaPlayer-$version-$target.ipa"
            else
                xcodebuild "$@" "CONFIGURATION_BUILD_DIR=$work/simulator" CODE_SIGNING_ALLOWED=NO build
                xcrun lipo -verify_arch "$apple_arch" "$work/simulator/LumaPlayer.app/LumaPlayer"
                require_file "$work/simulator/LumaPlayer.app/UVR-MDX-NET-Inst_HQ_5.onnx"
                codesign --force --sign - "$work/simulator/LumaPlayer.app"
                ditto -c -k --keepParent "$work/simulator/LumaPlayer.app" "$work/simulator.zip"
                publish "$work/simulator.zip" "LumaPlayer-$version-$target.app.zip"
            fi
            ;;
        android*)
            copy_resources "$work/android-source/assets"
            for notice in "$ANDROID_NDK_ROOT"/NOTICE* "$ANDROID_NDK_ROOT"/toolchains/llvm/prebuilt/*/NOTICE*; do
                [ -f "$notice" ] || continue
                case "$notice" in */prebuilt/*) label=llvm ;; *) label=ndk ;; esac
                copy_file "$notice" "$work/android-source/assets/licenses/android/$label-${notice##*/}"
            done
            manifest=$(qt_directory QT_INSTALL_PREFIX)/src/android/templates/AndroidManifest.xml
            require_file "$manifest"
            sed 's/package="org.qtproject.example"/package="org.lumaplayer.player"/; s/android:versionName="1.0"/android:versionName="1.1"/' "$manifest" > "$work/android-source/AndroidManifest.xml"
            (cd "$work/player" && "$qmake" "$pro" && make -j"$jobs" && make INSTALL_ROOT="$work/android" install)
            verify_elf "$work/android/libs/$ANDROID_TARGET_ARCH/libLumaPlayer.so"
            set -- "$work/player/"*deployment-settings.json
            [ "$#" = 1 ] || fail 'Expected one androiddeployqt input file'
            "$androiddeploy" --input "$1" --output "$work/android" --release
            "$zipalign" -f -p 4 "$work/android/bin/QtApp-release-unsigned.apk" "$work/aligned.apk"
            set -- sign --ks "$LUMAPLAYER_ANDROID_KEYSTORE"
            if [ -n "${LUMAPLAYER_ANDROID_KEY_ALIAS:-}" ]; then set -- "$@" --ks-key-alias "$LUMAPLAYER_ANDROID_KEY_ALIAS"; fi
            if [ -n "${LUMAPLAYER_ANDROID_STOREPASS:-}" ]; then set -- "$@" --ks-pass env:LUMAPLAYER_ANDROID_STOREPASS; fi
            if [ -n "${LUMAPLAYER_ANDROID_KEYPASS:-}" ]; then set -- "$@" --key-pass env:LUMAPLAYER_ANDROID_KEYPASS; fi
            "$apksigner" "$@" --out "$work/signed.apk" "$work/aligned.apk"
            "$apksigner" verify "$work/signed.apk"
            for member in "lib/$ANDROID_TARGET_ARCH/libLumaPlayer.so" "lib/$ANDROID_TARGET_ARCH/libonnxruntime.so" \
                    assets/UVR-MDX-NET-Inst_HQ_5.onnx assets/licenses/onnxruntime-LICENSE.txt; do
                unzip -tq "$work/signed.apk" "$member" >/dev/null || fail "APK is missing $member"
            done
            publish "$work/signed.apk" "LumaPlayer-$version-$target.apk"
            ;;
        mac-*)
            sh "$root/src/LumaPlayer/LumaPlayer/LumaPlayerIcon.sh" --source "$root/src/LumaPlayer/LumaPlayer/res/LumaPlayer.png" \
                --output "$work/LumaPlayer.icns" --format ICNS --name LumaPlayer
            (cd "$work/player" && "$qmake" "$pro" "QMAKE_CFLAGS+=-arch $apple_arch" "QMAKE_CXXFLAGS+=-arch $apple_arch" "QMAKE_LFLAGS+=-arch $apple_arch" && make -j"$jobs")
            xcrun lipo -verify_arch "$apple_arch" "$work/player/LumaPlayer.app/Contents/MacOS/LumaPlayer"
            mv "$work/player/LumaPlayer.app" "$base/LumaPlayer$version.app"
            MACDEPLOYQT=${MACDEPLOYQT:-$qtbin/macdeployqt}
            pack_macos
            publish "$result" "LumaPlayer-$version-$target.dmg"
            ;;
        *)
            verify_elf "$work/player/LumaPlayer"
            cp "$work/player/LumaPlayer" "$base/LumaPlayer$version"
            copy_file "$root/src/LumaPlayer/LumaPlayer/res/LumaPlayer.png" "$base/LumaPlayer.png"
            pack_linux
            ;;
    esac
}

normalize_target()
{
    case "$1" in
        mac-intel) echo mac-intel64 ;;
        windows-x64|linux-amd64|linux-i386|arm32|arm64|mac-intel64|mac-apple-silicon64|android32|android64|iOS-arm64|iOS-intel-simulator64|iOS-apple-silicon-simulator64) echo "$1" ;;
        *) fail "Unknown target '$1' (see --help)" ;;
    esac
}
if [[ $# -gt 1 ]]; then
    targets=()
    for argument in "$@"; do
        selected=$(normalize_target "$argument")
        case " ${targets[*]-} " in *" $selected "*) ;; *) targets+=("$selected") ;; esac
    done
    for selected in "${targets[@]}"; do bash "$0" "$selected"; done
    exit 0
fi
case "${1:-}" in
    --help|-h)
        cat <<'HELP'
Usage: setup.sh [TARGET ... | --package-only]
Default: build for the current host. Outputs go to common/LumaPlayer.
Targets: linux-amd64, linux-i386, arm32, arm64, windows-x64,
         mac-intel (alias for mac-intel64), mac-intel64, mac-apple-silicon64,
         android32, android64, iOS-arm64, iOS-intel-simulator64, iOS-apple-silicon-simulator64.
Use a Qt 5.5.1 target kit (LUMAPLAYER_QMAKE); all toolchains must already be installed.
Optional target vendor SDK: LUMAPLAYER_DEPS_ROOT (include/ and lib/); ONNX: LUMAPLAYER_RUNTIME_DIR.
Linux: LUMAPLAYER_SYSROOT selects the target Debian filesystem including dpkg metadata.
Android: ANDROID_NDK_ROOT, ANDROID_SDK_ROOT and LUMAPLAYER_ANDROID_KEYSTORE (release signing).
iOS device: LUMAPLAYER_IOS_EXPORT_OPTIONS, optionally LUMAPLAYER_IOS_TEAM.
--package-only runs the original desktop packager against the products beside this script.
HELP
        exit 0 ;;
    ''|--package-only) target=$(native_target) ;;
    *) target=$(normalize_target "$1") ;;
esac
find_tools
root=$(CDPATH= cd -- "$base/../.." && pwd -P)
if [ "$base" = "$root/common/LumaPlayer" ] && [ -f "$root/src/LumaPlayer/version_release.sh" ] && [ "${1:-}" != --package-only ]; then
    case "$target" in
        windows-x64)
            case "$host" in MINGW*|MSYS*|CYGWIN*) ;; *) fail 'windows-x64 requires VS2013 and Inno Setup in a Windows shell' ;; esac
            build_windows
            pack_windows
            publish "$result" "LumaPlayer-$version-Windows-x64-Setup.exe" ;;
        linux-amd64)
            [ "$(native_target)" = linux-amd64 ] || fail 'linux-amd64 requires a native x86-64 Linux build environment'
            elf_helper=deploy_elf
            require_tool python3
            require_tool readelf
            build_linux_amd64_release
            pack_linux ;;
        *) build_cross ;;
    esac
else
    case "${1:-}" in ''|--package-only) ;; *) fail 'Explicit targets require the repository common/LumaPlayer/setup.sh entry' ;; esac
    case "$host" in
        MINGW*|MSYS*|CYGWIN*) pack_windows ;;
        Linux) pack_linux ;;
        Darwin) pack_macos ;;
        *) fail "Unsupported packaging platform: $host" ;;
    esac
fi
require_file "$result"
printf 'Installer ready: %s\n' "$result"
