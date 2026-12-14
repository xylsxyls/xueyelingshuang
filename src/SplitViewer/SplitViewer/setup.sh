#!/bin/sh
# Keep "sh setup.sh" as well as direct execution usable.
[ -n "${BASH_VERSION:-}" ] || exec bash "$0" "$@"
set -euo pipefail

base=$(cd "$(dirname "$0")" && pwd -P)
if [[ -f $base/../../src/SplitViewer/SplitViewer/CMakeLists.txt ]]; then
    root=$(cd "$base/../.." && pwd -P)
elif [[ -f $base/SplitViewer.vcxproj ]]; then
    root=$(cd "$base/../../.." && pwd -P)
else
    root=
fi
if [[ -z $root || ${1:-} == --package-only ]]; then
    [[ ${1:-} != --package-only ]] || shift
set -eu

base=
host=
version=1.1
stage=
libraries='Account NetSender NetInterface NetChannel ProcessWork SharedMemory CEncodeDecode Compress CorrespondParam ProtoMessageManager Variant SplitViewerCore CStringManager CSystem CTaskThreadManager Semaphore LockFreeQueue LockFreeMap LockFreeHashMap ManagerBase IntDateTime LogManager CDump QssString QtControls DialogManager EO_XmlSax2Parser'

fail()
{
    printf 'Packaging failed: %s\n' "$*" >&2
    exit 1
}

cleanup()
{
    if [ -n "$stage" ]; then
        case "$stage" in
            "$base"/.splitviewer-setup.*)
                [ ! -L "$stage" ] && rm -rf -- "$stage"
                ;;
            *) return 1 ;;
        esac
    fi
}

finish()
{
    status=$?
    trap - EXIT
    if ! cleanup; then
        printf 'Packaging failed: temporary directory cleanup failed\n' >&2
        [ "$status" -ne 0 ] || status=1
    fi
    if [ "$status" -ne 0 ]; then
        printf 'Packaging exited with status %s.\n' "$status" >&2
        if [ -t 0 ] && [ "${SPLITVIEWER_PACK_NO_PAUSE:-0}" != 1 ]; then
            printf '\nPress Enter to close...'
            read -r answer || :
        fi
    fi
    exit "$status"
}
trap finish EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

base=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)
host=$(uname -s)

require_file()
{
    [ -s "$1" ] || fail "Required packaging input missing: $1"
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
    [ "$(od -An -tx1 -N2 "$1" | tr -d ' \r\n')" = 4d5a ] || fail "Invalid DOS signature: $1"
    set -- "$1" $(od -An -tu1 -j60 -N4 "$1")
    [ "$#" -eq 5 ] || fail 'Invalid PE input'
    offset=$(($2 + $3 * 256 + $4 * 65536 + $5 * 16777216))
    signature=$(od -An -tx1 -j"$offset" -N6 "$1" | tr -d ' \r\n')
    [ "$signature" = 504500006486 ] || fail "Expected a Windows x64 binary: $1"
}

find_tools()
{
    if [ -n "${SPLITVIEWER_TOOLS_DIR:-}" ]; then
        tools_dir=$SPLITVIEWER_TOOLS_DIR
        case "$host" in MINGW*|MSYS*|CYGWIN*) tools_dir=$(cygpath -u "$tools_dir") ;; esac
    else
        tools_dir=$base
        while [ ! -f "$tools_dir/tools/protobuf-3.3.0/LICENSE" ]; do
            parent=$(dirname "$tools_dir")
            [ "$parent" != "$tools_dir" ] || break
            tools_dir=$parent
        done
        if [ -f "$tools_dir/tools/protobuf-3.3.0/LICENSE" ]; then
            tools_dir="$tools_dir/tools"
        else
            tools_dir="${XUEYELINGSHUANG:-}/tools"
            case "$host" in MINGW*|MSYS*|CYGWIN*) tools_dir=$(cygpath -u "$tools_dir") ;; esac
        fi
    fi
    require_file "$tools_dir/protobuf-3.3.0/LICENSE"
}

copy_notices()
{
    copy_file "$tools_dir/平台库/Qt5.5.1/licenses/Qt-LICENSE.LGPLv21.txt" "$1/licenses/Qt/LICENSE.LGPLv21"
    copy_file "$tools_dir/平台库/Qt5.5.1/licenses/Qt-LICENSE.LGPLv3.txt" "$1/licenses/Qt/LICENSE.LGPLv3"
    copy_file "$tools_dir/平台库/Qt5.5.1/licenses/Qt-LGPL_EXCEPTION.txt" "$1/licenses/Qt/LGPL_EXCEPTION.txt"
    copy_file "$tools_dir/平台库/Qt5.5.1/licenses/libjpeg/README" "$1/licenses/Qt/libjpeg/README"
    copy_file "$tools_dir/平台库/Qt5.5.1/licenses/libtiff/COPYRIGHT" "$1/licenses/Qt/libtiff/COPYRIGHT"
    copy_file "$tools_dir/平台库/Qt5.5.1/licenses/libwebp/COPYING" "$1/licenses/Qt/libwebp/COPYING"
    copy_file "$tools_dir/平台库/Qt5.5.1/licenses/libpng/LICENSE" "$1/licenses/Qt/libpng/LICENSE"
    copy_file "$tools_dir/平台库/Qt5.5.1/licenses/zlib/README" "$1/licenses/Qt/zlib/README"
    copy_file "$tools_dir/平台库/Qt5.5.1/licenses/pcre/LICENCE" "$1/licenses/Qt/pcre/LICENCE"
    copy_file "$tools_dir/平台库/Qt5.5.1/licenses/freetype/FTL.TXT" "$1/licenses/Qt/freetype/FTL.TXT"
    copy_file "$tools_dir/平台库/Qt5.5.1/licenses/harfbuzz/COPYING" "$1/licenses/Qt/harfbuzz/COPYING"
    copy_file "$tools_dir/平台库/Qt5.5.1/licenses/harfbuzz-ng/COPYING" "$1/licenses/Qt/harfbuzz-ng/COPYING"
    copy_file "$tools_dir/protobuf-3.3.0/LICENSE" "$1/licenses/protobuf-3.3.0/LICENSE"
    copy_file "$tools_dir/mbedtls/LICENSE" "$1/licenses/mbedtls/LICENSE"
    copy_file "$tools_dir/mbedtls/NOTICE.txt" "$1/licenses/mbedtls/NOTICE.txt"
    copy_file "$tools_dir/libuv/LICENSE" "$1/licenses/libuv/LICENSE"
    copy_file "$tools_dir/zlib/LICENSE" "$1/licenses/zlib/LICENSE"
    copy_file "$tools_dir/zstandard/LICENSE" "$1/licenses/zstandard/LICENSE"
    copy_file "$tools_dir/libuv/LICENSE-extra" "$1/licenses/libuv/LICENSE-extra"
}

copy_resources()
{
    [ -d "$base/res" ] || fail "Missing local resources: $base/res"
    mkdir -p "$1/res"
    cp -pR "$base/res/." "$1/res/"
    copy_notices "$1"
}

pack_windows()
{
    require_tool cygpath
    require_file "$base/SplitViewer.iss"
    require_pe_x64 "$base/SplitViewer1.1.exe"
    for name in $libraries; do
        require_pe_x64 "$base/$name.dll"
    done
    [ -d "$base/res" ] || fail "Missing local resources: $base/res"
    qt=$(cygpath -u "${QTDIR:-${SystemDrive:-C:}/Qt/Qt5.5.1_64_2013/5.5/msvc2013_64}")
    if [ -n "${VC120DIR:-}" ]; then
        crt=$(cygpath -u "$VC120DIR")
    elif [ -n "${VS120COMNTOOLS:-}" ]; then
        crt=$(cygpath -u "$VS120COMNTOOLS/../../VC/redist/x64/Microsoft.VC120.CRT")
    else
        crt=$(cygpath -u "${SystemDrive:-C:}/Program Files (x86)/Microsoft Visual Studio 12.0/VC/redist/x64/Microsoft.VC120.CRT")
    fi
    for name in Qt5Core Qt5Gui Qt5Widgets libEGL libGLESv2 opengl32sw D3Dcompiler_47; do
        require_pe_x64 "$qt/bin/$name.dll"
    done
    for plugin in platforms/qwindows imageformats/qgif imageformats/qico \
        imageformats/qjpeg imageformats/qtiff imageformats/qwebp; do
        require_pe_x64 "$qt/plugins/$plugin.dll"
    done
    for name in msvcp120 msvcr120; do
        require_pe_x64 "$crt/$name.dll"
    done
    QTDIR=$(cygpath -w "$qt")
    VC120DIR=$(cygpath -w "$crt")
    SPLITVIEWER_TOOLS_DIR=$(cygpath -w "$tools_dir")
    export QTDIR VC120DIR SPLITVIEWER_TOOLS_DIR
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
    case "$compiler" in
        *[Ii][Ss][Ii][Dd][Ee].[Ee][Xx][Ee]) ;;
        *[Ii][Ss][Cc][Cc].[Ee][Xx][Ee]) ;;
        '') ;;
        *) fail 'INNO_COMPILER must point to ISIDE.exe or ISCC.exe' ;;
    esac
    [ -n "$compiler" ] && [ -f "$compiler" ] ||
        fail 'Install a complete Inno Setup 6.3+ distribution or set INNO_COMPILER to its ISCC.exe'
    # A fresh output prevents a previous installer from being reported as this build.
    stage=$(mktemp -d "$base/.splitviewer-setup.XXXXXX")
    script=$(cygpath -w "$base/SplitViewer.iss")
    output=$(cygpath -w "$stage")
    # Both official compiler entry points read the output directory from the ISS.
    SPLITVIEWER_INSTALLER_OUTPUT_DIR="$output"
    export SPLITVIEWER_INSTALLER_OUTPUT_DIR
    case "$compiler" in
        *[Ii][Ss][Ii][Dd][Ee].[Ee][Xx][Ee]) set -- -cc "$script" ;;
        *[Ii][Ss][Cc][Cc].[Ee][Xx][Ee]) set -- "$script" ;;
    esac
    printf 'Inno compiler: %s\n' "$compiler"
    compiler_log="$stage/compiler.log"
    if MSYS2_ARG_CONV_EXCL='*' "$compiler" "$@" > "$compiler_log" 2>&1; then
        cat "$compiler_log"
    else
        cat "$compiler_log" >&2
        if grep -Eq 'not trusted|Could not load ISCmplr' "$compiler_log"; then
            fail "Inno Setup files are inconsistent in $(dirname "$compiler"). Repair/reinstall the official distribution; do not disable its integrity checks."
        fi
        fail 'Inno compilation failed; see the compiler error above'
    fi
    filename="SplitViewer-$version-Windows-x64-Setup.exe"
    # Inno's bootstrap architecture can differ from the x64 installed payload.
    require_file "$stage/$filename"
    [ "$(od -An -tx1 -N2 "$stage/$filename" | tr -d ' \r\n')" = 4d5a ] ||
        fail 'Inno did not produce a Windows installer'
    result="$base/$filename"
    mv "$stage/$filename" "$result"
}

pack_linux()
{
    require_tool dpkg
    require_tool dpkg-deb
    require_tool ldd
    deploy=${LINUXDEPLOYQT:-linuxdeployqt}
    require_tool "$deploy"
    executable="$base/SplitViewer"
    [ -f "$executable" ] || executable="$base/SplitViewer1.1"
    require_file "$executable"
    [ "$(od -An -tx1 -N4 "$executable" | tr -d ' \r\n')" = 7f454c46 ] ||
        fail 'Linux packaging requires a native ELF product'
    identity=$(od -An -tx1 -j4 -N2 "$executable" | tr -d ' \r\n')
    machine=$(od -An -tx1 -j18 -N2 "$executable" | tr -d ' \r\n')
    case "$identity:$machine" in
        0201:3e00) architecture=amd64 ;;
        0201:b700) architecture=arm64 ;;
        0101:0300) architecture=i386 ;;
        0101:2800)
            flags=$(od -An -tu1 -j37 -N1 "$executable")
            [ "$((flags & 6))" -eq 4 ] || fail 'Expected ARM hard-float ABI'
            architecture=armhf ;;
        *) fail "Unsupported ELF class, byte order or machine: $identity:$machine" ;;
    esac
    [ "$architecture" = "$(dpkg --print-architecture)" ] ||
        fail 'Package-only deployment uses native linuxdeployqt and ldd; use the source build for cross-packaging'
    require_file "$base/SplitViewer.png"
    stage=$(mktemp -d "$base/.splitviewer-setup.XXXXXX")
    appdir="$stage/AppDir"
    appbin="$appdir/usr/bin"
    mkdir -p "$appbin" "$appdir/usr/lib" "$appdir/usr/share/applications" "$appdir/usr/share/icons/hicolor/256x256/apps"
    copy_file "$executable" "$appbin/SplitViewer"
    chmod 755 "$appbin/SplitViewer"
    copy_resources "$appbin"
    for name in $libraries; do
        for library in "$base/lib$name.so"*; do
            [ ! -e "$library" ] || cp -pL "$library" "$appdir/usr/lib/"
        done
    done
    copy_file "$base/SplitViewer.png" "$appdir/usr/share/icons/hicolor/256x256/apps/SplitViewer.png"
    printf '[Desktop Entry]\nType=Application\nName=SplitViewer\nExec=SplitViewer %%f\nIcon=SplitViewer\nTerminal=false\nCategories=Graphics;Viewer;\n' > "$appdir/usr/share/applications/SplitViewer.desktop"
    LD_LIBRARY_PATH="$appdir/usr/lib:$base${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
        "$deploy" "$appdir/usr/share/applications/SplitViewer.desktop" \
            -bundle-non-qt-libs -no-strip -always-overwrite ||
        fail 'Linux runtime deployment failed; verify native Qt/qmake and image plugins'
    for binary in "$appbin/SplitViewer" "$appdir/usr/lib/"*.so* "$appdir/usr/plugins/"*/*.so*; do
        [ -e "$binary" ] || continue
        LD_LIBRARY_PATH="$appdir/usr/lib" ldd "$binary" > "$stage/dependencies.txt" ||
            fail "Dependency inspection failed: $binary"
        ! grep -q 'not found' "$stage/dependencies.txt" || fail "Unresolved dependencies: $binary"
    done
    package="$stage/deb"
    mkdir -p "$package/opt/SplitViewer" "$package/usr/bin" "$package/usr/share/applications" \
        "$package/usr/share/icons/hicolor/256x256/apps" "$package/DEBIAN"
    cp -pR "$appdir/." "$package/opt/SplitViewer/"
    ln -s ../../NetClientManager "$package/opt/SplitViewer/usr/NetClientManager"
    cp -p "$appdir/usr/share/icons/hicolor/256x256/apps/SplitViewer.png" "$package/usr/share/icons/hicolor/256x256/apps/"
    cp -p "$appdir/usr/share/applications/SplitViewer.desktop" "$package/usr/share/applications/"
    # Convert relative file arguments before changing the resource working directory.
    printf '%s\n' '#!/bin/sh' 'app=/opt/SplitViewer/usr' \
        'for argument do' \
        '    case "$argument" in' \
        '        /*) ;;' \
        '        *) [ ! -f "$argument" ] || argument="$PWD/$argument" ;;' \
        '    esac' \
        '    set -- "$@" "$argument"' \
        '    shift' \
        'done' \
        'export LD_LIBRARY_PATH="$app/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"' \
        'cd "$app/bin" || exit 1' \
        'exec "$app/bin/SplitViewer" "$@"' > "$package/usr/bin/SplitViewer"
    chmod 755 "$package/usr/bin/SplitViewer" "$package/opt/SplitViewer/usr/bin/SplitViewer"
    printf 'Package: splitviewer\nVersion: %s\nSection: graphics\nPriority: optional\nArchitecture: %s\nMaintainer: SplitViewer\nDepends: libc6, libstdc++6, libgcc1 | libgcc-s1\nDescription: SplitViewer image and embedded-window viewer\n' "$version" "$architecture" > "$package/DEBIAN/control"
    result="$base/SplitViewer-${version}-Linux-${architecture}.deb"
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
    bundle="$base/SplitViewer.app"
    [ -d "$bundle" ] || bundle="$base/SplitViewer1.1.app"
    require_file "$bundle/Contents/Info.plist"
    executable=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleExecutable' "$bundle/Contents/Info.plist")
    case "$executable" in ''|*/*|..|.) fail 'Invalid CFBundleExecutable' ;; esac
    file "$bundle/Contents/MacOS/$executable" | grep -q 'Mach-O' ||
        fail 'macOS packaging requires a native Mach-O bundle'
    stage=$(mktemp -d "$base/.splitviewer-setup.XXXXXX")
    app="$stage/SplitViewer.app"
    ditto "$bundle" "$app"
    appbin="$app/Contents/MacOS"
    copy_resources "$appbin"
    for name in $libraries; do
        for library in "$base/lib$name.dylib" "$base/lib$name."[0-9]*.dylib; do
            [ ! -e "$library" ] || cp -pL "$library" "$appbin/"
        done
    done
    set -- "$app" -dmg -no-strip -always-overwrite -verbose=1
    for library in "$appbin/"*.dylib; do
        [ ! -e "$library" ] || set -- "$@" "-executable=$library"
    done
    DYLD_LIBRARY_PATH="$base${DYLD_LIBRARY_PATH:+:$DYLD_LIBRARY_PATH}" "$deploy" "$@" ||
        fail 'macOS deployment failed; verify native Qt/macdeployqt and image plugins'
    require_file "$stage/SplitViewer.dmg"
    result="$base/SplitViewer-$version-macOS.dmg"
    mv "$stage/SplitViewer.dmg" "$result"
}

case "${1:-}" in
    --help)
        [ "$#" -eq 1 ] || fail 'Unexpected arguments'
        printf '%s\n' 'sh setup.sh: package existing release files beside this script for the current OS.' \
            'Windows: Inno Setup 6.3+, matching Qt/VS2013 x64 SDKs; QTDIR/VC120DIR select runtimes.' \
            'SPLITVIEWER_TOOLS_DIR selects the repository tools directory containing the licenses.' \
            'INNO_COMPILER/LINUXDEPLOYQT/MACDEPLOYQT can select installed tools.' \
            'Linux requires linuxdeployqt/dpkg-deb; macOS requires macdeployqt and a native .app.' \
            'SPLITVIEWER_PACK_NO_PAUSE=1 disables the interactive failure pause.'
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
    exit
fi
output="$root/common/SplitViewer"
app="$root/src/SplitViewer/SplitViewer"
tools="$root/tools"
host=$(uname -s)
version=1.1
fail() { echo "SplitViewer: $*" >&2; exit 1; }
need() { command -v "$1" >/dev/null || fail "$target requires $1"; }
file_needed() { [[ -s "$1" ]] || fail "Missing file: $1"; }
absolute_file() { (cd "$(dirname "$1")" && printf '%s/%s\n' "$PWD" "$(basename "$1")"); }
native_target() {
    case "$host:$(uname -m)" in
        Linux:x86_64|Linux:amd64) echo linux-amd64 ;;
        Linux:i?86) echo linux-i386 ;;
        Linux:aarch64|Linux:arm64) echo arm64 ;;
        Linux:armv*|Linux:arm) echo arm32 ;;
        Darwin:x86_64) echo mac-intel64 ;;
        Darwin:arm64) echo mac-apple-silicon64 ;;
        MINGW*:*|MSYS*:*|CYGWIN*:*) echo windows-x64 ;;
        *) fail "Unknown host: $host $(uname -m)" ;;
    esac
}
normalize() {
    case "$1" in
        mac-intel) echo mac-intel64 ;;
        linux-amd64|linux-i386|arm32|arm64|windows-x64|mac-intel64|mac-apple-silicon64|android32|android64|iOS-arm64|iOS-intel-simulator64|iOS-apple-silicon-simulator64) echo "$1" ;;
        *) fail "Unknown target '$1' (see --help)" ;;
    esac
}
qt_dir() {
    local key dir
    for key in "$1/get" "$1"; do
        dir=$("$qmake" -query "$key") && [[ -d "$dir" ]] && { (cd "$dir" && pwd -P); return; }
    done
    fail "$target Qt kit is missing $1"
}
verify_elf() {
    file_needed "$1"
    local header
    header=$(od -An -tx1 -N20 "$1" | tr -d ' \n\r')
    [[ ${header:0:12} == "7f454c46${elf_class}01" && ${header:36:4} == "$machine" ]] ||
        fail "Expected $target ELF in $1. Select a matching Qt 5.5.1 kit with SPLITVIEWER_QMAKE."
    if [[ $target == arm32 ]]; then
        local flags
        flags=$(od -An -tu1 -j37 -N1 "$1")
        (( (flags & 6) == 4 )) || fail "Expected ARM hard-float ABI in $1"
    fi
}
select_kit() {
    local hint= default= core candidate
    case "$target" in
        linux-amd64) architecture=amd64; triplet=x86_64-linux-gnu; bit=64; machine=3e00; elf_class=02
            hint=${QT5GCC64:-}; default="$HOME/Qt5.5.1_64/5.5/gcc_64" ;;
        linux-i386) architecture=i386; triplet=i386-linux-gnu; bit=32; machine=0300; elf_class=01
            hint=${QT5GCC32:-}; default="$HOME/Qt5.5.1_32/5.5/gcc" ;;
        arm32) architecture=armhf; triplet=arm-linux-gnueabihf; bit=$target; machine=2800; elf_class=01; hint=${QT5GCCARM32:-} ;;
        arm64) architecture=arm64; triplet=aarch64-linux-gnu; bit=$target; machine=b700; elf_class=02; hint=${QT5GCCARM64:-} ;;
        android*)
            ANDROID_NDK_ROOT=${ANDROID_NDK_ROOT:-${ANDROID_NDK_HOME:-}}
            ANDROID_SDK_ROOT=${ANDROID_SDK_ROOT:-${ANDROID_HOME:-}}
            [[ -d "$ANDROID_NDK_ROOT/toolchains" && -d "$ANDROID_SDK_ROOT/build-tools" ]] ||
                fail "$target requires Android SDK and NDK (ANDROID_SDK_ROOT and ANDROID_NDK_ROOT)"
            if [[ $target == android32 ]]; then ANDROID_TARGET_ARCH=armeabi-v7a; machine=2800; elf_class=01
            else ANDROID_TARGET_ARCH=arm64-v8a; machine=b700; elf_class=02; fi
            if [[ $target == android64 ]]; then
                export ANDROID_NDK_TOOLCHAIN_PREFIX=${ANDROID_NDK_TOOLCHAIN_PREFIX:-aarch64-linux-android}
            fi
            ANDROID_NDK_ROOT=$(cd "$ANDROID_NDK_ROOT" && pwd -P)
            ANDROID_SDK_ROOT=$(cd "$ANDROID_SDK_ROOT" && pwd -P)
            export ANDROID_NDK_ROOT ANDROID_SDK_ROOT ANDROID_TARGET_ARCH
            need ant; need java; need unzip
            ;;
        mac-*|iOS-*)
            need xcrun
            case "$target" in mac-*) apple_sdk=macosx ;; iOS-arm64) apple_sdk=iphoneos ;; *) apple_sdk=iphonesimulator ;; esac
            case "$target" in *intel*) apple_arch=x86_64 ;; *) apple_arch=arm64 ;; esac
            xcrun --sdk "$apple_sdk" --find clang++ >/dev/null || fail "Missing $apple_sdk compiler"
            ;;
    esac
    local kit_store="$root/lib/lumaplayer-toolchains"
    if [[ $target == arm32 || $target == arm64 ]]; then default="$kit_store/$architecture/qt5.5.1"; fi
    if [[ -z $hint && -n $default && -x "$default/bin/qmake" ]]; then hint=$default; fi
    # Optional per-target overrides also work in one multi-target invocation.
    local key="SPLITVIEWER_QMAKE_${target//-/_}"
    qmake=${!key:-${SPLITVIEWER_QMAKE:-${hint:+$hint/bin/}qmake}}
    need "$qmake"
    qmake=$(absolute_file "$(command -v "$qmake")")
    [[ $("$qmake" -query QT_VERSION) == 5.5.1 ]] || fail "$target requires Qt 5.5.1 ($qmake)"
    qtlib=$(qt_dir QT_INSTALL_LIBS)
    qtbin=$(qt_dir QT_HOST_BINS)
    qt_spec=$("$qmake" -query QMAKE_XSPEC)
    case "$target:$qt_spec" in
        arm*:linux*|arm*:devices/*|linux-*:linux*)
            verify_elf "$qtlib/libQt5Core.so.5"
            if [[ $qmake == "$kit_store/"* ]]; then export PATH="$kit_store/gcc/usr/bin:$PATH"; fi
            key="SPLITVIEWER_SYSROOT_${target//-/_}"
            sysroot=${!key:-${SPLITVIEWER_SYSROOT:-$("$qmake" -query QT_SYSROOT)}}
            if [[ -z $sysroot && $target == linux-i386 && -d "$kit_store/i386/root" ]]; then sysroot="$kit_store/i386/root"; fi
            sysroot=$(cd "${sysroot:-/}" && pwd -P)
            file_needed "$sysroot/var/lib/dpkg/status"
            need dpkg-deb; need dpkg-query; need readelf; need python3; need cmake ;;
        android*:android*)
            verify_elf "$qtlib/libQt5Core.so"
            deploy=${ANDROIDDEPLOYQT:-$qtbin/androiddeployqt}; need "$deploy"
            apksigner=${APKSIGNER:-$(command -v apksigner || true)}
            if [[ -z $apksigner ]]; then
                for candidate in "$ANDROID_SDK_ROOT"/build-tools/*/apksigner; do
                    [[ ! -x $candidate ]] || apksigner=$candidate
                done
            fi
            need "${apksigner:-apksigner}"
            zipalign=${ZIPALIGN:-$(dirname "$apksigner")/zipalign}
            need "$zipalign"
            file_needed "${SPLITVIEWER_ANDROID_KEYSTORE:?Set SPLITVIEWER_ANDROID_KEYSTORE for release signing}"
            SPLITVIEWER_ANDROID_KEYSTORE=$(absolute_file "$SPLITVIEWER_ANDROID_KEYSTORE")
            ;;
        mac-*:macx-ios*) fail "$target requires a macOS Qt kit" ;;
        mac-*:macx-*)
            core="$qtlib/QtCore.framework/QtCore"; [[ -f $core ]] || core="$qtlib/libQt5Core.dylib"
            xcrun lipo -verify_arch "$apple_arch" "$core" || fail "$target Qt architecture mismatch"
            deploy=${MACDEPLOYQT:-$qtbin/macdeployqt}; need "$deploy" ;;
        iOS-*:macx-ios*)
            need xcodebuild; need ditto
            local suffix=
            [[ $apple_sdk != iphonesimulator ]] || suffix=_iphonesimulator
            core="$qtlib/libQt5Core$suffix.a"
            [[ -f $core ]] || core="$qtlib/QtCore.framework/QtCore$suffix"
            [[ -f $core ]] || core="$qtlib/libQt5Core.a"
            [[ -f $core ]] || core="$qtlib/QtCore.framework/QtCore"
            xcrun lipo -verify_arch "$apple_arch" "$core" || fail "$target QtCore lacks $apple_arch"
            if [[ $target == iOS-arm64 ]]; then
                file_needed "${SPLITVIEWER_IOS_EXPORT_OPTIONS:?Set SPLITVIEWER_IOS_EXPORT_OPTIONS for device signing}"
                SPLITVIEWER_IOS_EXPORT_OPTIONS=$(absolute_file "$SPLITVIEWER_IOS_EXPORT_OPTIONS")
            fi ;;
        *) fail "$target cannot use Qt mkspec $qt_spec. Set $key to its target qmake." ;;
    esac
    need make
}
prepare_proto() {
    local cache=$1 source proto
    need rsync
    proto="$cache/generated/ProtoMessageManager"
    mkdir -p "$proto/scripts" "$proto/ProtoMessageManager/src"
    source="$root/src/ProtoMessageManager/ProtoMessageManager/src"
    rsync -rlt --delete --exclude='ProtoMessage.pb.*' "$source/" "$proto/ProtoMessageManager/src/"
    [[ -L $proto/scripts/CMakeLists.txt ]] || ln -s "$root/src/ProtoMessageManager/scripts/CMakeLists.txt" "$proto/scripts/"
    local compiler=${PROTOC:-}
    if [[ -z $compiler ]] && command -v protoc >/dev/null && [[ $(protoc --version) == 'libprotoc 3.3.0' ]]; then compiler=protoc; fi
    if [[ -z $compiler ]]; then
        compiler="$tools/protobuf-3.3.0/$(bash "$tools/thirdparty.sh" --host-tool protobuf-3.3.0 protoc)"
        if [[ ! -x $compiler ]]; then
            if [[ ! -x $cache/protoc ]] || ! cmp -s "$compiler" "$cache/protoc"; then install -m755 "$compiler" "$cache/protoc"; fi
            compiler="$cache/protoc"
        fi
    fi
    [[ $("$compiler" --version) == 'libprotoc 3.3.0' ]] || fail 'Expected host protoc 3.3.0'
    source="$proto/ProtoMessageManager/src"
    file_needed "$source/ProtoMessage.proto"
    if [[ ! -s $source/ProtoMessage.pb.h || ! -s $source/ProtoMessage.pb.cc || $source/ProtoMessage.proto -nt $source/ProtoMessage.pb.cc || $(command -v "$compiler") -nt $source/ProtoMessage.pb.cc ]]; then
        "$compiler" -I="$source" --cpp_out="$source" "$source/ProtoMessage.proto"
    fi
}


deploy_elf() {
    python3 - "$@" <<'DEPLOY_ELF'
"""Stage the ELF dependency closure from one target Qt kit and Debian sysroot."""
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path


def rooted(root, path):
    """Resolve even absolute symlinks as the target loader would inside its root."""
    current = root
    parts = list(path.relative_to(root).parts)
    links = 0
    while parts:
        name = parts.pop(0)
        if name == "..":
            if current != root:
                current = current.parent
            continue
        current /= name
        if current.is_symlink():
            links += 1
            if links > 40:
                raise ValueError(f"Symlink loop in target: {path}")
            link = Path(os.readlink(current))
            current = root if link.is_absolute() else current.parent
            parts[:0] = [p for p in link.parts if p != "/"]
    return current


def deploy(prefix, qt, root, arch, triplet):
    machine, bits = {"amd64": (62, 2), "i386": (3, 1), "arm64": (183, 2),
                     "armhf": (40, 1)}[arch]
    system = [root / "usr/lib" / triplet, root / "lib" / triplet, root / "usr/lib", root / "lib"]
    # These libraries need the host's matching loader, drivers, NSS modules or font configuration.
    platform = re.compile(r"(ld-linux[^/]*|lib(c|m|dl|rt|pthread|resolv|util|anl|nss_\w+|"
                          r"GL\w*|EGL\w*|fontconfig|X11))\.so(\..*)?$")
    query = ["dpkg-query", f"--admindir={root / 'var/lib/dpkg'}"]
    lib = prefix / "lib"
    licenses = prefix / "bin/licenses/system"
    lib.mkdir()
    dependencies = set()
    resolved = set()
    queue = [prefix / "bin/SplitViewer", *(prefix / "plugins").rglob("*.so")]

    def check_elf(path):
        with path.open("rb") as f:
            h = f.read(52)
        if (len(h) < 52 or h[:6] != b"\x7fELF" + bytes([bits, 1])
                or int.from_bytes(h[18:20], "little") != machine
                or (arch == "armhf" and not int.from_bytes(h[36:40], "little") & 0x400)):
            raise ValueError(f"Expected {arch} ELF: {path}")

    def owner(path):
        name = "/" + str(path.relative_to(root))
        for spelling in (name, name[4:] if name.startswith("/usr/lib/") else "/usr" + name):
            r = subprocess.run([*query, "-S", spelling], capture_output=True, text=True)
            if r.returncode == 0:
                return r.stdout.splitlines()[0].rsplit(": ", 1)[0]
        raise ValueError(f"Target dpkg database has no owner for {name}")

    def copy_license(pkg):
        name = pkg.partition(":")[0]
        dest = licenses / name / "copyright"
        if dest.exists():
            return
        src = rooted(root, root / "usr/share/doc" / name / "copyright")
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(src, dest)
        for ref in re.findall(r"/usr/share/common-licenses/([\w.+-]+)", src.read_text(errors="replace")):
            ref = ref.rstrip(".")
            common = rooted(root, root / "usr/share/common-licenses" / ref)
            if common.is_file():
                (licenses / "common-licenses").mkdir(exist_ok=True)
                shutil.copyfile(common, licenses / "common-licenses" / ref)

    while queue:
        binary = queue.pop()
        check_elf(binary)
        dynamic = subprocess.check_output(["readelf", "-dW", binary], text=True)
        for soname in re.findall(r"\(NEEDED\).*?\[([^\]]+)\]", dynamic):
            if Path(soname).name != soname or soname in (".", ".."):
                raise ValueError(f"Invalid DT_NEEDED in {binary}: {soname}")
            if soname in resolved:
                continue
            resolved.add(soname)
            source = qt / soname
            if not source.is_file():
                paths = (rooted(root, directory / soname) for directory in system)
                source = next((p for p in paths if p.is_file()), None)
                if source is None:
                    raise ValueError(f"Missing {soname} required by {binary} in {root}")
                check_elf(source)
                pkg = owner(source)
                if platform.fullmatch(soname):
                    # A conservative floor also covers versioned symbols in bundled Qt/plugins.
                    version = subprocess.check_output([*query, "-W", "-f=${Version}", pkg], text=True)
                    dependencies.add(f"{pkg.partition(':')[0]} (>= {version})")
                    continue
                copy_license(pkg)
            dest = lib / soname
            shutil.copyfile(source, dest)
            queue.append(dest)
    if not dependencies:
        raise ValueError("Missing system ABI dependencies")
    return ", ".join(sorted(dependencies))


if __name__ == "__main__":
    try:
        print(deploy(*(Path(p).absolute() for p in sys.argv[1:4]), *sys.argv[4:]))
    except (ValueError, OSError, subprocess.CalledProcessError) as exc:
        sys.exit(str(exc))
DEPLOY_ELF
}

build_linux() {
    need cmake; need rsync; need flock
    local cc=${CC:-gcc} cxx=${CXX:-g++} p cache_key
    local args=(-DCMAKE_BUILD_TYPE=Release "-DBIT=$bit")
    local native processor= compiler_prefix=$triplet
    native=$(native_target)
    if [[ $native != "$target" && ! ( $native == linux-* && $target == linux-* ) ]]; then
        case "$target" in
            arm32) processor=arm ;;
            arm64) processor=aarch64 ;;
            linux-amd64) processor=x86_64 ;;
            linux-i386) processor=i686; compiler_prefix=i686-linux-gnu ;;
        esac
        cc=${CC:-$compiler_prefix-gcc}; cxx=${CXX:-$compiler_prefix-g++}
    fi
    if [[ $sysroot != / ]]; then args+=("-DCMAKE_SYSROOT=$sysroot"); fi
    if [[ $target == linux-* ]]; then args+=("-DCMAKE_C_FLAGS=${CFLAGS:-} -m$bit" "-DCMAKE_CXX_FLAGS=${CXXFLAGS:-} -m$bit"); fi
    need "$cc"; need "$cxx"
    cc=$(command -v "$cc"); cxx=$(command -v "$cxx")
    cache_key=$(printf '%s\n' "$qmake" "$qtlib" "$sysroot" "$cc" "$cxx" "${CFLAGS:-}" "${CXXFLAGS:-}" "${LDFLAGS:-}" | sha256sum | cut -c1-16)
    local cache="$root/build/SplitViewer/$target/product-$cache_key" kit
    mkdir -p "$cache"
    exec 9>"$cache/build.lock"
    flock 9
    if [[ -n $processor ]]; then
        printf 'set(CMAKE_SYSTEM_NAME Linux)\nset(CMAKE_SYSTEM_PROCESSOR %s)\n' "$processor" > "$cache/target-toolchain.cmake"
        args+=("-DCMAKE_TOOLCHAIN_FILE=$cache/target-toolchain.cmake")
    fi
    local sdk="$cache/sdk"
    mkdir -p "$sdk/include" "$sdk/lib" "$cache/include"
    for p in protobuf-3.3.0 mbedtls zstandard; do
        CLOUD_REBUILD_SDK_ROOT="$work/vendor" bash "$tools/thirdparty.sh" "$p" "$bit" lib release only </dev/null
        rsync -rltc --delete "$work/vendor/include/${p%%-*}/" "$sdk/include/${p%%-*}/"
    done
    rsync -rlc "$work/vendor/lib/" "$sdk/lib/"
    prepare_proto "$cache"
    kit=$(qt_dir QT_INSTALL_PREFIX)
    export QT5GCC64="$kit" QT5GCC32="$kit"
    echo "CMake Release build directory: $cache"
    cmake -G 'Unix Makefiles' -S "$app" -DSPLITVIEWER_RELEASE_SDK=ON -B "$cache" "${args[@]}" "-DCMAKE_C_COMPILER=$cc" "-DCMAKE_CXX_COMPILER=$cxx" \
        "-DCMAKE_PREFIX_PATH=$kit" "-DQt5_DIR=$qtlib/cmake/Qt5" "-DQT5_GCC=$kit" "-DSDK_ROOT=$sdk"
    cmake --build "$cache" --parallel "$jobs" --target SplitViewer
    mkdir -p "$work/app"
    cp "$cache/SplitViewer" "$work/app/"
    "$("$cxx" -print-prog-name=strip)" --strip-debug "$work/app/SplitViewer"
    pack_linux
}

copy_assets() {
    local dest=$1 p
    mkdir -p "$dest/licenses"
    cp -R "$output/res" "$dest/"
    cp "$root/LICENSE" "$dest/licenses/SplitViewer-LICENSE"
    cp -R "$tools/平台库/Qt5.5.1/licenses" "$dest/licenses/Qt"
    for p in protobuf-3.3.0 mbedtls zstandard zlib libuv; do
        mkdir -p "$dest/licenses/$p"
        cp "$tools/$p/LICENSE" "$dest/licenses/$p/"
    done
    cp "$tools/libuv/LICENSE-extra" "$dest/licenses/libuv/"
    cp "$tools/mbedtls/NOTICE.txt" "$dest/licenses/mbedtls/"
}
publish() {
    file_needed "$1"
    # The staging directory and final file are on the same filesystem.
    chmod 644 "$1"
    mv -f "$1" "$output/$2"
    echo "Installer ready: $output/$2"
}
pack_linux() {
    # Package permissions must not depend on the developer's shell umask.
    umask 022
    local package="$work/deb" prefix="$work/deb/opt/SplitViewer/usr" plugins plugin relative depends
    local desktop=usr/share/applications icon=usr/share/pixmaps
    verify_elf "$work/app/SplitViewer"
    mkdir -p "$prefix/bin" "$package/DEBIAN" "$package/usr/bin" "$package/$desktop" "$package/$icon"
    install -m 755 "$work/app/SplitViewer" "$prefix/bin/"
    ln -s ../../NetClientManager "$prefix/NetClientManager"
    copy_assets "$prefix/bin"
    plugins=$(qt_dir QT_INSTALL_PLUGINS)
    file_needed "$plugins/platforms/libqxcb.so"
    file_needed "$plugins/imageformats/libqjpeg.so"
    for plugin in "$plugins"/platforms/libq{xcb,offscreen}.so "$plugins"/imageformats/*.so \
            "$plugins"/platforminputcontexts/*.so "$plugins"/xcbglintegrations/*.so; do
        [[ -f $plugin ]] || continue
        relative=${plugin#"$plugins"/}
        mkdir -p "$prefix/plugins/${relative%/*}"
        cp -L "$plugin" "$prefix/plugins/$relative"
    done
    printf '[Paths]\nPrefix=..\nPlugins=plugins\n' > "$prefix/bin/qt.conf"
    depends=$(LC_ALL=C deploy_elf "$prefix" "$qtlib" "$sysroot" "$architecture" "$triplet")
    local check notice
    for check in "lib/libicuuc.so.*:icu/license.html" "plugins/imageformats/libqjp2.so:jasper/LICENSE" \
            "plugins/imageformats/libqmng.so:libmng/LICENSE" \
            "plugins/platforminputcontexts/libfcitxplatforminputcontextplugin.so:fcitx-qt5/copyright"; do
        notice=${check#*:}
        if compgen -G "$prefix/${check%%:*}" >/dev/null; then file_needed "$prefix/bin/licenses/Qt/$notice"; fi
    done
    file_needed "$prefix/bin/licenses/Qt/xkbcommon/COPYING"
    # Qt's prebuilt binaries may contain the build machine's absolute RPATH.
    cat > "$work/remove-rpath.cmake" <<'CMAKE'
file(GLOB_RECURSE binaries "${prefix}/lib/*.so*" "${prefix}/plugins/*.so")
list(APPEND binaries "${prefix}/bin/SplitViewer")
foreach(binary IN LISTS binaries)
    file(RPATH_REMOVE FILE "${binary}")
endforeach()
CMAKE
    cmake "-Dprefix=$prefix" -P "$work/remove-rpath.cmake"
    if [[ $sysroot == / && $architecture == "$(dpkg --print-architecture)" ]]; then
        for plugin in "$prefix/bin/SplitViewer" "$prefix"/lib/* "$prefix"/plugins/*/*; do
            LC_ALL=C LD_LIBRARY_PATH="$prefix/lib" ldd -r "$plugin" >"$work/ldd.log" 2>&1
            if grep -E 'not found|undefined symbol' "$work/ldd.log" >&2; then fail "Unresolved symbols in $plugin"; fi
        done
    fi
    # The Qt 5.5 basic font database (used by offscreen) looks below its library directory.
    ln -s /usr/share/fonts/truetype/dejavu "$prefix/lib/fonts"
    cat > "$package/usr/bin/SplitViewer" <<'LAUNCH'
#!/bin/sh
launcher=$(readlink -f -- "$0") || exit 1
prefix="${launcher%/usr/bin/*}/opt/SplitViewer/usr"
for arg do
    case "$arg" in /*) ;; *) if [ -f "$arg" ]; then arg="$PWD/$arg"; fi ;; esac
    set -- "$@" "$arg"
    shift
done
export LD_LIBRARY_PATH="$prefix/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
cd "$prefix/bin" || exit 1
exec ./SplitViewer "$@"
LAUNCH
    chmod 755 "$package/usr/bin/SplitViewer"
    cp "$app/res/SplitViewer.png" "$package/$icon/SplitViewer.png"
    cat > "$package/$desktop/SplitViewer.desktop" <<'DESKTOP'
[Desktop Entry]
Type=Application
Name=SplitViewer
Name[zh_CN]=分屏看图
Exec=SplitViewer %f
Icon=SplitViewer
Terminal=false
Categories=Graphics;Viewer;
DESKTOP
    cat > "$package/DEBIAN/control" <<CONTROL
Package: splitviewer
Version: $version
Architecture: $architecture
Section: graphics
Priority: optional
Maintainer: SplitViewer
Depends: $depends, fonts-dejavu-core
Description: SplitViewer image and embedded-window viewer
CONTROL
    dpkg-deb --build --root-owner-group "$package" "$work/installer.deb"
    dpkg-deb --info "$work/installer.deb" >/dev/null
    publish "$work/installer.deb" "SplitViewer-$version-Linux-$architecture.deb"
}

# Apple and Android have no matching versioned vendor archives in this checkout.
# Build the three static libraries from the pinned sources with the same target ABI.
build_vendor() {
    local sources="$work/vendor-src" sdk=$SPLITVIEWER_VENDOR_SDK p
    local args=(-DCMAKE_BUILD_TYPE=Release "-DSDK=$sdk")
    need cmake; need patch; need tar
    mkdir -p "$sources" "$sdk/include" "$sdk/lib"
    for p in protobuf-3.3.0 zstandard mbedtls; do
        mkdir "$sources/$p"
        tar -xf "$tools/$p/"*.tar.xz -C "$sources/$p" --strip-components=1
        cp -R "$tools/$p/include" "$sdk/include/${p%%-*}"
    done
    cmake "-DVENDOR_SOURCE=$sources" -P "$app/CMakeLists.txt"
    cp "$sdk/include/protobuf/google/protobuf/repeated_field.h" "$sources/protobuf-3.3.0/src/google/protobuf/"
    # These optimizations require CPU extensions outside the baseline for the kit.
    sed '/^#define MBEDTLS_AESNI_C/d; /^#define MBEDTLS_AESCE_C/d' "$tools/mbedtls/include/mbedtls_sdk_config.h" > "$sdk/include/mbedtls/mbedtls_sdk_config.h"
    args+=("-DMBEDTLS_CONFIG_FILE=$sdk/include/mbedtls/mbedtls_sdk_config.h")
    args+=("${platform_args[@]}")
    cmake -S "$app" "-DSPLITVIEWER_VENDOR_SOURCES=$sources" -B "$work/vendor-build" "${args[@]}"
    cmake --build "$work/vendor-build" --parallel "$jobs"
}

build_bundle_dependencies() {
    local kit
    platform_args=()
    case "$target" in
        android*)
            platform_args+=(-DCMAKE_SYSTEM_NAME=Android "-DCMAKE_ANDROID_NDK=$ANDROID_NDK_ROOT"
                "-DCMAKE_ANDROID_ARCH_ABI=$ANDROID_TARGET_ARCH" "-DCMAKE_ANDROID_STL_TYPE=${ANDROID_STL:-gnustl_shared}")
            if [[ -f "$ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake" ]]; then
                platform_args+=("-DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake"
                    "-DANDROID_ABI=$ANDROID_TARGET_ARCH" "-DANDROID_STL=${ANDROID_STL:-gnustl_shared}")
            fi
            local api=${ANDROID_NDK_PLATFORM:-${ANDROID_PLATFORM:-}}
            if [[ -n $api ]]; then platform_args+=("-DCMAKE_SYSTEM_VERSION=${api#android-}"); fi ;;
        *)
            local system=Darwin
            if [[ $target == iOS-* ]]; then system=iOS; fi
            platform_args+=("-DCMAKE_SYSTEM_NAME=$system" "-DCMAKE_OSX_ARCHITECTURES=$apple_arch"
                "-DCMAKE_OSX_SYSROOT=$(xcrun --sdk "$apple_sdk" --show-sdk-path)") ;;
    esac
    case "$target" in
        android32) bit=arm32 ;;
        *intel*) bit=64 ;;
        *) bit=arm64 ;;
    esac
    export SPLITVIEWER_BUILD="$work" SPLITVIEWER_VENDOR_SDK="$work/vendor"
    local cache="$work/components"
    mkdir -p "$cache/include" "$work/app"
    build_vendor
    prepare_proto "$cache"
    kit=$(qt_dir QT_INSTALL_PREFIX)
    export QT5GCC64="$kit" QT5GCC32="$kit"
    cmake -S "$app" -DSPLITVIEWER_RELEASE_SDK=ON -B "$cache" -DCMAKE_BUILD_TYPE=Release "-DBIT=$bit" \
        "-DCMAKE_PREFIX_PATH=$kit" "-DQt5_DIR=$qtlib/cmake/Qt5" "-DQT5_GCC=$kit" \
        "-DSDK_ROOT=$SPLITVIEWER_VENDOR_SDK" "${platform_args[@]}"
    cmake --build "$cache" --parallel "$jobs"
}

build_android() {
    local android="$work/android" templates p
    local signing=(sign --ks "$SPLITVIEWER_ANDROID_KEYSTORE")
    templates="$(qt_dir QT_INSTALL_PREFIX)/src/android/templates"
    file_needed "$templates/AndroidManifest.xml"
    mkdir -p "$work/android-source/assets"
    copy_assets "$work/android-source/assets"
    for p in "$ANDROID_NDK_ROOT"/NOTICE* "$ANDROID_NDK_ROOT"/toolchains/llvm/prebuilt/*/NOTICE*; do
        [[ -f $p ]] || continue
        local component=ndk
        [[ $p != */prebuilt/* ]] || component=llvm
        cp "$p" "$work/android-source/assets/licenses/$component-${p##*/}"
    done
    sed 's/package="org.qtproject.example"/package="org.splitviewer.viewer"/; s/android:versionName="1.0"/android:versionName="1.1"/' \
        "$templates/AndroidManifest.xml" > "$work/android-source/AndroidManifest.xml"
    "$qmake" "$work/app/SplitViewer.pro"
    make -j"$jobs"
    make INSTALL_ROOT="$android" install
    verify_elf "$android/libs/$ANDROID_TARGET_ARCH/libSplitViewer.so"
    "$deploy" --input "$PWD/android-SplitViewer-deployment-settings.json" --output "$android" --release
    if [[ -n ${SPLITVIEWER_ANDROID_KEY_ALIAS:-} ]]; then signing+=(--ks-key-alias "$SPLITVIEWER_ANDROID_KEY_ALIAS"); fi
    if [[ -n ${SPLITVIEWER_ANDROID_STOREPASS:-} ]]; then signing+=(--ks-pass env:SPLITVIEWER_ANDROID_STOREPASS); fi
    if [[ -n ${SPLITVIEWER_ANDROID_KEYPASS:-} ]]; then signing+=(--key-pass env:SPLITVIEWER_ANDROID_KEYPASS); fi
    "$zipalign" -f -p 4 "$android/bin/QtApp-release-unsigned.apk" "$work/aligned.apk"
    "$apksigner" "${signing[@]}" --out "$work/signed.apk" "$work/aligned.apk"
    "$apksigner" verify "$work/signed.apk"
    for p in "lib/$ANDROID_TARGET_ARCH/libSplitViewer.so" assets/licenses/SplitViewer-LICENSE assets/res/close.png; do
        unzip -tq "$work/signed.apk" "$p" >/dev/null || fail "APK is missing $p"
    done
    publish "$work/signed.apk" "SplitViewer-$version-$target.apk"
}

build_apple() {
    local plist="$work/Info.plist.in" key
    cp "$(qt_dir QT_HOST_DATA)/mkspecs/$qt_spec/Info.plist.app" "$plist"
    for key in CFBundleShortVersionString CFBundleVersion; do
        if /usr/libexec/PlistBuddy -c "Print :$key" "$plist" >/dev/null 2>&1; then
            /usr/libexec/PlistBuddy -c "Set :$key $version" "$plist"
        else
            /usr/libexec/PlistBuddy -c "Add :$key string $version" "$plist"
        fi
    done
    if [[ $target == mac-* ]]; then
        sh "$app/SplitViewerIcon.sh" --format ICNS --name SplitViewer --source "$app/res/SplitViewer.png" --output "$work/SplitViewer.icns"
        "$qmake" "$work/app/SplitViewer.pro" "QMAKE_CFLAGS+=-arch $apple_arch" "QMAKE_CXXFLAGS+=-arch $apple_arch" "QMAKE_LFLAGS+=-arch $apple_arch"
        make -j"$jobs"
        xcrun lipo -verify_arch "$apple_arch" SplitViewer.app/Contents/MacOS/SplitViewer
        copy_assets SplitViewer.app/Contents/MacOS
        "$deploy" SplitViewer.app -dmg "-codesign=${SPLITVIEWER_MAC_SIGN_IDENTITY:--}"
        publish "$PWD/SplitViewer.dmg" "SplitViewer-$version-$target.dmg"
    else
        copy_assets "$work/assets"
        "$qmake" "$work/app/SplitViewer.pro" -spec macx-xcode \
            "QMAKE_IOS_DEVICE_ARCHS=$apple_arch" "QMAKE_IOS_SIMULATOR_ARCHS=$apple_arch"
        local args=(-project SplitViewer.xcodeproj -scheme SplitViewer -sdk "$apple_sdk"
            -configuration Release "ARCHS=$apple_arch" ONLY_ACTIVE_ARCH=NO)
        [[ -z ${SPLITVIEWER_IOS_TEAM:-} ]] || args+=("DEVELOPMENT_TEAM=$SPLITVIEWER_IOS_TEAM")
        if [[ $target == iOS-arm64 ]]; then
            xcodebuild "${args[@]}" -archivePath "$work/SplitViewer.xcarchive" archive
            local bundle="$work/SplitViewer.xcarchive/Products/Applications/SplitViewer.app"
            xcrun lipo -verify_arch "$apple_arch" "$bundle/SplitViewer"
            file_needed "$bundle/licenses/SplitViewer-LICENSE"
            xcodebuild -exportArchive -archivePath "$work/SplitViewer.xcarchive" -exportPath "$work/export" -exportOptionsPlist "$SPLITVIEWER_IOS_EXPORT_OPTIONS"
            local ipa=("$work/export/"*.ipa)
            [[ ${#ipa[@]} == 1 ]] || fail "Expected one exported IPA"
            publish "${ipa[0]}" "SplitViewer-$version-$target.ipa"
        else
            local bundle="$work/simulator/SplitViewer.app"
            xcodebuild "${args[@]}" "CONFIGURATION_BUILD_DIR=$work/simulator" CODE_SIGNING_ALLOWED=NO build
            xcrun lipo -verify_arch "$apple_arch" "$bundle/SplitViewer"
            file_needed "$bundle/licenses/SplitViewer-LICENSE"
            codesign --force --sign - "$bundle"
            ditto -c -k --keepParent "$bundle" "$work/simulator.zip"
            publish "$work/simulator.zip" "SplitViewer-$version-$target.app.zip"
        fi
    fi
}

build_windows() {
    case "$host" in MINGW*|MSYS*|CYGWIN*) ;; *) fail 'windows-x64 requires a Windows VS2013 build environment' ;; esac
    local msbuild driver
    msbuild=$(cygpath -u "${MSBUILD_EXE_PATH:-MSBuild.exe}")
    if [[ -z ${MSBUILD_EXE_PATH:-} ]] && ! command -v "$msbuild" >/dev/null; then
        msbuild=$(cygpath -u "${SystemDrive:-C:}/Program Files (x86)/MSBuild/12.0/Bin/MSBuild.exe")
    fi
    need "$msbuild"
    driver=$(cygpath -u "${CLOUD_REBUILD:-$root/common/CloudRebuild/CloudRebuild1.2.exe}")
    file_needed "$driver"
    local qt
    qt=$(cygpath -u "${QTDIR:-C:/Qt/Qt5.5.1_64_2013/5.5/msvc2013_64}")
    [[ $("$qt/bin/qmake.exe" -query QT_VERSION) == 5.5.1 ]] || fail "Expected Windows Qt 5.5.1 in $qt"
    export QTDIR="$(cygpath -w "$qt")" CLOUD_REBUILD="$driver" XUEYELINGSHUANG="$(cygpath -m "$root")/"
    export MSBUILD_EXE_PATH="$(cygpath -w "$(command -v "$msbuild")")"
    export CLOUD_REBUILD_SDK_ROOT="$(cygpath -m "$root")"
    bash -e "$root/src/SplitViewer/version_release.sh" </dev/null
    MSYS2_ARG_CONV_EXCL='*' "$msbuild" "$(cygpath -w "$root/src/SplitViewer/SplitViewer.sln")" /t:Rebuild /p:Configuration=Release /p:Platform=x64
    # The VS post-build step places the standalone Inno recipe beside the fresh DLLs.
    SPLITVIEWER_PACK_NO_PAUSE=1 sh "$root/lib/setup.sh"
    publish "$root/lib/SplitViewer-$version-Windows-x64-Setup.exe" "SplitViewer-$version-Windows-x64-Setup.exe"
}

build_target() (
    target=$1
    if [[ $target == windows-x64 ]]; then build_windows; return; fi
    select_kit
    jobs=${CMAKE_BUILD_PARALLEL_LEVEL:-$(getconf _NPROCESSORS_ONLN || echo 2)}
    [[ $jobs =~ ^[1-9][0-9]*$ ]] || fail "Invalid parallel build count: $jobs"
    work=$(mktemp -d "$output/.build-$target.XXXXXX")
    trap 'rm -rf -- "$work"' EXIT
    trap 'exit 130' INT
    trap 'exit 143' TERM
    echo "Building SplitViewer $version Release for $target (Qt 5.5.1 kit: $qtlib)"
    case "$target" in arm*|linux-*) build_linux; return ;; esac
    build_bundle_dependencies
    export QT_APP_SOURCE="$app"
    cmake -S "$QT_APP_SOURCE" -B "$work/kit-objects" -DQT_KIT_OBJECTS=ON \
        -DCMAKE_BUILD_TYPE=Release "-DWORK=$work" "-DSDK=$SPLITVIEWER_VENDOR_SDK" "-DQt5_DIR=$qtlib/cmake/Qt5" "${platform_args[@]}"
    cmake --build "$work/kit-objects" --config Release --parallel "$jobs"
    cmake "-DQT_DEPLOY_PROJECT=$work/app/SplitViewer.pro" -P "$app/CMakeLists.txt"
    cd "$work/app"
    case "$target" in
        android*) build_android ;;
        mac-*|iOS-*) build_apple ;;
    esac
)

case "${1:-}" in
    --help|-h)
        cat <<'HELP'
Usage: common/SplitViewer/setup.sh [TARGET ...]
No arguments builds a Release installer for the current host in common/SplitViewer.
Targets: linux-amd64, linux-i386, arm32 (armhf), arm64, windows-x64,
         mac-intel (mac-intel64), mac-intel64, mac-apple-silicon64, android32, android64,
         iOS-arm64, iOS-intel-simulator64, iOS-apple-silicon-simulator64.
Use an installed Qt 5.5.1 target kit. SPLITVIEWER_QMAKE selects qmake, or set
SPLITVIEWER_QMAKE_<target> per kit (replace '-' by '_', preserve case).
Linux: SPLITVIEWER_SYSROOT or SPLITVIEWER_SYSROOT_<target> selects a Debian sysroot.
Linux CMake build trees are reused under build/SplitViewer/<target>/.
Android: ANDROID_SDK_ROOT, ANDROID_NDK_ROOT, SPLITVIEWER_ANDROID_KEYSTORE.
iOS device: SPLITVIEWER_IOS_EXPORT_OPTIONS and optionally SPLITVIEWER_IOS_TEAM.
PROTOC selects a host protobuf 3.3.0 compiler. CMAKE_BUILD_PARALLEL_LEVEL controls jobs.
HELP
        exit 0 ;;
esac
if [[ $# == 0 ]]; then set -- "$(native_target)"; fi
targets=()
for arg do
    target=$(normalize "$arg")
    case " ${targets[*]-} " in *" $target "*) ;; *) targets+=("$target") ;; esac
done
for target in "${targets[@]}"; do build_target "$target"; done
