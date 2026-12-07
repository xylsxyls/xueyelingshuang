#!/bin/sh
# Packaging entry: sh setup.sh beside the compiled product.
# Product inputs/output are beside the script; system runtimes come from installed SDKs.
set -eu

base=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)
host=$(uname -s)
version=1.1
stage=

fail()
{
    printf 'Packaging failed: %s\n' "$*" >&2
    exit 1
}

cleanup()
{
    if [ -n "$stage" ]; then
        case "$stage" in
            "$base"/.luma-setup.*)
                [ ! -L "$stage" ] && rm -rf -- "$stage"
                ;;
        esac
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
    if [ "$status" -ne 0 ] && [ -t 0 ] && [ "${LUMAPLAYER_PACK_NO_PAUSE:-0}" != 1 ]; then
        printf '\nPress Enter to close...'
        read -r answer || :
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
    copy_file "$tools/karaoke/licenses/LGPL库替换及权利说明.txt" "$destination/licenses/LGPL库替换及权利说明.txt"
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
    copy_file "$tools/karaoke/models/UVR-MIT.txt" "$destination/licenses/UVR-MIT.txt"
    copy_file "$tools/karaoke/licenses/第三方使用说明.txt" "$destination/licenses/第三方使用说明.txt"
    for vendor in protobuf-3.3.0 mbedtls libuv zlib zstandard openh264; do
        copy_file "$tools/$vendor/LICENSE" "$destination/licenses/$vendor/LICENSE"
    done
    copy_file "$tools/libuv/LICENSE-extra" "$destination/licenses/libuv/LICENSE-extra"
    copy_file "$tools/mbedtls/NOTICE.txt" "$destination/licenses/mbedtls/NOTICE.txt"
}

pack_linux()
{
    require_tool dpkg-deb
    deploy=${LINUXDEPLOYQT:-linuxdeployqt}
    require_tool "$deploy"
    require_tool ldd
    executable="$base/LumaPlayer${version}"
    require_file "$executable"
    [ "$(od -An -tx1 -N4 "$executable" | tr -d ' \r\n')" = 7f454c46 ] || fail 'Linux packaging requires a native ELF player'
    machine=$(od -An -tx1 -j18 -N2 "$executable" | tr -d ' \r\n')
    case "$machine" in
        3e00) architecture=amd64 ;;
        b700) architecture=arm64 ;;
        0300) architecture=i386 ;;
        2800) architecture=armhf ;;
        *) fail "Unsupported ELF machine: $machine" ;;
    esac
    require_file "$base/LumaPlayer.png"
    require_file "$base/libonnxruntime.so"
    stage=$(mktemp -d "$base/.luma-setup.XXXXXX")
    appdir="$stage/AppDir"
    appbin="$appdir/usr/bin"
    mkdir -p "$appbin" "$appdir/usr/lib" "$appdir/usr/share/applications" "$appdir/usr/share/icons/hicolor/256x256/apps"
    copy_file "$executable" "$appbin/LumaPlayer"
    copy_resources "$appbin"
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
    LD_LIBRARY_PATH="$appdir/usr/lib:$base${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
        "$deploy" "$appdir/usr/share/applications/LumaPlayer.desktop" \
            "-executable=$appbin/libonnxruntime.so" -bundle-non-qt-libs -no-strip -always-overwrite ||
        fail 'Linux runtime deployment failed; verify native Qt/qmake and dependencies'
    for binary in "$appbin/LumaPlayer" "$appbin"/libonnxruntime*.so* "$appdir/usr/lib/"*.so*; do
        [ -e "$binary" ] || continue
        LD_LIBRARY_PATH="$appdir/usr/lib:$appbin" \
            ldd "$binary" > "$stage/dependencies.txt" || fail "Dependency inspection failed: $binary"
        ! grep -q 'not found' "$stage/dependencies.txt" || fail "Unresolved dependencies: $binary"
    done
    package="$stage/deb"
    mkdir -p "$package/opt/LumaPlayer" "$package/usr/bin" "$package/usr/share/applications" "$package/usr/share/icons/hicolor/256x256/apps" "$package/DEBIAN"
    cp -pR "$appdir/." "$package/opt/LumaPlayer/"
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
    printf 'Package: lumaplayer\nVersion: %s\nSection: video\nPriority: optional\nArchitecture: %s\nMaintainer: LumaPlayer\nDepends: libc6, libstdc++6, libgcc1 | libgcc-s1, libasound2, libpulse0\nDescription: LumaPlayer video player with karaoke\n' "$version" "$architecture" > "$package/DEBIAN/control"
    result="$base/LumaPlayer-${version}-Linux-${architecture}.deb"
    dpkg-deb --build --root-owner-group -Zxz -z9 "$package" "$stage/installer.deb" || fail 'dpkg-deb failed'
    dpkg-deb --info "$stage/installer.deb" >/dev/null || fail 'Invalid Debian package'
    mv "$stage/installer.deb" "$result"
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
    for library in "$base"/libonnxruntime*.dylib; do
        [ ! -e "$library" ] || cp -pP "$library" "$appbin/"
    done
    for name in CStringManager CSystem CTaskThreadManager Semaphore IntDateTime LogManager CDump QssString QtControls DialogManager EO_XmlSax2Parser LumaPlayerCore KissFFTCpp FFmpegCpp SoundTouchDLL Account NetSender NetChannel NetInterface Compress ProcessWork SharedMemory CEncodeDecode CorrespondParam ProtoMessageManager Variant avcodec avformat avutil swresample swscale; do
        for library in "$base/lib$name.dylib" "$base/lib$name."[0-9]*.dylib; do
            [ ! -e "$library" ] || cp -pP "$library" "$appbin/"
        done
    done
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

case "${1:-}" in
    --help)
        printf '%s\n' 'sh setup.sh: package this directory for the current OS, without compiling or installing.' \
            'Tools: Windows Inno Setup; Ubuntu linuxdeployqt/dpkg-deb; macOS macdeployqt.' \
            'Windows: QTDIR/VC120DIR select SDK runtimes; VC14DIR selects four app-local v14 DLLs.' \
            'LUMAPLAYER_TOOLS selects repository tools for licenses and the default Windows v14 runtime.' \
            'INNO_COMPILER/LINUXDEPLOYQT/MACDEPLOYQT can select installed tools.'
        exit 0
        ;;
    '') [ "$#" -eq 0 ] || fail 'Unexpected arguments' ;;
    *) fail "Unknown option: $1" ;;
esac
find_tools
case "$host" in
    MINGW*|MSYS*|CYGWIN*) pack_windows ;;
    Linux) pack_linux ;;
    Darwin) pack_macos ;;
    *) fail "Unsupported packaging platform: $host" ;;
esac
require_file "$result"
printf 'Installer ready: %s\n' "$result"