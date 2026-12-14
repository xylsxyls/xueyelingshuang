#!/bin/sh
[ -n "${BASH_VERSION:-}" ] || exec bash "$0" "$@"
base=$(cd "$(dirname "$0")" && pwd -P) || exit 1
product=PdfReader
if [[ -f $base/../../src/$product/$product/CMakeLists.txt ]]; then
    root=$(cd "$base/../.." && pwd -P)
elif [[ -f $base/$product.vcxproj ]]; then
    root=$(cd "$base/../../.." && pwd -P)
else
    root=
fi
# Both packaging paths use the ELF header, independent of the host CPU.
linux_deb_arch() {
    local header flags
    header=$(od -An -tx1 -N20 "$1" | tr -d '[:space:]')
    case "$header" in
        7f454c460201*3e00) echo amd64 ;;
        7f454c460101*0300) echo i386 ;;
        7f454c460201*b700) echo arm64 ;;
        7f454c460101*2800)
            flags=$(od -An -tu1 -j37 -N1 "$1")
            [[ -n $flags ]] && (( flags & 4 )) || return 1
            echo armhf ;;
        *) return 1 ;;
    esac
}
if [[ -z $root || ${1:-} == --package-only || ${PDFREADER_PACKAGE_ONLY:-0} == 1 ]]; then
    [[ ${1:-} != --package-only ]] || shift
    set -eu
stage=
result=

fail()
{
    printf 'Packaging failed: %s\n' "$*" >&2
    exit 1
}

finish()
{
    status=$?
    trap - EXIT
    if [ -n "$stage" ]; then
        case "$stage" in
            "$base"/.pdfreader-setup.*)
                if [ -L "$stage" ] || ! rm -rf -- "$stage"; then status=1; fi ;;
            *) status=1 ;;
        esac
    fi
    if [ "$status" -ne 0 ] && [ -t 0 ] && [ "${PDFREADER_PACK_NO_PAUSE:-0}" != 1 ]; then
        printf '\nPress Enter to close...'
        read -r answer || :
    fi
    exit "$status"
}
trap finish EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

require_file() { [ -s "$1" ] || fail "Required input missing: $1"; }
require_tool() { command -v "$1" >/dev/null 2>&1 || fail "Required tool missing: $1"; }

find_tools()
{
    tools_dir=${PDFREADER_TOOLS_DIR:-}
    if [ -z "$tools_dir" ]; then
        for candidate in "$base/../../tools" "$base/../tools" "$base/../../../tools" "${XUEYELINGSHUANG:-}/tools"; do
            if [ -s "$candidate/pdfium/LICENSE" ]; then
                tools_dir=$candidate
                break
            fi
        done
    fi
    [ -n "$tools_dir" ] || fail 'Set PDFREADER_TOOLS_DIR to the repository tools directory'
    tools_dir=$(CDPATH= cd -- "$tools_dir" && pwd -P) || fail 'Invalid PDFREADER_TOOLS_DIR'
    require_file "$tools_dir/pdfium/LICENSE"
}

copy_resources()
{
    require_file "$base/res/PdfReader.png"
    mkdir -p "$1/res" || fail 'Cannot prepare resources'
    cp -pR "$base/res/." "$1/res/" || fail 'Cannot copy resources'
    for vendor in protobuf-3.3.0 mbedtls zstandard pdfium; do
        mkdir -p "$1/licenses/$vendor" || fail 'Cannot prepare license directory'
        cp -p "$tools_dir/$vendor/LICENSE" "$1/licenses/$vendor/" || fail "Cannot copy $vendor license"
    done
    cp -p "$tools_dir/mbedtls/NOTICE.txt" "$1/licenses/mbedtls/" || fail 'Cannot copy Mbed TLS notice'
    mkdir -p "$1/licenses/pdfium/upstream" "$1/licenses/Qt-5.5.1" || fail 'Cannot prepare upstream license directories'
    cp -pR "$tools_dir/pdfium/licenses/." "$1/licenses/pdfium/upstream/" || fail 'Cannot copy upstream PDFium notices'
    cp -pR "$tools_dir/平台库/Qt5.5.1/licenses/." "$1/licenses/Qt-5.5.1/" || fail 'Cannot copy Qt notices'
}

pack_windows()
{
    require_tool cygpath
    PDFREADER_TOOLS_DIR=$(cygpath -w "$tools_dir") || fail 'Invalid tools directory'
    export PDFREADER_TOOLS_DIR
    require_file "$base/PdfReader1.1.exe"
    require_file "$base/PdfReader.iss"
    set -- $(od -An -tu1 -j60 -N4 "$base/PdfReader1.1.exe")
    [ "$#" -eq 4 ] || fail 'Invalid executable'
    offset=$(($1 + $2 * 256 + $3 * 65536 + $4 * 16777216))
    [ "$(od -An -tx1 -j"$offset" -N6 "$base/PdfReader1.1.exe" | tr -d ' \r\n')" = 504500006486 ] || fail 'Expected Windows x64 executable'
    for name in PdfReaderCore PdfEngine pdfium Account NetSender NetInterface NetChannel ProcessWork SharedMemory CEncodeDecode Compress ProtoMessageManager Variant CStringManager CSystem CTaskThreadManager Semaphore IntDateTime LogManager CDump QssString QtControls DialogManager EO_XmlSax2Parser; do
        require_file "$base/$name.dll"
    done
    require_file "$base/res/PdfReader.png"
    qt=$(cygpath -u "${QTDIR:-${SystemDrive:-C:}/Qt/Qt5.5.1_64_2013/5.5/msvc2013_64}") || fail 'Invalid QTDIR'
    crt=$(cygpath -u "${VC120DIR:-${SystemDrive:-C:}/Program Files (x86)/Microsoft Visual Studio 12.0/VC/redist/x64/Microsoft.VC120.CRT}") || fail 'Invalid VC120DIR'
    crt14=$(cygpath -u "${VC14DIR:-$tools_dir/平台库/v14/x64}") || fail 'Invalid VC14DIR'
    for name in Qt5Core Qt5Gui Qt5Widgets libEGL libGLESv2 opengl32sw; do require_file "$qt/bin/$name.dll"; done
    for plugin in platforms/qwindows imageformats/qico imageformats/qjpeg; do require_file "$qt/plugins/$plugin.dll"; done
    for name in msvcp120 msvcr120; do require_file "$crt/$name.dll"; done
    for name in msvcp140 msvcp140_1 vcruntime140 vcruntime140_1; do require_file "$crt14/$name.dll"; done
    QTDIR=$(cygpath -w "$qt") || fail 'Invalid Qt path'
    VC120DIR=$(cygpath -w "$crt") || fail 'Invalid VC120 path'
    VC14DIR=$(cygpath -w "$crt14") || fail 'Invalid VC14 path'
    export QTDIR VC120DIR VC14DIR
    compiler=${INNO_COMPILER:-}
    if [ -n "$compiler" ]; then
        compiler=$(cygpath -u "$compiler") || fail 'Invalid INNO_COMPILER'
    else
        for directory in "${ProgramW6432:-C:/Program Files}" "${SystemDrive:-C:}/Program Files (x86)"; do
            directory=$(cygpath -u "$directory") || fail 'Invalid tools directory'
            for release in 7 6; do
                for name in ISIDE.exe ISCC.exe; do
                    if [ -f "$directory/Inno Setup $release/$name" ]; then
                        compiler="$directory/Inno Setup $release/$name"
                        break 3
                    fi
                done
            done
        done
    fi
    [ -n "$compiler" ] || fail 'Install Inno Setup 6.3+ or set INNO_COMPILER'
    script=$(cygpath -w "$base/PdfReader.iss") || fail 'Invalid script path'
    case "$compiler" in
        *[Ii][Ss][Ii][Dd][Ee].[Ee][Xx][Ee])
            MSYS2_ARG_CONV_EXCL='*' "$compiler" /cc "$script" || fail 'Inno compilation failed' ;;
        *[Ii][Ss][Cc][Cc].[Ee][Xx][Ee])
            MSYS2_ARG_CONV_EXCL='*' "$compiler" "$script" || fail 'Inno compilation failed' ;;
        *) fail 'INNO_COMPILER must name ISIDE.exe or ISCC.exe' ;;
    esac
    result="$base/PdfReader-1.1-Windows-x64-Setup.exe"
}

pack_linux()
{
    require_tool dpkg-deb
    require_tool dpkg
    require_tool ldd
    deploy=${LINUXDEPLOYQT:-linuxdeployqt}
    require_tool "$deploy"
    executable="$base/PdfReader1.1"
    [ -s "$executable" ] || executable="$base/PdfReader"
    require_file "$executable"
    arch=$(linux_deb_arch "$executable") || fail "Unsupported Linux ELF or ABI: $executable"
    [[ $(dpkg --print-architecture) == "$arch" ]] || fail "--package-only requires a native $arch environment; use the repository setup.sh to cross-package"
    stage=$(mktemp -d "$base/.pdfreader-setup.XXXXXX") || fail 'Cannot prepare package staging'
    package="$stage/package"
    app="$package/opt/PdfReader"
    mkdir -p "$app/bin" "$app/lib" "$package/DEBIAN" "$package/usr/bin" "$package/usr/share/applications" "$package/usr/share/pixmaps" || fail 'Cannot prepare package directories'
    cp -p "$executable" "$app/bin/PdfReader" || fail 'Cannot copy executable'
    copy_resources "$app/bin"
    for name in PdfReaderCore PdfEngine pdfium Account NetSender ProcessWork SharedMemory CEncodeDecode Compress CorrespondParam NetInterface NetChannel CStringManager CSystem CTaskThreadManager Semaphore IntDateTime LogManager CDump QssString QtControls DialogManager EO_XmlSax2Parser ProtoMessageManager Variant; do
        for library in "$base/lib$name.so"*; do
            [ ! -e "$library" ] || cp -pP "$library" "$app/lib/" || fail "Cannot copy $library"
        done
    done
    require_file "$app/lib/libpdfium.so"
    printf '[Desktop Entry]\nType=Application\nName=PDF阅读器\nExec=PdfReader -- %%f\nIcon=PdfReader\nTerminal=false\nCategories=Office;Viewer;\n' > "$package/usr/share/applications/PdfReader.desktop" || fail 'Cannot write desktop entry'
    LD_LIBRARY_PATH="$app/lib:$base${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" "$deploy" "$app/bin/PdfReader" -bundle-non-qt-libs -no-strip -always-overwrite || fail 'Linux runtime deployment failed'
    for binary in "$app/bin/PdfReader" "$app/lib/"*.so*; do
        [ -e "$binary" ] || continue
        LD_LIBRARY_PATH="$app/lib" ldd "$binary" > "$stage/dependencies.txt" || fail "Dependency inspection failed: $binary"
        if grep -q 'not found' "$stage/dependencies.txt"; then fail "Unresolved dependencies: $binary"; fi
    done
    ln -s /opt/PdfReader/bin/res/PdfReader.png "$package/usr/share/pixmaps/PdfReader.png" || fail 'Cannot register menu icon'
    printf '%s\n' '#!/bin/sh' 'export LD_LIBRARY_PATH="/opt/PdfReader/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"' 'exec /opt/PdfReader/bin/PdfReader "$@"' > "$package/usr/bin/PdfReader" || fail 'Cannot write launcher'
    chmod 755 "$package/usr/bin/PdfReader" "$app/bin/PdfReader" || fail 'Cannot set executable permissions'
    printf 'Package: pdfreader\nVersion: 1.1\nSection: text\nPriority: optional\nArchitecture: %s\nMaintainer: PdfReader\nDepends: libc6, libstdc++6, libgcc1 | libgcc-s1\nDescription: PDF reader and practical page tools\n' "$arch" > "$package/DEBIAN/control" || fail 'Cannot write package metadata'
    dpkg-deb --build --root-owner-group -Zxz -z9 "$package" "$stage/installer.deb" || fail 'dpkg-deb failed'
    dpkg-deb --info "$stage/installer.deb" >/dev/null || fail 'Invalid Debian package'
    result="$base/PdfReader-1.1-Linux-$arch.deb"
    mv "$stage/installer.deb" "$result" || fail 'Cannot publish Debian package'
}

pack_macos()
{
    require_tool ditto
    deploy=${MACDEPLOYQT:-macdeployqt}
    require_tool "$deploy"
    bundle="$base/PdfReader1.1.app"
    [ -d "$bundle" ] || bundle="$base/PdfReader.app"
    require_file "$bundle/Contents/Info.plist"
    stage=$(mktemp -d "$base/.pdfreader-setup.XXXXXX") || fail 'Cannot prepare package staging'
    app="$stage/PdfReader.app"
    ditto "$bundle" "$app" || fail 'Cannot copy application bundle'
    copy_resources "$app/Contents/MacOS"
    for name in PdfReaderCore PdfEngine pdfium Account NetSender ProcessWork SharedMemory CEncodeDecode Compress CorrespondParam NetInterface NetChannel CStringManager CSystem CTaskThreadManager Semaphore IntDateTime LogManager CDump QssString QtControls DialogManager EO_XmlSax2Parser ProtoMessageManager Variant; do
        for library in "$base/lib$name.dylib" "$base/lib$name."[0-9]*.dylib; do
            [ ! -e "$library" ] || cp -pP "$library" "$app/Contents/MacOS/" || fail "Cannot copy $library"
        done
    done
    require_file "$app/Contents/MacOS/libpdfium.dylib"
    set -- "$app" -dmg -no-strip -always-overwrite
    for library in "$app/Contents/MacOS/"*.dylib; do
        [ ! -e "$library" ] || set -- "$@" "-executable=$library"
    done
    "$deploy" "$@" || fail 'macOS runtime deployment failed'
    result="$base/PdfReader-1.1-macOS.dmg"
    require_file "$stage/PdfReader.dmg"
    mv "$stage/PdfReader.dmg" "$result" || fail 'Cannot publish disk image'
}

case "${1:-}" in
    --help) printf '%s\n' 'Run sh setup.sh beside the built product. Uses installed Inno Setup / linuxdeployqt and dpkg-deb / macdeployqt. Never installs or launches the application.'; exit 0 ;;
    '') ;;
    *) fail "Unknown argument: $1" ;;
esac
find_tools
case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*) pack_windows ;;
    Linux*) pack_linux ;;
    Darwin*) pack_macos ;;
    *) fail 'Unsupported packaging platform' ;;
esac
require_file "$result"
printf 'Package created: %s\n' "$result"
    exit
fi

set -euo pipefail
export LC_ALL=C
client="$root/src/$product/$product"
out=$root/common/PdfReader
tools=${PDFREADER_TOOLS_DIR:-$root/tools}
jobs=${CMAKE_BUILD_PARALLEL_LEVEL:-$(getconf _NPROCESSORS_ONLN || echo 4)}
version=1.1
host=$(uname -s)
fail() { echo "PdfReader: $*" >&2; exit 1; }
need() { command -v "$1" >/dev/null || fail "Missing tool for $target: $1"; }

usage() {
    cat <<'HELP'
Usage: common/PdfReader/setup.sh [TARGET ...]
No arguments builds a Release installer for this computer in common/PdfReader.
Linux: linux-amd64, linux-i386, arm32, arm64
macOS: mac-intel (alias for mac-intel64), mac-intel64, mac-apple-silicon64
Android: android32, android64
iOS: iOS-arm64, iOS-intel-simulator64, iOS-apple-silicon-simulator64
Windows: windows-x64 (VS2013, Qt 5.5.1, existing CloudRebuild and Inno Setup)
Use PDFREADER_QMAKE or a per-target variable, e.g. PDFREADER_QMAKE_ARM64.
32-bit Linux build hosts need a native CLOUD_REBUILD. For linux-i386 supply a matching PDFium SDK.
Linux cross kits need a target Debian sysroot (Qt kit or PDFREADER_SYSROOT_ARM64).
Android requires SDK, NDK, release keystore (PDFREADER_ANDROID_KEYSTORE, optionally
PDFREADER_ANDROID_KEY_ALIAS, PDFREADER_ANDROID_STOREPASS, PDFREADER_ANDROID_KEYPASS).
iOS device export needs PDFREADER_IOS_EXPORT_OPTIONS and optionally PDFREADER_IOS_TEAM.
PDFium is selected from the target Release libraries under tools/pdfium/lib.
HELP
}
native_target() {
    case "$host:$(uname -m)" in
        Linux:x86_64|Linux:amd64) echo linux-amd64 ;;
        Linux:i?86) echo linux-i386 ;;
        Linux:aarch64|Linux:arm64) echo arm64 ;;
        Linux:armv*|Linux:arm) echo arm32 ;;
        Darwin:x86_64) echo mac-intel64 ;;
        Darwin:arm64) echo mac-apple-silicon64 ;;
        MINGW*:*|MSYS*:*|CYGWIN*:*) echo windows-x64 ;;
        *) fail "Unknown native target $host $(uname -m)" ;;
    esac
}
setting() {
    local suffix name
    suffix=$(printf '%s' "$target" | tr 'a-z-' 'A-Z_')
    name=${1}_$suffix
    printf '%s' "${!name:-${!1:-}}"
}
qt_dir() {
    local dir
    dir=$("$qmake" -query "$1/get")
    [[ -d $dir ]] || dir=$("$qmake" -query "$1")
    [[ -d $dir ]] || fail "Missing $1 in Qt kit $qmake"
    printf '%s\n' "$dir"
}
verify_elf() {
    local identity
    identity=$(od -An -tx1 -N20 "$1" | tr -d '[:space:]')
    [[ $identity == 7f454c46"$elf_class"01*"$elf_machine" ]] || fail "$1 does not match $target"
}
select_kit() {
    local hint= fallback= qtcore
    cmake_args=()
    case "$target" in
        linux-amd64) arch=amd64; triple=x86_64-linux-gnu; hint=${QT5GCC64:-}; elf_class=02; elf_machine=3e00 ;;
        linux-i386) arch=i386; triple=i386-linux-gnu; hint=${QT5GCC32:-}; elf_class=01; elf_machine=0300 ;;
        arm32) arch=armhf; triple=arm-linux-gnueabihf; hint=${QT5GCCARM32:-}; elf_class=01; elf_machine=2800 ;;
        arm64) arch=arm64; triple=aarch64-linux-gnu; hint=${QT5GCCARM64:-}; elf_class=02; elf_machine=b700 ;;
        android32|android64)
            export ANDROID_SDK_ROOT=${ANDROID_SDK_ROOT:-${ANDROID_HOME:-}} ANDROID_NDK_ROOT=${ANDROID_NDK_ROOT:-${ANDROID_NDK_HOME:-}}
            [[ -d $ANDROID_SDK_ROOT/build-tools && -d $ANDROID_NDK_ROOT/toolchains ]] || fail "$target needs an installed Android SDK and NDK"
            if [[ $target == android32 ]]; then abi=armeabi-v7a; elf_class=01; elf_machine=2800
            else abi=arm64-v8a; elf_class=02; elf_machine=b700; fi
            export ANDROID_TARGET_ARCH=$abi ANDROID_HOME=$ANDROID_SDK_ROOT
            cmake_args+=(-DCMAKE_SYSTEM_NAME=Android "-DCMAKE_ANDROID_NDK=$ANDROID_NDK_ROOT" "-DCMAKE_ANDROID_ARCH_ABI=$abi")
            if [[ -f $ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake ]]; then
                cmake_args+=("-DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake" "-DANDROID_ABI=$abi")
            fi
            # The pinned PDFium Android binaries were built for API 23.
            local api=${ANDROID_NDK_PLATFORM:-${ANDROID_PLATFORM:-android-23}}
            api=${api#android-}
            [[ $api =~ ^[0-9]+$ && $api -ge 23 ]] || fail "Android PDFium 8035 requires API 23 or newer"
            export ANDROID_NDK_PLATFORM=android-$api
            cmake_args+=("-DCMAKE_SYSTEM_VERSION=$api")
            [[ ! -f $ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake ]] || cmake_args+=("-DANDROID_PLATFORM=android-$api")
            if [[ -n ${ANDROID_STL:-} ]]; then cmake_args+=("-DCMAKE_ANDROID_STL_TYPE=$ANDROID_STL" "-DANDROID_STL=$ANDROID_STL"); fi
            ;;
        mac-*|iOS-*)
            need xcrun
            case "$target" in
                mac-*) apple_sdk=macosx; system=Darwin ;;
                iOS-arm64) apple_sdk=iphoneos; system=iOS ;;
                *) apple_sdk=iphonesimulator; system=iOS ;;
            esac
            case "$target" in *intel*) apple_arch=x86_64 ;; *) apple_arch=arm64 ;; esac
            cmake_args+=("-DCMAKE_SYSTEM_NAME=$system" "-DCMAKE_OSX_ARCHITECTURES=$apple_arch"
                "-DCMAKE_OSX_SYSROOT=$(xcrun --sdk "$apple_sdk" --show-sdk-path)")
            xcrun --sdk "$apple_sdk" --find clang++ >/dev/null || fail "Missing $apple_sdk SDK"
            ;;
        windows-x64)
            case "$host" in MINGW*|MSYS*|CYGWIN*) ;; *) fail 'windows-x64 requires Windows and MSBuild' ;; esac
            need cygpath; need "${MSBUILD:-MSBuild.exe}"
            [[ -f ${CLOUD_REBUILD:-$root/common/CloudRebuild/CloudRebuild1.2.exe} ]] || fail "Missing existing Windows CloudRebuild executable"
            return ;;
    esac
    need cmake; need make; need python3; need patch
    if [[ $target == arm* && $target != "$(native_target)" ]]; then
        fallback="$root/lib/lumaplayer-toolchains/$arch/qt5.5.1"
        if [[ -z $hint && -x $fallback/bin/qmake ]]; then hint=$fallback; fi
    fi
    qmake=$(setting PDFREADER_QMAKE)
    qmake=${qmake:-${hint:+$hint/bin/}qmake}
    need "$qmake"
    qmake=$(command -v "$qmake")
    [[ $("$qmake" -query QT_VERSION) == 5.5.1 ]] || fail "$target needs a Qt 5.5.1 kit (PDFREADER_QMAKE)"
    qtlib=$(qt_dir QT_INSTALL_LIBS)
    qtbin=$(qt_dir QT_HOST_BINS)
    spec=$("$qmake" -query QMAKE_XSPEC)
    case "$target:$spec" in
        arm*:linux*|arm*:devices/*|linux-*:linux*)
            [[ $(linux_deb_arch "$qtlib/libQt5Core.so.5") == "$arch" ]] || fail "Qt kit does not match $arch"
            need dpkg-deb; need dpkg-query; need readelf
            sysroot=$(setting PDFREADER_SYSROOT)
            sysroot=${sysroot:-$("$qmake" -query QT_SYSROOT)}
            sysroot=${sysroot:-/}
            sysroot=$(cd "$sysroot" && pwd -P) || fail "Invalid target sysroot"
            [[ -f $sysroot/var/lib/dpkg/status ]] && dpkg-query --admindir="$sysroot/var/lib/dpkg" -W -f='${Status}' "libc6:$arch" 2>/dev/null | grep -q 'install ok installed' || fail "Missing $arch Debian sysroot (PDFREADER_SYSROOT)"
            if [[ -n $fallback && $qmake == "$fallback/bin/qmake" ]]; then
                export PATH="$root/lib/lumaplayer-toolchains/gcc/usr/bin:$PATH"
            fi
            linux_cc=
            linux_cxx=
            linux_x86_flags=
            if [[ -z ${CMAKE_TOOLCHAIN_FILE:-} && $target != "$(native_target)" ]]; then
                case "$(native_target):$target" in
                    linux-amd64:linux-i386) linux_x86_flags=-m32 ;;
                    *)
                        local compiler_triple=$triple
                        [[ $target != linux-i386 ]] || compiler_triple=i686-linux-gnu
                        linux_cc="$compiler_triple-gcc"; linux_cxx="$compiler_triple-g++"
                        need "$linux_cc"; need "$linux_cxx" ;;
                esac
            fi
            ;;
        android*:android*)
            # Match the STL linked by the target Qt kit.
            local stl=${ANDROID_STL:-}
            if [[ -z $stl ]]; then
                case "$(LC_ALL=C strings "$qtlib/libQt5Core.so" | sed -n '/^libgnustl_shared\.so$/p')" in
                    libgnustl_shared.so) stl=gnustl_shared ;;
                    *) stl=c++_shared ;;
                esac
                cmake_args+=("-DCMAKE_ANDROID_STL_TYPE=$stl")
                [[ ! -f $ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake ]] || cmake_args+=("-DANDROID_STL=$stl")
            fi
            verify_elf "$qtlib/libQt5Core.so"; need "$qtbin/androiddeployqt"; need ant; need java; need unzip
            [[ -f ${PDFREADER_ANDROID_KEYSTORE:-} ]] || fail "Set PDFREADER_ANDROID_KEYSTORE for release signing"
            signer=${APKSIGNER:-$(command -v apksigner || true)}
            if [[ -z $signer ]]; then
                for signer in "$ANDROID_SDK_ROOT"/build-tools/*/apksigner; do [[ ! -x $signer ]] || break; done
            fi
            need "$signer"; zipalign=${ZIPALIGN:-$(dirname "$signer")/zipalign}; need "$zipalign" ;;
        mac-*:macx-ios*) fail "$target needs a macOS Qt kit" ;;
        mac-*:macx-*) need "$qtbin/macdeployqt"
            qtcore="$qtlib/QtCore.framework/QtCore"
            [[ -e $qtcore ]] || qtcore="$qtlib/libQt5Core.dylib"
            xcrun lipo -verify_arch "$apple_arch" "$qtcore" || fail "QtCore lacks $apple_arch" ;;
        iOS-*:macx-ios*)
            need xcodebuild
            qtcore="$qtlib/libQt5Core.a"
            [[ -f $qtcore ]] || qtcore="$qtlib/QtCore.framework/QtCore"
            xcrun lipo -verify_arch "$apple_arch" "$qtcore" || fail "QtCore lacks $apple_arch"
            if [[ $target == iOS-arm64 && ! -f ${PDFREADER_IOS_EXPORT_OPTIONS:-} ]]; then fail "Set PDFREADER_IOS_EXPORT_OPTIONS to the signing/export plist"; fi ;;
        *) fail "$target cannot use Qt mkspec $spec ($qmake)" ;;
    esac
}
build_linux_sdk() {
    local kit bit processor directory
    case "$target" in
        linux-amd64) bit=64; processor=x86_64 ;;
        linux-i386) bit=32; processor=i686 ;;
        arm32) bit=arm32; processor=arm ;;
        arm64) bit=arm64; processor=aarch64 ;;
    esac
    mkdir -p "$work/src" "$work/lib" "$work/include"
    for directory in "$root"/src/*; do
        case "${directory##*/}" in
            temp) ;;
            ProtoMessageManager) cp -R "$directory" "$work/src/" ;;
            *) ln -s "$directory" "$work/src/" ;;
        esac
    done
    ln -s "$tools" "$work/tools"
    export XUEYELINGSHUANG="$work/" CLOUD_REBUILD_SDK_ROOT="$work"
    if [[ -z ${CLOUD_REBUILD:-} ]]; then
        case "$(native_target)" in
            linux-amd64) CLOUD_REBUILD="$root/common/CloudRebuild/CloudRebuild1.2" ;;
            arm64) CLOUD_REBUILD="$root/common/CloudRebuild/CloudRebuild1.2_arm64" ;;
            *) fail "Set CLOUD_REBUILD to a build driver executable for $(uname -m)" ;;
        esac
    fi
    export CLOUD_REBUILD
    [[ -x $CLOUD_REBUILD ]] || fail "Missing host build driver: $CLOUD_REBUILD"
    if [[ -z ${CMAKE_TOOLCHAIN_FILE:-} ]]; then
        export CMAKE_TOOLCHAIN_FILE="$work/toolchain.cmake"
        printf 'set(CMAKE_SYSTEM_NAME Linux)\nset(CMAKE_SYSTEM_PROCESSOR %s)\n' "$processor" > "$CMAKE_TOOLCHAIN_FILE"
        if [[ -n $linux_cc ]]; then
            printf 'set(CMAKE_C_COMPILER %s)\nset(CMAKE_CXX_COMPILER %s)\n' "$linux_cc" "$linux_cxx" >> "$CMAKE_TOOLCHAIN_FILE"
        elif [[ -n $linux_x86_flags ]]; then
            printf 'set(CMAKE_C_FLAGS_INIT %s)\nset(CMAKE_CXX_FLAGS_INIT %s)\n' "$linux_x86_flags" "$linux_x86_flags" >> "$CMAKE_TOOLCHAIN_FILE"
        fi
    fi
    local sysroot_args=()
    if [[ $sysroot != / ]]; then
        export CMAKE_SYSROOT="$sysroot"
        sysroot_args+=("-DCMAKE_SYSROOT=$sysroot")
    fi
    # QtGui's .prl links -lGL. Runtime-only Debian sysroots retain its SONAME.
    local gl="$sysroot/usr/lib/$triple/libGL.so.1"
    if [[ -f $gl && ! -e ${gl%.1} ]]; then
        [[ $(linux_deb_arch "$gl") == "$arch" ]] || fail "libGL does not match $arch"
        ln -s "$gl" "$work/lib/libGL.so"
    fi
    kit=$(qt_dir QT_INSTALL_PREFIX)
    export QT5_TARGET_CMAKE_DIR="$qtlib/cmake"
    export QT5GCC64="$kit" QT5GCC32="$kit" QT5GCCARM32="$kit" QT5GCCARM64="$kit" CMAKE_PREFIX_PATH="$kit${CMAKE_PREFIX_PATH:+:$CMAKE_PREFIX_PATH}"
    bash -e "$root/src/$product/version_release.sh" "$bit" </dev/null
    cmake -S "$client" -B "$ui" -DCMAKE_BUILD_TYPE=Release -DDEBUGRELEASE=release "-DBIT=$bit" \
        "-DSDK_ROOT=$work" "-DQt5_DIR=$qtlib/cmake/Qt5" "-DCMAKE_TOOLCHAIN_FILE=$CMAKE_TOOLCHAIN_FILE" "${sysroot_args[@]}"
    cmake --build "$ui" --config Release --parallel "$jobs"
}
build_engine_kit() {
    local bit
    case "$target" in android32) bit=arm32 ;; *intel*) bit=64 ;; *) bit=arm64 ;; esac
    cmake -S "$root/src/PdfEngine/scripts" -B "$work/engine-build" -DPDFENGINE_PRIVATE_SDK=ON \
        "-DPDFENGINE_KIT_TARGET=$target" "-DBIT=$bit" -DCMAKE_BUILD_TYPE=Release \
        "-DCMAKE_INSTALL_PREFIX=$work" "${cmake_args[@]}"
    cmake --build "$work/engine-build" --config Release --parallel "$jobs"
    cmake --install "$work/engine-build" --config Release
    if [[ $target == mac-* || $target == iOS-* ]]; then
        read -r apple_min < "$work/engine-build/apple-min.txt"
        cmake_args+=("-DCMAKE_OSX_DEPLOYMENT_TARGET=$apple_min")
    fi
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
    private = [app / "bin", app / "lib", build, qt]
    # The loader, glibc, and libraries that load OS drivers/configuration are
    # installed by apt together with their matching plugins and data.
    os_abi = re.compile(r"(ld-linux[^/]*|lib(c|m|dl|rt|pthread|resolv|util|anl|nss_\w+|"
                        r"GL\w*|EGL\w*|asound|pulse\w*|fontconfig|X11))\.so(\..*)?$")
    needed_packages = {}
    owners = {}
    permissive_env = dict(os.environ, LC_ALL="C")
    seen = set()
    queue = [p for p in app.rglob("*") if p.is_file() and not p.is_symlink()
             and (".so" in p.name or p == app / "bin/PdfReader")]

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

    def package_dependency(package):
        # Every private library was resolved against this sysroot, including its
        # versioned glibc symbols. Use the actually tested OS package floor.
        version = subprocess.check_output(["dpkg-query", f"--admindir={admin}", "-W",
                                           "-f=${Version}", package], text=True).strip()
        return f"{package.split(':')[0]} (>= {version})"

    def system_license(package):
        name = package.split(":")[0]
        dest = app / "bin/licenses/system" / name / "copyright"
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
                        needed_packages[soname] = package_dependency(pkg)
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
resources() {
    local dest=$1
    mkdir -p "$dest/res" "$dest/licenses"
    cp -R "$out/res/." "$dest/res/"
    cp "$root/src/PdfReader/PdfReader/res/PdfReader.png" "$dest/res/"
    cp "$root/LICENSE" "$dest/licenses/PdfReader-LICENSE"
    local vendor
    for vendor in mbedtls protobuf-3.3.0 zstandard pdfium; do
        mkdir -p "$dest/licenses/$vendor"
        cp "$tools/$vendor/LICENSE" "$dest/licenses/$vendor/"
    done
    cp "$tools/mbedtls/NOTICE.txt" "$dest/licenses/mbedtls/"
    cp -R "$tools/pdfium/licenses/binaries/." "$dest/licenses/pdfium/"
    mkdir -p "$dest/licenses/pdfium/upstream"
    cp -R "$tools/pdfium/licenses/LICENSE" "$tools/pdfium/licenses/third_party" "$dest/licenses/pdfium/upstream/"
    cp -R "$tools/平台库/Qt5.5.1/licenses" "$dest/licenses/Qt-5.5.1"
}
# Sourced after the target compiler, Qt kit and PDFium have been selected.
build_dependencies() {
    local module directory archive proto host_tool protoc
    local modules="Account CDump CEncodeDecode CStringManager CSystem CTaskThreadManager Compress CorrespondParam DialogManager EO_XmlSax2Parser IntDateTime LockFreeHashMap LockFreeMap LockFreeQueue LogManager ManagerBase NetChannel NetInterface PdfReaderCore QssString QtControls Semaphore Variant"
    case "$target" in
        android*|iOS-*) modules="$modules NetPeer NetWork" ;;
        *) modules="$modules NetSender ProcessWork SharedMemory" ;;
    esac
    mkdir -p "$work/include" "$work/vendor" "$work/lib"
    for module in $modules; do
        ln -s "$root/src/$module/$module/src" "$work/include/$module"
    done
    if [[ -d $work/include/NetWork ]]; then
        mkdir "$work/include/NetSender"
        cp "$work/include/NetWork/NetSenderAPI.h" "$work/include/NetSender/"
    fi
    for module in protobuf-3.3.0 mbedtls zstandard; do
        directory="$work/vendor/$module"
        mkdir "$directory"
        archive=("$tools/$module/"*.tar.xz)
        tar xf "${archive[0]}" -C "$directory" --strip-components=1
    done
    cmake "-DVENDOR_SOURCE=$work/vendor" -P "$client/CMakeLists.txt"
    cp "$tools/protobuf-3.3.0/include/google/protobuf/repeated_field.h" "$work/vendor/protobuf-3.3.0/src/google/protobuf/"
    proto="$work/include/ProtoMessageManager"
    cp -R "$root/src/ProtoMessageManager/ProtoMessageManager/src" "$proto"
    protoc=${PROTOC:-}
    if [[ -z $protoc ]]; then
        if host_tool=$(bash "$tools/thirdparty.sh" --host-tool protobuf-3.3.0 protoc 2>/dev/null); then
            protoc="$tools/protobuf-3.3.0/$host_tool"
        else
            # Build the matching host generator when this host has no shipped binary.
            cmake -S "$work/vendor/protobuf-3.3.0/cmake" -B "$work/host-protobuf" \
                -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_STANDARD=11 -Dprotobuf_BUILD_TESTS=OFF -Dprotobuf_WITH_ZLIB=OFF
            cmake --build "$work/host-protobuf" --parallel "$jobs" --target protoc
            protoc="$work/host-protobuf/protoc"
        fi
    fi
    if [[ -f $protoc && ! -x $protoc ]]; then
        install -m 755 "$protoc" "$work/protoc"
        protoc="$work/protoc"
    fi
    [[ $("$protoc" --version) == 'libprotoc 3.3.0' ]] || fail "Missing host protoc 3.3.0 (PROTOC)"
    "$protoc" -I="$proto" --cpp_out="$proto" "$proto/ProtoMessage.proto"
    ln -s "$work/vendor/zstandard/lib" "$work/include/zstandard"
    sed '/^#define MBEDTLS_AESNI_C/d; /^#define MBEDTLS_AESCE_C/d' "$tools/mbedtls/include/mbedtls_sdk_config.h" > "$work/include/mbedtls_sdk_config.h"
    cmake -S "$client" -DPDFREADER_CROSS_DEPENDENCIES=ON -B "$work/cmake" -DCMAKE_BUILD_TYPE=Release "-DWORK=$work" "${cmake_args[@]}"
    cmake --build "$work/cmake" --parallel "$jobs" --target PdfDependencies
}

# Each packager sets artifact and filename only after checking its output.
build_ui() {
    (cd "$work/ui" && "$qmake" "$work/ui/PdfReader.pro" "$@" && make -j"$jobs")
}
package_linux() {
    local package="$work/package" qtplugins plugin dest
    local app="$package/opt/PdfReader"
    [[ $(linux_deb_arch "$work/ui/PdfReader") == "$arch" ]] || fail "Built PdfReader does not match $arch"
    mkdir -p "$app/bin" "$app/lib" "$package/DEBIAN" "$package/usr/bin" "$package/usr/share/applications" "$package/usr/share/pixmaps"
    install -m755 "$work/ui/PdfReader" "$app/bin/PdfReader"
    resources "$app/bin"
    qtplugins=$(qt_dir QT_INSTALL_PLUGINS)
    [[ -f $qtplugins/platforms/libqxcb.so ]] || fail "Missing Qt xcb platform plugin"
    for plugin in "$qtplugins"/platforms/libq{xcb,offscreen}.so "$qtplugins"/imageformats/*.so "$qtplugins"/platforminputcontexts/*.so "$qtplugins"/xcbglintegrations/*.so; do
        [[ -f $plugin ]] || continue
        dest="$app/plugins/${plugin#"$qtplugins"/}"
        mkdir -p "$(dirname "$dest")"
        cp -L "$plugin" "$dest"
    done
    printf '[Paths]\nPrefix=..\nPlugins=plugins\n' > "$app/bin/qt.conf"
    local depends
    depends=$(deploy_elf "$app" "$work/lib" "$qtlib" "$sysroot" "$arch" "$triple")
    # The offscreen plugin in Qt 5.5 uses this directory instead of fontconfig.
    ln -s /usr/share/fonts/truetype/dejavu "$app/lib/fonts"
    cmake "-DDEPLOY_ROOT=$app" -P "$client/CMakeLists.txt"
    cat > "$package/usr/bin/PdfReader" <<'LAUNCHER'
#!/bin/sh
app=/opt/PdfReader
export LD_LIBRARY_PATH="$app/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
exec "$app/bin/PdfReader" "$@"
LAUNCHER
    chmod 755 "$package/usr/bin/PdfReader"
    ln -s /opt/PdfReader/bin/res/PdfReader.png "$package/usr/share/pixmaps/PdfReader.png"
    cat > "$package/usr/share/applications/PdfReader.desktop" <<'DESKTOP'
[Desktop Entry]
Type=Application
Name=PDF阅读器
Exec=PdfReader -- %f
Icon=PdfReader
Terminal=false
Categories=Office;Viewer;
MimeType=application/pdf;
DESKTOP
    cat > "$package/DEBIAN/control" <<CONTROL
Package: pdfreader
Version: $version
Architecture: $arch
Section: text
Priority: optional
Maintainer: PdfReader maintainers <pdfreader@localhost>
Depends: $depends, fonts-dejavu-core
Description: Desktop PDF reader and page editor
CONTROL
    chmod 755 "$package/DEBIAN"
    filename="PdfReader-$version-Linux-$arch.deb"
    artifact="$work/$filename"
    dpkg-deb --root-owner-group -Zxz -z6 --build "$package" "$artifact"
    dpkg-deb --info "$artifact" >/dev/null
}
package_mac() {
    local app="$work/ui/PdfReader.app"
    bash "$root/src/PdfReader/PdfReader/PdfReaderIcon.sh" icon "$out/res/PdfReader.png" "$work/PdfReader.icns"
    # Give the linker a bundle-relative identity, independent of the build tree.
    build_ui "QMAKE_MACOSX_DEPLOYMENT_TARGET=$apple_min" "QMAKE_CFLAGS+=-arch $apple_arch" "QMAKE_CXXFLAGS+=-arch $apple_arch" "QMAKE_LFLAGS+=-arch $apple_arch"
    xcrun lipo -verify_arch "$apple_arch" "$app/Contents/MacOS/PdfReader"
    mkdir -p "$app/Contents/Frameworks"
    cp "$work/lib/"*.dylib "$app/Contents/Frameworks/"
    resources "$app/Contents/MacOS"
    "$qtbin/macdeployqt" "$app" -always-overwrite -no-strip
    codesign --force --deep --sign "${PDFREADER_MAC_SIGN_IDENTITY:--}" "$app"
    codesign --verify --deep --strict "$app"
    artifact="$work/PdfReader.dmg"; filename="PdfReader-$version-$target.dmg"
    hdiutil create -srcfolder "$app" -volname PdfReader -format UDZO "$artifact"
    hdiutil verify "$artifact"
}
package_android() {
    local manifest apk member
    resources "$work/android-source/assets"
    for notice in "$ANDROID_NDK_ROOT"/NOTICE*; do
        [[ ! -f $notice ]] || cp "$notice" "$work/android-source/assets/licenses/android-$(basename "$notice")"
    done
    manifest="$(qt_dir QT_INSTALL_PREFIX)/src/android/templates/AndroidManifest.xml"
    [[ -f $manifest ]] || fail "Missing Qt Android manifest $manifest"
    local api=${ANDROID_NDK_PLATFORM#android-}
    sed -e 's/org.qtproject.example/org.xueyelingshuang.pdfreader/g; s/android:versionName="1.0"/android:versionName="1.1"/' \
        -e "s/android:minSdkVersion=\"[0-9]*\"/android:minSdkVersion=\"$api\"/" \
        -e "s/android:targetSdkVersion=\"[0-9]*\"/android:targetSdkVersion=\"$api\"/" "$manifest" > "$work/android-source/AndroidManifest.xml"
    build_ui
    make -C "$work/ui" INSTALL_ROOT="$work/android" install
    verify_elf "$work/android/libs/$abi/libPdfReader.so"
    local settings=("$work/ui/"*deployment-settings.json)
    [[ ${#settings[@]} == 1 && -s ${settings[0]} ]] || fail "Missing Qt Android deployment settings"
    "$qtbin/androiddeployqt" --input "${settings[0]}" --output "$work/android" --release --ant "$(command -v ant)"
    local apks=("$work/android/bin/"*-release-unsigned.apk)
    [[ ${#apks[@]} == 1 && -s ${apks[0]} ]] || fail "Missing unsigned release APK"
    "$zipalign" -f 4 "${apks[0]}" "$work/aligned.apk"
    local sign=(sign --ks "$PDFREADER_ANDROID_KEYSTORE")
    [[ -z ${PDFREADER_ANDROID_KEY_ALIAS:-} ]] || sign+=(--ks-key-alias "$PDFREADER_ANDROID_KEY_ALIAS")
    [[ -z ${PDFREADER_ANDROID_STOREPASS:-} ]] || sign+=(--ks-pass env:PDFREADER_ANDROID_STOREPASS)
    [[ -z ${PDFREADER_ANDROID_KEYPASS:-} ]] || sign+=(--key-pass env:PDFREADER_ANDROID_KEYPASS)
    artifact="$work/PdfReader.apk"; filename="PdfReader-$version-$target.apk"
    "$signer" "${sign[@]}" --out "$artifact" "$work/aligned.apk"
    "$signer" verify "$artifact"
    for member in "lib/$abi/libPdfReader.so" "lib/$abi/libpdfium.so" assets/licenses/pdfium/LICENSE assets/res/PdfReader.png; do
        unzip -tq "$artifact" "$member" >/dev/null
    done
}
package_ios() {
    local app
    resources "$work/assets"
    (cd "$work/ui" && "$qmake" -spec macx-xcode "$work/ui/PdfReader.pro" "QMAKE_IOS_DEPLOYMENT_TARGET=$apple_min" "QMAKE_IOS_DEVICE_ARCHS=$apple_arch" "QMAKE_IOS_SIMULATOR_ARCHS=$apple_arch")
    # Qt 5.5 emits an ordinary Copy Files phase for QMAKE_BUNDLE_DATA.
    # Ask Xcode to sign the embedded dynamic framework with the app's identity.
    local pbx="$work/ui/PdfReader.xcodeproj/project.pbxproj"
    plutil -convert xml1 "$pbx"
    python3 - "$pbx" <<'PYTHON'
import plistlib, sys
from pathlib import Path
project = Path(sys.argv[1])
data = plistlib.loads(project.read_bytes())
objects = data["objects"]
phase = next(item for item in objects.values() if item.get("isa") == "PBXCopyFilesBuildPhase"
             and item.get("dstPath") == "Frameworks")
phase.update(dstPath="", dstSubfolderSpec="10")
for key in phase["files"]:
    objects[key]["settings"] = {"ATTRIBUTES": ["CodeSignOnCopy", "RemoveHeadersOnCopy"]}
project.write_bytes(plistlib.dumps(data))
PYTHON
    local xcode=(-project "$work/ui/PdfReader.xcodeproj" -scheme PdfReader -configuration Release
        -derivedDataPath "$work/DerivedData" -sdk "$apple_sdk" "ARCHS=$apple_arch" ONLY_ACTIVE_ARCH=NO)
    if [[ $target == iOS-arm64 ]]; then
        [[ -z ${PDFREADER_IOS_TEAM:-} ]] || xcode+=("DEVELOPMENT_TEAM=$PDFREADER_IOS_TEAM")
        xcodebuild "${xcode[@]}" -archivePath "$work/PdfReader.xcarchive" archive
        app="$work/PdfReader.xcarchive/Products/Applications/PdfReader.app"
        xcodebuild -exportArchive -archivePath "$work/PdfReader.xcarchive" -exportPath "$work/export" -exportOptionsPlist "$PDFREADER_IOS_EXPORT_OPTIONS"
        local ipa=("$work/export/"*.ipa)
        [[ ${#ipa[@]} == 1 && -s ${ipa[0]} ]] || fail "Expected one release IPA"
        artifact=${ipa[0]}; filename="PdfReader-$version-$target.ipa"
    else
        xcodebuild "${xcode[@]}" "CONFIGURATION_BUILD_DIR=$work/simulator" CODE_SIGNING_ALLOWED=NO build
        app="$work/simulator/PdfReader.app"
        codesign --force --deep --sign - "$app"
        artifact="$work/PdfReader.app.zip"; filename="PdfReader-$version-$target.app.zip"
        ditto -c -k --keepParent "$app" "$artifact"
    fi
    xcrun lipo -verify_arch "$apple_arch" "$app/PdfReader"
    [[ -s $app/Frameworks/pdfium.framework/pdfium && -s $app/licenses/pdfium/LICENSE ]] || fail "Incomplete iOS bundle"
}
package_windows() {
    local msbuild=${MSBUILD:-MSBuild.exe}
    export CLOUD_REBUILD=${CLOUD_REBUILD:-$root/common/CloudRebuild/CloudRebuild1.2.exe}
    export XUEYELINGSHUANG="$(cygpath -m "$root")/"
    export QTDIR=${QTDIR:-"$(cygpath -w "${SystemDrive:-C:}/Qt/Qt5.5.1_64_2013/5.5/msvc2013_64")"}
    [[ $("$(cygpath -u "$QTDIR")/bin/qmake.exe" -query QT_VERSION) == 5.5.1 ]] || fail "Expected Qt 5.5.1"
    export MSBUILD_EXE_PATH="$(cygpath -w "$(command -v "$msbuild")")"
    bash -e "$root/src/PdfReader/version_release.sh"
    MSYS2_ARG_CONV_EXCL='*' "$msbuild" "$(cygpath -w "$root/src/PdfReader/PdfReader.sln")" /t:Rebuild /p:Configuration=Release /p:Platform=x64
    cp -R "$out/res/." "$root/lib/res/"
    bash "$root/lib/setup.sh" --package-only
    filename="PdfReader-$version-Windows-x64-Setup.exe"
    artifact="$root/lib/$filename"
}


build_target() (
    target=$1
    select_kit
    work=$(mktemp -d "${TMPDIR:-/tmp}/PdfReader-$target.XXXXXX")
    work=$(cd "$work" && pwd -P)
    pending=
    trap 'status=$?; if [[ -n $pending ]]; then rm -f -- "$pending"; fi; if [[ $status == 0 ]]; then rm -rf -- "$work"; else echo "Build files: $work" >&2; fi' EXIT
    echo "Building PdfReader $version Release for $target in $work"
    if [[ $target == windows-x64 ]]; then
        package_windows
    else
        export PDFREADER_WORK=$work
        ui="$work/ui"
        case "$target" in
            linux-*|arm*) build_linux_sdk ;;
            *)
                build_engine_kit
                build_dependencies
                mkdir -p "$ui"
                export QT_APP_SOURCE="$client"
                cmake -S "$QT_APP_SOURCE" -B "$work/kit-objects" -DQT_KIT_OBJECTS=ON \
                    -DCMAKE_BUILD_TYPE=Release "-DWORK=$work" "-DSDK=$work" "-DQt5_DIR=$qtlib/cmake/Qt5" "${cmake_args[@]}"
                cmake --build "$work/kit-objects" --config Release --parallel "$jobs"
                cmake "-DQT_DEPLOY_PROJECT=$ui/PdfReader.pro" -P "$client/CMakeLists.txt" ;;
        esac
        case "$target" in
            linux-*|arm*) package_linux ;;
            mac-*) package_mac ;;
            android*) package_android ;;
            iOS-*) package_ios ;;
        esac
    fi
    [[ -s $artifact ]] || fail "Empty installer for $target"
    pending=$(mktemp "$out/.PdfReader-setup.XXXXXX")
    cp "$artifact" "$pending"
    chmod 644 "$pending"
    mv -f "$pending" "$out/$filename"
    pending=
    echo "Installer: $out/$filename"
)

case "${1:-}" in -h|--help) usage; exit 0 ;; esac
[[ $# -gt 0 ]] || set -- "$(native_target)"
targets=()
for target in "$@"; do
    case "$target" in
        mac-intel) target=mac-intel64 ;;
        linux-amd64|linux-i386|arm32|arm64|mac-intel64|mac-apple-silicon64|android32|android64|iOS-arm64|iOS-intel-simulator64|iOS-apple-silicon-simulator64|windows-x64) ;;
        *) fail "Unknown target '$target' (see --help)" ;;
    esac
    case " ${targets[*]-} " in *" $target "*) continue ;; esac
    targets+=("$target")
    (select_kit)
done
for target in "${targets[@]}"; do build_target "$target"; done
