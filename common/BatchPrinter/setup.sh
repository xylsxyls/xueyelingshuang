#!/bin/sh
[ -n "${BASH_VERSION:-}" ] || exec bash "$0" "$@"
base=$(cd "$(dirname "$0")" && pwd -P) || exit 1
product=BatchPrinter
if [[ -f $base/../../src/$product/$product/CMakeLists.txt ]]; then
    root=$(cd "$base/../.." && pwd -P)
elif [[ -f $base/$product.vcxproj ]]; then
    root=$(cd "$base/../../.." && pwd -P)
else
    root=
fi
windows_double_click=false
case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) [[ $# != 0 ]] || windows_double_click=true ;; esac

# dpkg installs /opt as root. Create one readable device ID per installation.
install_linux_device_config() {
    cat > "$1/DEBIAN/postinst" <<'POSTINST'
#!/bin/sh
set -eu
[ "$1" = configure ] || exit 0
config=/opt/BatchPrinter/BatchPrinter.ini
[ ! -e "$config" ] || exit 0
tmp=$(mktemp "${config}.XXXXXX")
trap 'rm -f "$tmp"' EXIT
read -r uuid < /proc/sys/kernel/random/uuid
printf '[account]\ndevice={%s}\n' "$uuid" > "$tmp"
chmod 644 "$tmp"
ln -T "$tmp" "$config" || [ -f "$config" ]
POSTINST
    cat > "$1/DEBIAN/postrm" <<'POSTRM'
#!/bin/sh
set -eu
if [ "$1" = purge ]; then
    rm -f /opt/BatchPrinter/BatchPrinter.ini
    rmdir --ignore-fail-on-non-empty /opt/BatchPrinter 2>/dev/null || :
fi
POSTRM
    chmod 755 "$1/DEBIAN/postinst" "$1/DEBIAN/postrm"
}

if [[ -z $root || $windows_double_click == true || ${1:-} == --package-only || ${BATCHPRINTER_PACKAGE_ONLY:-0} == 1 ]]; then
    [[ ${1:-} != --package-only ]] || shift
    set -eu
host=$(uname -s)
version=1.1
stage=

fail() { printf 'BatchPrinter packaging failed: %s\n' "$*" >&2; exit 1; }
require_file() { [ -f "$1" ] && [ -s "$1" ] || fail "Missing or empty file: $1"; }
require_tool() { command -v "$1" >/dev/null 2>&1 || fail "Missing packaging tool: $1"; }

finish()
{
    status=$?
    trap - EXIT
    case "$stage" in
        "$base"/.batchprinter-setup.*) [ ! -L "$stage" ] && rm -rf -- "$stage" || status=1 ;;
    esac
    if [ "$status" -ne 0 ] && [ -t 0 ] && [ "${BATCHPRINTER_PACK_NO_PAUSE:-0}" != 1 ]; then
        printf 'Press Enter to close...' >&2
        read -r answer || :
    fi
    exit "$status"
}
trap finish EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

find_tools()
{
    tools_dir=${BATCHPRINTER_TOOLS_DIR:-}
    if [ -z "$tools_dir" ]; then
        for path in "$base/../tools" "$base/../../tools" "${XUEYELINGSHUANG:-}/tools"; do
            if [ -s "$path/pdfium/LICENSE" ]; then tools_dir=$path; break; fi
        done
    fi
    [ -n "$tools_dir" ] || fail 'Set BATCHPRINTER_TOOLS_DIR to the repository tools directory'
    case "$host" in MINGW*|MSYS*|CYGWIN*) tools_dir=$(cygpath -u "$tools_dir");; esac
    tools_dir=$(CDPATH= cd -- "$tools_dir" && pwd -P)
    require_file "$tools_dir/pdfium/LICENSE"
}

copy_notices()
{
    notices=$1
    for name in pdfium protobuf-3.3.0 mbedtls zstandard zlib; do
        require_file "$tools_dir/$name/LICENSE"
        mkdir -p "$notices/$name"
        cp "$tools_dir/$name/LICENSE" "$notices/$name/"
    done
    cp "$tools_dir/mbedtls/NOTICE.txt" "$notices/mbedtls/"
    require_file "$tools_dir/pdfium/licenses/LICENSE"
    cp -R "$tools_dir/pdfium/licenses" "$notices/pdfium/upstream"
    qt_notices=${BATCHPRINTER_QT_LICENSE_DIR:-}
    if [ -z "$qt_notices" ]; then
        qt_prefix=$("$qmake" -query QT_INSTALL_PREFIX)
        for path in "$qt_prefix/LICENSES" "$qt_prefix/licenses"; do
            if [ -d "$path" ]; then qt_notices=$path; break; fi
        done
        if [ -z "$qt_notices" ] && [ "$("$qmake" -query QT_VERSION)" = 5.5.1 ]; then
            qt_notices="$tools_dir/平台库/Qt5.5.1/licenses"
        fi
    fi
    [ -d "$qt_notices" ] && [ -n "$(find "$qt_notices/." -type f -print | head -n 1)" ] ||
        fail 'Set BATCHPRINTER_QT_LICENSE_DIR to the licenses for the Qt SDK being packaged'
    mkdir -p "$notices/Qt"
    cp -R "$qt_notices/." "$notices/Qt/"
}

pe_x64()
{
    require_file "$1"
    set -- "$1" $(od -An -tu1 -j60 -N4 "$1")
    [ "$#" -eq 5 ] || fail "Invalid PE file: $1"
    pos=$(($2 + 256 * $3 + 65536 * $4 + 16777216 * $5))
    [ "$(od -An -tx1 -j"$pos" -N6 "$1" | tr -d ' \r\n')" = 504500006486 ] || fail "Expected an x64 PE: $1"
}

pack_windows()
{
    require_tool cygpath
    require_file "$base/BatchPrinter.iss"
    pe_x64 "$base/BatchPrinter1.1.exe"
    # The ISS owns the payload manifest. Read its local DLL entries to check the binary architecture.
    sed -n 's/^Source: "{#ProductDir}\\\([^"]*\.dll\)";.*/\1/p' "$base/BatchPrinter.iss" > "$stage/dlls"
    require_file "$stage/dlls"
    while IFS= read -r dll; do pe_x64 "$base/$dll"; done < "$stage/dlls"
    compiler=${INNO_COMPILER:-${ISCC:-}}
    if [ -z "$compiler" ]; then
        compiler=$(command -v ISCC.exe || :)
    fi
    if [ -z "$compiler" ]; then
        for dir in "${LOCALAPPDATA:-}/Programs" "${ProgramW6432:-C:/Program Files}" "${SystemDrive:-C:}/Program Files (x86)"; do
            for release in 7 6; do
                candidate="$(cygpath -u "$dir")/Inno Setup $release/ISCC.exe"
                if [ -f "$candidate" ]; then compiler=$candidate; break 2; fi
            done
        done
    fi
    [ -n "$compiler" ] || fail 'Set INNO_COMPILER to ISCC.exe or ISIDE.exe (Inno Setup 6.3+)'
    compiler=$(cygpath -u "$compiler")
    require_tool "$compiler"
    BATCHPRINTER_TOOLS_DIR=$(cygpath -w "$tools_dir")
    BATCHPRINTER_INSTALLER_OUTPUT_DIR=$(cygpath -w "$stage")
    export BATCHPRINTER_TOOLS_DIR BATCHPRINTER_INSTALLER_OUTPUT_DIR
    script=$(cygpath -w "$base/BatchPrinter.iss")
    case "$(basename "$compiler" | tr '[:upper:]' '[:lower:]')" in
        iscc.exe) set -- "$script" ;;
        iside.exe) set -- /cc "$script" ;;
        *) fail 'INNO_COMPILER must select ISCC.exe or ISIDE.exe' ;;
    esac
    printf 'Compiling with %s\n' "$compiler"
    MSYS2_ARG_CONV_EXCL='*' "$compiler" "$@" || fail "Inno Setup failed: $compiler (see compiler output above)"
    filename="BatchPrinter-$version-Windows-x64-Setup.exe"
}

pack_linux()
{
    deploy=${LINUXDEPLOYQT:-linuxdeployqt}
    qmake=${QMAKE:-${QTDIR:+$QTDIR/bin/}qmake}
    for tool in dpkg dpkg-deb dpkg-shlibdeps ldd patchelf "$deploy" "$qmake"; do require_tool "$tool"; done
    executable="$base/BatchPrinter"
    require_file "$executable"
    [ "$(od -An -tx1 -N4 "$executable" | tr -d ' \n')" = 7f454c46 ] || fail 'Expected a Linux ELF executable'
    elf_class=$(od -An -tx1 -j4 -N2 "$executable" | tr -d ' \n')
    machine=$(od -An -tx1 -j18 -N2 "$executable" | tr -d ' \n')
    arch=$(dpkg --print-architecture)
    case "$elf_class-$machine-$arch" in
        0201-3e00-amd64|0101-0300-i386|0201-b700-arm64|0101-2800-armhf|0101-2800-armel) ;;
        *) fail "Use a matching native Debian/Ubuntu environment (ELF $elf_class/$machine, dpkg $arch)" ;;
    esac
    if [ "$arch" = armhf ] || [ "$arch" = armel ]; then
        flags=$(od -An -tu1 -j37 -N1 "$executable")
        if [ "$arch" = armhf ]; then
            [ $((flags & 4)) -ne 0 ] || fail 'Expected ARM hard-float executable'
        else
            [ $((flags & 4)) -eq 0 ] || fail 'Expected ARM soft-float executable'
        fi
    fi
    pkg="$stage/package"
    app="$pkg/opt/BatchPrinter"
    mkdir -p "$app/lib" "$pkg/usr/bin" "$pkg/usr/share/applications" "$pkg/DEBIAN"
    cp -p "$executable" "$app/BatchPrinter"
    copy_notices "$app/licenses"
    resources="$base/res"
    [ -d "$resources" ] || resources="$tools_dir/../src/DialogManager/DialogManager/src/res"
    [ -d "$resources" ] || fail 'Missing DialogManager res directory'
    cp -R "$resources" "$app/res"
    LD_LIBRARY_PATH="$base${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" ldd "$executable" > "$stage/linked"
    if grep -q 'not found' "$stage/linked"; then cat "$stage/linked" >&2; fail 'Missing Linux runtime'; fi
    awk '$2 == "=>" {print $1}' "$stage/linked" > "$stage/sonames"
    while IFS= read -r name; do
        if [ -f "$base/$name" ]; then
            cp -pL "$base/$name" "$app/lib/$name"
            patchelf --set-rpath '$ORIGIN' "$app/lib/$name"
        fi
    done < "$stage/sonames"
    patchelf --set-rpath '$ORIGIN/lib' "$app/BatchPrinter"
    LD_LIBRARY_PATH="$app/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" "$deploy" "$app/BatchPrinter" "-qmake=$(command -v "$qmake")" -no-strip -always-overwrite
    require_file "$app/plugins/platforms/libqxcb.so"
    LD_LIBRARY_PATH="$app/lib" ldd "$app/BatchPrinter" > "$stage/linked"
    if grep -q 'not found' "$stage/linked"; then cat "$stage/linked" >&2; fail 'Incomplete Linux package'; fi
    while IFS= read -r name; do
        case "$name" in
            libBatchPrinterCore.so*|libPdfEngine.so*|libpdfium.so*|libQt[56]*.so*) ;;
            *) [ -f "$base/$name" ] || continue ;;
        esac
        require_file "$app/lib/$name"
    done < "$stage/sonames"
    printf '%s\n' '#!/bin/sh' 'app=/opt/BatchPrinter' 'export LD_LIBRARY_PATH="$app/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"' 'exec "$app/BatchPrinter" "$@"' > "$pkg/usr/bin/batchprinter"
    chmod 755 "$pkg/usr/bin/batchprinter"
    printf '%s\n' '[Desktop Entry]' 'Type=Application' 'Name=BatchPrinter' 'Name[zh_CN]=批量打印' 'Exec=batchprinter' 'Icon=printer' 'Terminal=false' 'Categories=Office;Utility;' > "$pkg/usr/share/applications/BatchPrinter.desktop"
    # Resolve system package names from the target distro, including Qt plugin dependencies.
    mkdir "$stage/debian"
    printf 'Source: batchprinter\nSection: utils\nPriority: optional\nMaintainer: BatchPrinter\n\nPackage: batchprinter\nArchitecture: any\nDescription: Batch printing and local document preview\n' > "$stage/debian/control"
    set -- "-e$app/BatchPrinter"
    find "$app/lib" "$app/plugins" -type f -name '*.so*' > "$stage/objects"
    while IFS= read -r object; do set -- "$@" "-e$object"; done < "$stage/objects"
    (cd "$stage" && dpkg-shlibdeps --ignore-missing-info -O "-l$app/lib" "$@") > "$stage/substvars"
    depends=$(sed -n 's/^shlibs:Depends=//p' "$stage/substvars")
    [ -n "$depends" ] || fail 'Could not determine Debian runtime dependencies'
    printf 'Package: batchprinter\nVersion: %s\nArchitecture: %s\nSection: utils\nPriority: optional\nMaintainer: BatchPrinter\nDepends: %s, fontconfig\nDescription: Batch printing and local document preview\n' "$version" "$arch" "$depends" > "$pkg/DEBIAN/control"
    filename="BatchPrinter-$version-Linux-$arch.deb"
    install_linux_device_config "$pkg"
    dpkg-deb --build --root-owner-group "$pkg" "$stage/$filename"
    [ "$(dpkg-deb -f "$stage/$filename" Architecture)" = "$arch" ] || fail 'Invalid Debian package architecture'
}

pack_macos()
{
    deploy=${MACDEPLOYQT:-${QTDIR:+$QTDIR/bin/}macdeployqt}
    for tool in ditto hdiutil lipo file otool "$deploy"; do require_tool "$tool"; done
    qmake=${QMAKE:-"$(dirname "$(command -v "$deploy")")/qmake"}
    if [ -z "${BATCHPRINTER_QT_LICENSE_DIR:-}" ]; then require_tool "$qmake"; fi
    bundle="$base/BatchPrinter.app"
    require_file "$bundle/Contents/Info.plist"
    executable=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleExecutable' "$bundle/Contents/Info.plist")
    case "$executable" in ''|*/*|.|..) fail 'Invalid bundle executable';; esac
    slices=$(lipo -archs "$bundle/Contents/MacOS/$executable")
    case "$slices" in
        x86_64|arm64) arch=$slices ;;
        'x86_64 arm64'|'arm64 x86_64') arch=universal2 ;;
        *) fail "Unsupported Mach-O architectures: $slices" ;;
    esac
    if [ -n "${MAC_NOTARY_PROFILE:-}" ]; then
        [ -n "${MAC_CODESIGN_IDENTITY:-}" ] || fail 'MAC_NOTARY_PROFILE requires MAC_CODESIGN_IDENTITY'
        require_tool xcrun
    fi
    image="$stage/image"
    app="$image/BatchPrinter.app"
    mkdir -p "$image"
    ditto "$bundle" "$app"
    if [ ! -s "$app/Contents/Resources/licenses/mbedtls-NOTICE.txt" ]; then copy_notices "$app/Contents/Resources/licenses"; fi
    set -- "$app" -no-strip -always-overwrite
    deploy_options=$("$deploy" -help 2>&1 || :)
    case "$deploy_options" in *-libpath=*) set -- "$@" "-libpath=$base" ;; esac
    "$deploy" "$@"
    identity=${MAC_CODESIGN_IDENTITY:-}
    case "$slices" in *arm64*) identity=${identity:--} ;; esac
    if [ -n "$identity" ]; then
        require_tool codesign
        set -- --force --sign "$identity"
        if [ "$identity" != - ]; then set -- "$@" --timestamp --options runtime; fi
        # Install names and the deployed frameworks must be final before signing.
        find "$app/Contents" -depth \( -type f -o -type d -name '*.framework' \) > "$stage/signing"
        while IFS= read -r object; do
            if [ -f "$object" ]; then
                [ "$object" != "$app/Contents/MacOS/$executable" ] || continue
                case "$(file -b "$object")" in *Mach-O*) ;; *) continue ;; esac
            fi
            codesign "$@" "$object"
        done < "$stage/signing"
        codesign "$@" "$app"
        codesign --verify --deep --strict "$app"
    fi
    require_file "$app/Contents/PlugIns/platforms/libqcocoa.dylib"
    # Verify each bundled Mach-O, including Qt frameworks, plugins and private SDK dylibs.
    find "$app/Contents" -type f > "$stage/files"
    while IFS= read -r object; do
        case "$(file -b "$object")" in *Mach-O*) ;; *) continue ;; esac
        for slice in $slices; do
            lipo "$object" -verify_arch "$slice"
            otool -arch "$slice" -L "$object" > "$stage/load-commands"
            sed -n 's/^[[:space:]]*\(.*\) (compatibility version .*$/\1/p' "$stage/load-commands" > "$stage/dependencies"
            while IFS= read -r dep; do
                case "$dep" in
                    /System/Library/*|/usr/lib/*) continue ;;
                    @executable_path/*) resolved="$app/Contents/MacOS/${dep#*/}" ;;
                    @loader_path/*) resolved="$(dirname "$object")/${dep#*/}" ;;
                    @rpath/*) resolved="$app/Contents/Frameworks/${dep#*/}" ;;
                    *) fail "External dependency in $object: $dep" ;;
                esac
                require_file "$resolved"
            done < "$stage/dependencies"
        done
    done < "$stage/files"
    filename="BatchPrinter-$version-macOS-$arch.dmg"
    hdiutil create -quiet -fs HFS+ -format UDZO -volname BatchPrinter -srcfolder "$image" "$stage/$filename"
    if [ -n "${MAC_NOTARY_PROFILE:-}" ]; then
        xcrun notarytool submit "$stage/$filename" --keychain-profile "$MAC_NOTARY_PROFILE" --wait --output-format plist > "$stage/notary.plist"
        [ "$(/usr/libexec/PlistBuddy -c 'Print :status' "$stage/notary.plist")" = Accepted ] || fail 'Apple did not accept the disk image'
        xcrun stapler staple "$stage/$filename"
        xcrun stapler validate "$stage/$filename"
    fi
    hdiutil verify "$stage/$filename"
}

case "$#:${1:-}" in
    1:--help) printf '%s\n' 'Run sh setup.sh beside the built BatchPrinter client.' \
        'Windows x64: Inno Setup (INNO_COMPILER). Linux x86/ARM: linuxdeployqt, patchelf, dpkg-dev and dpkg-deb.' \
        'macOS Intel/Apple Silicon: macdeployqt + hdiutil. Outputs are written beside setup.sh.' \
        'MAC_CODESIGN_IDENTITY enables signing. MAC_NOTARY_PROFILE enables notarization and stapling.' \
        'BATCHPRINTER_TOOLS_DIR selects repository licenses. BATCHPRINTER_QT_LICENSE_DIR selects matching Qt notices.' \
        'LINUXDEPLOYQT, MACDEPLOYQT and QMAKE select the tools from the target Qt installation.'; exit 0 ;;
    0:) ;;
    *) fail 'Usage: sh setup.sh [--help]' ;;
esac
case "$host" in
    MINGW*|MSYS*|CYGWIN*)
        if [ -f "$base/BatchPrinter.vcxproj" ] && [ ! -f "$base/BatchPrinter1.1.exe" ]; then
            publish="$base/../../../common/BatchPrinter"
            require_file "$publish/BatchPrinter1.1.exe"
            base=$(CDPATH= cd -- "$publish" && pwd -P)
        fi ;;
esac
find_tools
stage=$(mktemp -d "$base/.batchprinter-setup.XXXXXX")
case "$host" in
    MINGW*|MSYS*|CYGWIN*) pack_windows ;;
    Linux) pack_linux ;;
    Darwin) pack_macos ;;
    *) fail "Unsupported desktop platform: $host" ;;
esac
require_file "$stage/$filename"
mv -f "$stage/$filename" "$base/$filename"
printf 'Installer ready: %s\n' "$base/$filename"
    exit
fi

set -euo pipefail
export LC_ALL=C
client="$root/src/$product/$product"
src="$root/src/$product"
out=$root/common/BatchPrinter
tools=${BATCHPRINTER_TOOLS_DIR:-$root/tools}
jobs=${CMAKE_BUILD_PARALLEL_LEVEL:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 2)}
version=1.1

fail() { printf 'BatchPrinter [%s]: %s\n' "${target:-setup}" "$*" >&2; exit 1; }
tool() { command -v "$1" >/dev/null || fail "Missing tool: $1"; }
file() { [[ -s $1 && -f $1 ]] || fail "Missing file: $1"; }
usage() {
    cat <<'HELP'
Usage: common/BatchPrinter/setup.sh [TARGET ...]
No arguments: package the published Windows client, or build a Release installer on Linux/macOS.
Targets: linux-amd64, linux-i386, arm32, arm64, windows-x64,
         mac-intel (alias mac-intel64), mac-apple-silicon64,
         android32, android64, iOS-arm64, iOS-intel-simulator64, iOS-apple-silicon-simulator64.
Select a Qt 5.5.1 kit with BATCHPRINTER_QMAKE or BATCHPRINTER_QMAKE_<TARGET>
(uppercase, underscores for hyphens). BATCHPRINTER_SYSROOT optionally selects a
target Debian sysroot. PDFIUM_LIBRARY and BATCHPRINTER_PDFIUM_LICENSE_DIR select
an external matching PDFium SDK. Use PROTOC for a host protobuf 3.3.0 compiler.
Android release signing: BATCHPRINTER_ANDROID_KEYSTORE, optionally BATCHPRINTER_ANDROID_KEY_ALIAS.
iOS device signing: BATCHPRINTER_IOS_EXPORT_OPTIONS, optionally BATCHPRINTER_IOS_TEAM.
HELP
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
            arm64) CLOUD_REBUILD=$root/common/CloudRebuild/CloudRebuild1.2_arm64 ;;
            linux-i386) CLOUD_REBUILD=$root/common/CloudRebuild/CloudRebuild1.2 ;;
            arm32|linux-amd64)
                local host_bit=64
                [[ $(native_target) != arm32 ]] || host_bit=arm32
                cmake -S "$root/src/CloudRebuild/CloudRebuild" -B "$work/host-build" \
                    "-DBIT=$host_bit" -DDEBUGRELEASE=release -DCMAKE_TOOLCHAIN_FILE= \
                    "-DCMAKE_C_COMPILER=${CC_FOR_BUILD:-cc}" "-DCMAKE_CXX_COMPILER=${CXX_FOR_BUILD:-c++}" \
                    -DCMAKE_C_FLAGS= -DCMAKE_CXX_FLAGS= -DCMAKE_EXE_LINKER_FLAGS= \
                    "-DCMAKE_RUNTIME_OUTPUT_DIRECTORY=$work/host-bin"
                cmake --build "$work/host-build" --config Release --target CloudRebuild
                CLOUD_REBUILD=$work/host-bin/CloudRebuild1.2 ;;
            *) fail 'Building a Debian package requires a Linux build host' ;;
        esac
    fi
    export CLOUD_REBUILD
    [[ -x $CLOUD_REBUILD ]] || fail "Missing host build driver: $CLOUD_REBUILD"
    if [[ -z ${CMAKE_TOOLCHAIN_FILE:-} ]]; then
        export CMAKE_TOOLCHAIN_FILE="$work/toolchain.cmake"
        printf 'set(CMAKE_SYSTEM_NAME Linux)\nset(CMAKE_SYSTEM_PROCESSOR %s)\n' "$processor" > "$CMAKE_TOOLCHAIN_FILE"
        if [[ $target != "$(native_target)" && ( $target == arm* || $(native_target) == arm* ) ]]; then
            local compiler_triplet=$triplet
            [[ $target != linux-i386 ]] || compiler_triplet=i686-linux-gnu
            printf 'set(CMAKE_C_COMPILER %s-gcc)\nset(CMAKE_CXX_COMPILER %s-g++)\n' "$compiler_triplet" "$compiler_triplet" >> "$CMAKE_TOOLCHAIN_FILE"
        elif [[ $target == linux-* ]]; then
            printf 'set(CMAKE_C_FLAGS_INIT -m%s)\nset(CMAKE_CXX_FLAGS_INIT -m%s)\n' "$bit" "$bit" >> "$CMAKE_TOOLCHAIN_FILE"
        fi
    fi
    local sysroot_args=()
    if [[ $sysroot != / ]]; then
        export CMAKE_SYSROOT="$sysroot"
        sysroot_args+=("-DCMAKE_SYSROOT=$sysroot")
    fi
    kit=$(qt_dir QT_INSTALL_PREFIX)
    export QT5GCC64="$kit" QT5GCC32="$kit" QT5GCCARM32="$kit" QT5GCCARM64="$kit"
    export QT5_TARGET_CMAKE_DIR="$qtlib/cmake" CMAKE_PREFIX_PATH="$kit${CMAKE_PREFIX_PATH:+:$CMAKE_PREFIX_PATH}"
    if [[ -n ${dev_prefix:-} ]]; then
        export CMAKE_PREFIX_PATH="$dev_prefix:$CMAKE_PREFIX_PATH"
        export CMAKE_LIBRARY_PATH="$dev_prefix/lib/$triplet${CMAKE_LIBRARY_PATH:+:$CMAKE_LIBRARY_PATH}"
    fi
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
"""Deploy BatchPrinter's ELF dependency closure using only the target Debian root."""
from pathlib import Path
import os
import re
import shutil
import subprocess
import sys


def rooted(root, path):
    # Resolve absolute symlinks against the target, including merged-/usr roots.
    current = root
    parts = list(path.relative_to(root).parts)
    links = 0
    while parts:
        part = parts.pop(0)
        if part == "..":
            if current != root:
                current = current.parent
            continue
        current /= part
        if current.is_symlink():
            links += 1
            if links > 40:
                raise ValueError(f"Too many symlinks in {path}")
            link = Path(os.readlink(current))
            current = root if link.is_absolute() else current.parent
            parts[:0] = [p for p in link.parts if p != "/"]
    return current


def deploy(app, qt, private, root, arch, triplet):
    machine, bits = {"amd64": (62, 2), "i386": (3, 1), "armhf": (40, 1), "arm64": (183, 2)}[arch]
    db = root / "var/lib/dpkg"
    if not (db / "status").is_file():
        raise ValueError(f"Missing target package database in {db}")
    query = ["dpkg-query", f"--admindir={db}"]
    system = [root / d / triplet for d in ("usr/lib", "lib")] + [root / "usr/lib", root / "lib"]
    system_dirs = {rooted(root, path) for path in system}
    # These load drivers, system services, font configuration or image-loader modules.
    platform = re.compile(r"(ld-linux[^/]*|lib(c|m|dl|rt|pthread|resolv|util|anl|nss_\w+|"
                          r"GL\w*|EGL\w*|fontconfig|gdk_pixbuf-2\.0|cups|X11))\.so(\..*)?$")
    dependencies = set()
    seen = set()
    queue = [app / "BatchPrinter", *(app / "plugins").rglob("*.so")]

    def check(path):
        with path.open("rb") as stream:
            header = stream.read(52)
        if (header[:6] != b"\x7fELF" + bytes([bits, 1])
                or int.from_bytes(header[18:20], "little") != machine
                or (arch == "armhf" and not int.from_bytes(header[36:40], "little") & 0x400)):
            raise ValueError(f"Expected {arch} ELF in {path}")

    def owner(path):
        key = "/" + str(path.relative_to(root))
        variants = [key]
        if key.startswith("/usr/lib/"):
            variants.append(key[4:])
        elif key.startswith("/lib/"):
            variants.append("/usr" + key)
        for variant in variants:
            result = subprocess.run([*query, "-S", variant], capture_output=True, text=True)
            if result.returncode == 0:
                return result.stdout.splitlines()[0].rsplit(": ", 1)[0]
        raise ValueError(f"No Debian owner for {path}")

    def copy_license(package):
        name = package.split(":")[0]
        dest = app / "licenses/system" / name
        if dest.is_dir():
            return
        dest.mkdir(parents=True)
        source = rooted(root, root / "usr/share/doc" / name / "copyright")
        shutil.copyfile(source, dest / "copyright")
        for ref in re.findall(r"/usr/share/common-licenses/([A-Za-z0-9.+-]+)", source.read_text(errors="replace")):
            license_file = rooted(root, root / "usr/share/common-licenses" / ref.rstrip("."))
            if license_file.is_file():
                common = dest.parent / "common-licenses"
                common.mkdir(exist_ok=True)
                shutil.copyfile(license_file, common / license_file.name)

    while queue:
        binary = queue.pop()
        check(binary)
        dynamic = subprocess.check_output(["readelf", "-dW", binary], text=True)
        for soname in re.findall(r"\(NEEDED\).*?\[([^\]]+)\]", dynamic):
            if soname in seen:
                continue
            seen.add(soname)
            if Path(soname).name != soname or soname in (".", ".."):
                raise ValueError(f"Invalid dependency {soname} in {binary}")
            source = None
            if not platform.fullmatch(soname):
                for directory in (private, qt):
                    candidate = directory / soname
                    if root in candidate.parents:
                        if rooted(root, directory) in system_dirs:
                            continue
                        candidate = rooted(root, candidate)
                    if candidate.is_file():
                        source = candidate
                        break
            if source is None:
                source = next((p for p in (rooted(root, d / soname) for d in system) if p.is_file()), None)
                if source is None:
                    raise ValueError(f"{binary.name} needs {soname}, missing from {root}")
                check(source)
                package = owner(source)
                if platform.fullmatch(soname):
                    version = subprocess.check_output([*query, "-W", "-f=${Version}", package], text=True)
                    dependencies.add(f"{package.split(':')[0]} (>= {version})")
                    continue
                copy_license(package)
            dest = app / "lib" / soname
            shutil.copyfile(source, dest)
            queue.append(dest)
    print(", ".join(sorted(dependencies)))


if __name__ == "__main__":
    try:
        deploy(*(Path(arg).resolve() for arg in sys.argv[1:5]), *sys.argv[5:])
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        sys.exit(f"BatchPrinter deployment failed: {exc}")
DEPLOY_ELF
}
native_target() {
    case "$(uname -s):$(uname -m)" in
        Linux:x86_64|Linux:amd64) if [[ $(getconf LONG_BIT) == 64 ]]; then echo linux-amd64; else echo linux-i386; fi ;;
        Linux:i?86) echo linux-i386 ;;
        Linux:aarch64|Linux:arm64) if [[ $(getconf LONG_BIT) == 64 ]]; then echo arm64; else echo arm32; fi ;;
        Linux:armv*|Linux:arm) echo arm32 ;;
        Darwin:x86_64) echo mac-intel64 ;;
        Darwin:arm64) echo mac-apple-silicon64 ;;
        MINGW*:*|MSYS*:*|CYGWIN*:*) echo windows-x64 ;;
        *) fail "Unrecognized host: $(uname -sm)" ;;
    esac
}

# Per-target overrides allow a single invocation to select several independent SDKs.
setting() {
    local key=$1 suffix
    suffix=$(printf '%s' "$target" | tr 'a-z-' 'A-Z_')
    local specific=${key}_$suffix
    printf '%s' "${!specific:-${!key:-}}"
}
qt_dir() {
    local path
    path=$("$qmake" -query "$1/get") && [[ -d $path ]] || path=$("$qmake" -query "$1")
    [[ -d $path ]] || fail "Missing $1 in $qmake"
    (cd "$path" && pwd -P)
}
verify_elf() {
    file "$1"
    local ident cpu
    ident=$(od -An -tx1 -N6 "$1" | tr -d ' \n')
    cpu=$(od -An -tx1 -j18 -N2 "$1" | tr -d ' \n')
    [[ $ident == "7f454c46${bits}01" && $cpu == "$machine" ]] || fail "Wrong ELF architecture for $target: $1"
}

select_kit() {
    local qt_hint= spec core qtroot
    case "$target" in
        linux-amd64) arch=amd64; triplet=x86_64-linux-gnu; machine=3e00; bits=02; qt_hint=${QT5GCC64:-$HOME/Qt5.5.1_64/5.5/gcc_64} ;;
        linux-i386) arch=i386; triplet=i386-linux-gnu; machine=0300; bits=01; qt_hint=${QT5GCC32:-$HOME/Qt5.5.1_32/5.5/gcc} ;;
        arm32) arch=armhf; triplet=arm-linux-gnueabihf; machine=2800; bits=01; qt_hint=${QT5GCCARM32:-$root/lib/lumaplayer-toolchains/armhf/qt5.5.1} ;;
        arm64) arch=arm64; triplet=aarch64-linux-gnu; machine=b700; bits=02; qt_hint=${QT5GCCARM64:-$root/lib/lumaplayer-toolchains/arm64/qt5.5.1} ;;
        android*)
            export ANDROID_SDK_ROOT=${ANDROID_SDK_ROOT:-${ANDROID_HOME:-}} ANDROID_NDK_ROOT=${ANDROID_NDK_ROOT:-${ANDROID_NDK_HOME:-}}
            [[ -d $ANDROID_NDK_ROOT/toolchains && -d $ANDROID_SDK_ROOT/build-tools ]] || fail 'Missing Android NDK or SDK (ANDROID_NDK_ROOT, ANDROID_SDK_ROOT)'
            if [[ $target == android32 ]]; then abi=armeabi-v7a; machine=2800; bits=01
            else abi=arm64-v8a; machine=b700; bits=02; fi
            export ANDROID_TARGET_ARCH=$abi
            if [[ $abi == arm64-v8a ]]; then
                export ANDROID_NDK_TOOLCHAIN_PREFIX=${ANDROID_NDK_TOOLCHAIN_PREFIX:-aarch64-linux-android}
            fi
            tool java; tool ant; tool unzip
            ;;
        mac-*|iOS-*)
            tool xcrun
            case "$target" in mac-*) apple_sdk=macosx;; iOS-arm64) apple_sdk=iphoneos;; *) apple_sdk=iphonesimulator;; esac
            case "$target" in *intel*) apple_arch=x86_64;; *) apple_arch=arm64;; esac
            xcrun --sdk "$apple_sdk" --find clang++ >/dev/null || fail "Missing $apple_sdk compiler"
            xcrun --sdk "$apple_sdk" --show-sdk-path >/dev/null || fail "Missing $apple_sdk SDK"
            [[ $target != iOS-* ]] || tool xcodebuild
            ;;
    esac
    qmake=$(setting BATCHPRINTER_QMAKE)
    if [[ -z $qmake ]]; then
        if [[ -n ${QMAKE:-} ]]; then qmake=$QMAKE
        elif [[ -x $qt_hint/bin/qmake && -n $qt_hint ]]; then qmake=$qt_hint/bin/qmake
        else qmake=qmake; fi
    fi
    tool "$qmake"
    qmake=$(command -v "$qmake")
    qmake=$(cd "$(dirname "$qmake")" && pwd -P)/$(basename "$qmake")
    [[ $("$qmake" -query QT_VERSION) == 5.5.1 ]] || fail "Expected Qt 5.5.1: $qmake"
    spec=$("$qmake" -query QMAKE_XSPEC)
    qtlib=$(qt_dir QT_INSTALL_LIBS)
    qtbin=$(qt_dir QT_HOST_BINS)
    case "$target:$spec" in
        android*:android*)
            verify_elf "$qtlib/libQt5Core.so"
            deploy=${ANDROIDDEPLOYQT:-$qtbin/androiddeployqt}; tool "$deploy"
            signer=${APKSIGNER:-$(command -v apksigner || true)}
            if [[ -z $signer ]]; then
                for signer in "$ANDROID_SDK_ROOT"/build-tools/*/apksigner; do [[ ! -x $signer ]] || break; done
            fi
            tool "$signer"; align=${ZIPALIGN:-$(dirname "$signer")/zipalign}; tool "$align"
            file "${BATCHPRINTER_ANDROID_KEYSTORE:?Set BATCHPRINTER_ANDROID_KEYSTORE to the release keystore}"
            ;;
        mac-*:macx-ios*) fail "Expected macOS Qt, found $spec" ;;
        mac-*:macx-*|iOS-*:macx-ios*)
            for core in "$qtlib/QtCore.framework/QtCore" "$qtlib/libQt5Core.dylib" "$qtlib/libQt5Core.a"; do [[ ! -f $core ]] || break; done
            xcrun lipo "$core" -verify_arch "$apple_arch" || fail "QtCore lacks $apple_arch"
            if [[ $apple_sdk == macosx ]]; then tool "${MACDEPLOYQT:-$qtbin/macdeployqt}"; tool hdiutil
            elif [[ $apple_sdk == iphoneos ]]; then file "${BATCHPRINTER_IOS_EXPORT_OPTIONS:?Set BATCHPRINTER_IOS_EXPORT_OPTIONS to the export plist}"; fi
            ;;
        arm*:linux*|arm*:devices/*|linux-*:linux*)
            for name in dpkg-deb dpkg-query readelf python3 pkg-config cmake; do tool "$name"; done
            verify_elf "$qtlib/libQt5Core.so.5"
            sysroot=$(setting BATCHPRINTER_SYSROOT)
            if [[ -z $sysroot ]]; then
                sysroot=$("$qmake" -query QT_SYSROOT)
                if [[ -f $root/build/BatchPrinter-sdk/$target/root/var/lib/dpkg/status ]]; then sysroot=$root/build/BatchPrinter-sdk/$target/root; fi
            fi
            sysroot=${sysroot:-/}
            file "$sysroot/var/lib/dpkg/status"
            if [[ $sysroot != / || $target != "$(native_target)" ]]; then
                export PKG_CONFIG_SYSROOT_DIR=$sysroot PKG_CONFIG_LIBDIR="$sysroot/usr/lib/$triplet/pkgconfig:$sysroot/usr/share/pkgconfig" PKG_CONFIG_PATH=
            fi
            dev_prefix=$(setting BATCHPRINTER_DEV_PREFIX)
            if [[ -z $dev_prefix && -d $root/build/BatchPrinter-sdk/$target/usr/include ]]; then dev_prefix=$root/build/BatchPrinter-sdk/$target/usr; fi
            if [[ -n $dev_prefix ]]; then
                export PKG_CONFIG_PATH="$dev_prefix/lib/$triplet/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
                export LIBRARY_PATH="$dev_prefix/lib/$triplet${LIBRARY_PATH:+:$LIBRARY_PATH}"
            fi
            pkg-config --print-errors --exists pangocairo cairo-pdf gdk-pixbuf-2.0 gio-2.0 || fail "Missing $target printing/graphics development files"
            file "${dev_prefix:-$sysroot/usr}/include/cups/cups.h"
            ;;
        *) fail "Qt kit $qmake ($spec) cannot build $target. Set BATCHPRINTER_QMAKE for this target." ;;
    esac
    tool make
}

cross_cmake_args() {
    cmake_args=(-DCMAKE_BUILD_TYPE=Release -DCMAKE_POSITION_INDEPENDENT_CODE=ON)
    case "$target" in
        android*)
            local ndk_file=$ANDROID_NDK_ROOT/build/cmake/android.toolchain.cmake
            local api=${ANDROID_PLATFORM:-${ANDROID_NDK_PLATFORM:-}} stl=${ANDROID_STL:-}
            if [[ -z $stl && -d $ANDROID_NDK_ROOT/sources/cxx-stl/gnu-libstdc++ ]]; then stl=gnustl_shared; fi
            if [[ -f $ndk_file ]]; then
                cmake_args+=("-DCMAKE_TOOLCHAIN_FILE=$ndk_file" "-DANDROID_ABI=$abi" "-DANDROID_STL=${stl:-c++_shared}")
                [[ -z $api ]] || cmake_args+=("-DANDROID_PLATFORM=$api")
            else
                cmake_args+=(-DCMAKE_SYSTEM_NAME=Android "-DCMAKE_ANDROID_NDK=$ANDROID_NDK_ROOT"
                    "-DCMAKE_ANDROID_ARCH_ABI=$abi" "-DCMAKE_ANDROID_STL_TYPE=${stl:-c++_shared}")
                [[ -z $api ]] || cmake_args+=("-DCMAKE_SYSTEM_VERSION=${api#android-}")
            fi ;;
        mac-*|iOS-*)
            local system=Darwin
            [[ $target != iOS-* ]] || system=iOS
            cmake_args+=("-DCMAKE_SYSTEM_NAME=$system" "-DCMAKE_OSX_ARCHITECTURES=$apple_arch" "-DCMAKE_OSX_SYSROOT=$(xcrun --sdk "$apple_sdk" --show-sdk-path)") ;;
        linux-i386) cmake_args+=(-DCMAKE_C_FLAGS=-m32 -DCMAKE_CXX_FLAGS=-m32) ;;
        arm*) cmake_args+=(-DCMAKE_SYSTEM_NAME=Linux "-DCMAKE_SYSTEM_PROCESSOR=$arch" "-DCMAKE_C_COMPILER=$triplet-gcc" "-DCMAKE_CXX_COMPILER=$triplet-g++" "-DCMAKE_SYSROOT=$sysroot") ;;
    esac
    [[ -z ${CMAKE_TOOLCHAIN_FILE:-} ]] || cmake_args+=("-DCMAKE_TOOLCHAIN_FILE=$CMAKE_TOOLCHAIN_FILE")
}

prepare_vendors() {
    local platform width vendor archive supplied
    supplied=$(setting BATCHPRINTER_VENDOR_LIBDIR)
    for vendor in protobuf:protobuf-3.3.0 mbedtls:mbedtls zstandard:zstandard; do
        ln -s "$tools/${vendor#*:}/include" "$work/include/${vendor%:*}"
    done
    if [[ -n $supplied ]]; then
        supplied=$(cd "$supplied" && pwd -P)
        for name in protobuf-lite zstd mbedtls; do file "$supplied/lib$name.a"; done
        for name in protobuf-lite zstd mbedtls mbedx509 mbedcrypto everest p256m; do
            [[ ! -f $supplied/lib$name.a ]] || ln -s "$supplied/lib$name.a" "$work/lib/"
        done
        return
    fi
    case "$target" in linux-*) platform=linux;; arm*) platform=arm;; *) platform=;; esac
    if [[ -n $platform ]]; then
        if [[ $bits == 02 ]]; then width=x64; else width=x86; fi
        local archives=("$tools/protobuf-3.3.0/lib/$platform/static/$width/libprotobuf-lite.a"
                        "$tools/mbedtls/lib/$platform/static/$width/libmbedtls.a"
                        "$tools/zstandard/lib/$platform/static/$width/release/libzstd.a")
        if [[ -s ${archives[0]} && -s ${archives[1]} && -s ${archives[2]} ]]; then
            ln -s "${archives[@]}" "$work/lib/"
            return
        fi
    fi
    # Build missing target archives with the same ABI as the application.
    tool cmake
    local args=("${cmake_args[@]}")
    local source_path build_target
    for vendor in protobuf-3.3.0 zstandard mbedtls; do
        mkdir "$work/$vendor"
        tar -xf "$tools/$vendor/"*.tar.xz -C "$work/$vendor" --strip-components=1
    done
    cmake "-DVENDOR_SOURCE=$work" -P "$client/CMakeLists.txt"
    # The baseline SDK must work on CPUs without the optional AES instructions.
    sed '/^#define MBEDTLS_AESNI_C$/d; /^#define MBEDTLS_AESCE_C$/d' \
        "$tools/mbedtls/include/mbedtls_sdk_config.h" > "$work/include/mbedtls_sdk_config.h"
    for vendor in protobuf-3.3.0 zstandard mbedtls; do
        local options=()
        case "$vendor" in
            protobuf-3.3.0)
                cp "$tools/$vendor/include/google/protobuf/repeated_field.h" "$work/$vendor/src/google/protobuf/"
                source_path=cmake; build_target=libprotobuf-lite; options=(-Dprotobuf_BUILD_TESTS=OFF -DCMAKE_CXX_STANDARD=11) ;;
            zstandard) source_path=build/cmake; build_target=libzstd_static; options=(-DZSTD_BUILD_PROGRAMS=OFF -DZSTD_BUILD_SHARED=OFF) ;;
            mbedtls) source_path=.; build_target=mbedtls; options=(-DENABLE_PROGRAMS=OFF -DENABLE_TESTING=OFF "-DMBEDTLS_CONFIG_FILE=$work/include/mbedtls_sdk_config.h") ;;
        esac
        cmake -S "$work/$vendor/$source_path" -B "$work/$vendor-build" "${args[@]}" "${options[@]}"
        cmake --build "$work/$vendor-build" --config Release --parallel "$jobs" --target "$build_target"
        while IFS= read -r archive; do
            case "${archive##*/}" in libprotobuf-lite.a|libzstd.a|libmbedtls.a|libmbedx509.a|libmbedcrypto.a|libeverest.a|libp256m.a) cp "$archive" "$work/lib/";; esac
        done < <(find "$work/$vendor-build" -type f -name '*.a')
    done
}

prepare_sources() {
    mkdir -p "$work/include" "$work/lib" "$work/app" "$work/assets/licenses"
    local projects="BatchPrinterCore Account CDump CEncodeDecode CStringManager CSystem CTaskThreadManager Compress CorrespondParam DialogManager EO_XmlSax2Parser IntDateTime LockFreeHashMap LockFreeMap LockFreeQueue LogManager ManagerBase NetChannel NetInterface ProcessWork ProtoMessageManager QssString QtControls Semaphore SharedMemory Variant"
    case "$target" in android*|iOS-*) projects+=" NetPeer NetWork";; *) projects+=" NetSender";; esac
    local p proto=$work/include/ProtoMessageManager
    for p in $projects; do
        if [[ $p == ProtoMessageManager ]]; then
            cp -R "$root/src/$p/$p/src" "$work/include/$p"
        else
            ln -s "$root/src/$p/$p/src" "$work/include/$p"
        fi
    done
    if [[ $projects == *" NetWork" ]]; then
        mkdir "$work/include/NetSender"
        cp "$work/include/NetWork/NetSenderAPI.h" "$work/include/NetSender/"
    fi
    local protoc=${PROTOC:-}
    if [[ -z $protoc ]]; then
        local path
        path=$(bash "$tools/thirdparty.sh" --host-tool protobuf-3.3.0 protoc 2>/dev/null) || path=
        if [[ -n $path && -x $tools/protobuf-3.3.0/$path ]]; then protoc=$tools/protobuf-3.3.0/$path; else protoc=protoc; fi
    fi
    tool "$protoc"
    [[ $("$protoc" --version) == 'libprotoc 3.3.0' ]] || fail "Expected host protoc 3.3.0"
    "$protoc" -I"$proto" --cpp_out="$proto" "$proto/ProtoMessage.proto"
    cross_cmake_args
    build_engine_kit
    export QT_APP_SOURCE="$client"
    cmake "-DQT_DEPLOY_PROJECT=$work/app/BatchPrinter.pro" -P "$client/CMakeLists.txt"
    prepare_vendors
    cmake -S "$QT_APP_SOURCE" -B "$work/kit-objects" -DQT_KIT_OBJECTS=ON \
        -DCMAKE_BUILD_TYPE=Release "-DWORK=$work" "-DSDK=$work" "-DQt5_DIR=$qtlib/cmake/Qt5" "${cmake_args[@]}"
    cmake --build "$work/kit-objects" --config Release --parallel "$jobs"
    export BATCHPRINTER_WORK="$work"
}

prepare_licenses() {
    local p qt_licenses pdf_licenses
    mkdir -p "$work/assets/licenses"
    pdf_licenses=${BATCHPRINTER_PDFIUM_LICENSE_DIR:-$tools/pdfium/licenses/binaries}
    cp -R "$pdf_licenses" "$work/assets/licenses/pdfium"
    cp "$tools/pdfium/LICENSE" "$work/assets/licenses/PDFium-LICENSE"
    qt_licenses=${BATCHPRINTER_QT_LICENSE_DIR:-$tools/平台库/Qt5.5.1/licenses}
    cp -R "$qt_licenses" "$work/assets/licenses/Qt"
    for p in protobuf-3.3.0 mbedtls zstandard zlib; do
        cp "$tools/$p/LICENSE" "$work/assets/licenses/$p-LICENSE"
    done
    cp "$tools/mbedtls/NOTICE.txt" "$work/assets/licenses/mbedtls-NOTICE.txt"
    cp -R "$root/src/DialogManager/DialogManager/src/res" "$work/assets/"
}
publish() {
    file "$1"
    pending=$(mktemp "$out/.BatchPrinter-output.XXXXXX")
    cp "$1" "$pending"
    chmod 644 "$pending"
    mv -f "$pending" "$out/$2"
    pending=
    printf 'Installer ready: %s\n' "$out/$2"
}

linux_release() {
    local pkg=$work/package app=$work/package/opt/BatchPrinter
    local plugins depends group plugin
    mkdir -p "$app/lib" "$pkg/DEBIAN" "$pkg/usr/bin" "$pkg/usr/share/applications"
    cp "$work/app/BatchPrinter" "$app/"
    cp -R "$work/assets/." "$app/"
    plugins=$(qt_dir QT_INSTALL_PLUGINS)
    file "$plugins/platforms/libqxcb.so"
    mkdir "$app/plugins"
    for group in platforms xcbglintegrations imageformats platforminputcontexts iconengines; do
        for plugin in "$plugins/$group/"*.so; do
            [[ -f $plugin ]] || continue
            case "$group:${plugin##*/}" in platforms:libqxcb.so|platforms:libqoffscreen.so) ;; platforms:*) continue;; esac
            mkdir -p "$app/plugins/$group"
            cp -L "$plugin" "$app/plugins/$group/"
        done
    done
    printf '[Paths]\nPrefix=.\nPlugins=plugins\n' > "$app/qt.conf"
    depends=$(deploy_elf "$app" "$qtlib" "$work/lib" "$sysroot" "$arch" "$triplet")
    # Qt's prebuilt objects may contain absolute paths into the build SDK.
    cmake "-DDEPLOY_ROOT=$app" -P "$client/CMakeLists.txt"
    # The Qt 5.5 offscreen platform reads font files from a single directory.
    ln -s /usr/share/fonts/truetype/dejavu "$app/lib/fonts"
    cat > "$pkg/usr/bin/batchprinter" <<'LAUNCH'
#!/bin/sh
app=/opt/BatchPrinter
export LD_LIBRARY_PATH="$app/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
cd "$app" || exit 1
exec "$app/BatchPrinter" "$@"
LAUNCH
    chmod 755 "$pkg/usr/bin/batchprinter"
    printf '%s\n' '[Desktop Entry]' 'Type=Application' 'Name=BatchPrinter' 'Name[zh_CN]=批量打印' 'Exec=batchprinter' 'Icon=printer' 'Terminal=false' 'Categories=Office;Utility;' > "$pkg/usr/share/applications/BatchPrinter.desktop"
    printf 'Package: batchprinter\nVersion: %s\nArchitecture: %s\nSection: utils\nPriority: optional\nMaintainer: BatchPrinter\nDepends: %s, fonts-dejavu-core\nDescription: Batch printing and local document preview\n' "$version" "$arch" "$depends" > "$pkg/DEBIAN/control"
    install_linux_device_config "$pkg"
    dpkg-deb --root-owner-group --build "$pkg" "$work/installer.deb"
    [[ $(dpkg-deb -f "$work/installer.deb" Architecture) == "$arch" ]] || fail 'Debian architecture mismatch'
    publish "$work/installer.deb" "BatchPrinter-$version-Linux-$arch.deb"
}

android_release() {
    local manifest settings unsigned
    mkdir -p "$work/android-source/assets"
    cp -R "$work/assets/." "$work/android-source/assets/"
    for notice in "$ANDROID_NDK_ROOT"/NOTICE* "$ANDROID_NDK_ROOT"/toolchains/llvm/prebuilt/*/NOTICE*; do
        [[ ! -f $notice ]] || cp "$notice" "$work/android-source/assets/licenses/android-$(basename "$(dirname "$notice")")-${notice##*/}"
    done
    manifest=$(qt_dir QT_INSTALL_PREFIX)/src/android/templates/AndroidManifest.xml
    file "$manifest"
    sed -e 's/package="org.qtproject.example"/package="org.batchprinter.client"/' \
        -e 's/android:versionName="1.0"/android:versionName="1.1"/' "$manifest" > "$work/android-source/AndroidManifest.xml"
    (cd "$work/app" && "$qmake" "$work/app/BatchPrinter.pro" && make -j"$jobs" && make INSTALL_ROOT="$work/android" install)
    verify_elf "$work/android/libs/$abi/libBatchPrinter.so"
    local inputs=("$work/app/"*deployment-settings.json)
    [[ ${#inputs[@]} == 1 ]] || fail 'Expected one androiddeployqt input'
    settings=${inputs[0]}; file "$settings"
    "$deploy" --input "$settings" --output "$work/android" --ant "$(command -v ant)" --release
    unsigned=$work/android/bin/QtApp-release-unsigned.apk
    file "$unsigned"
    "$align" -f -p 4 "$unsigned" "$work/aligned.apk"
    local sign=(sign --ks "$BATCHPRINTER_ANDROID_KEYSTORE")
    [[ -z ${BATCHPRINTER_ANDROID_KEY_ALIAS:-} ]] || sign+=(--ks-key-alias "$BATCHPRINTER_ANDROID_KEY_ALIAS")
    [[ -z ${BATCHPRINTER_ANDROID_STOREPASS:-} ]] || sign+=(--ks-pass env:BATCHPRINTER_ANDROID_STOREPASS)
    [[ -z ${BATCHPRINTER_ANDROID_KEYPASS:-} ]] || sign+=(--key-pass env:BATCHPRINTER_ANDROID_KEYPASS)
    "$signer" "${sign[@]}" --out "$work/installer.apk" "$work/aligned.apk"
    "$signer" verify "$work/installer.apk"
    unzip -tq "$work/installer.apk" "lib/$abi/libBatchPrinter.so" "lib/$abi/libpdfium.so" assets/licenses/mbedtls-NOTICE.txt >/dev/null
    publish "$work/installer.apk" "BatchPrinter-$version-$target.apk"
}

apple_release() {
    if [[ $apple_sdk == macosx ]]; then
        (cd "$work/app" && "$qmake" "$work/app/BatchPrinter.pro" "QMAKE_MACOSX_DEPLOYMENT_TARGET=$apple_min" "QMAKE_CFLAGS+=-arch $apple_arch" "QMAKE_CXXFLAGS+=-arch $apple_arch" "QMAKE_LFLAGS+=-arch $apple_arch" && make -j"$jobs")
        local bundle=$work/app/BatchPrinter.app
        xcrun lipo "$bundle/Contents/MacOS/BatchPrinter" -verify_arch "$apple_arch"
        mkdir -p "$bundle/Contents/Resources" "$bundle/Contents/Frameworks"
        cp -R "$work/assets/." "$bundle/Contents/Resources/"
        cp "$work/lib/"*.dylib "$bundle/Contents/Frameworks/"
        cp "$client/setup.sh" "$work/app/"
        BATCHPRINTER_PACKAGE_ONLY=1 QMAKE="$qmake" MACDEPLOYQT="${MACDEPLOYQT:-$qtbin/macdeployqt}" BATCHPRINTER_TOOLS_DIR="$tools" sh "$work/app/setup.sh"
        publish "$work/app/BatchPrinter-$version-macOS-$apple_arch.dmg" "BatchPrinter-$version-macOS-$apple_arch.dmg"
    else
        (cd "$work/app" && "$qmake" -spec macx-xcode "$work/app/BatchPrinter.pro" "QMAKE_IOS_DEPLOYMENT_TARGET=$apple_min" "QMAKE_IOS_DEVICE_ARCHS=$apple_arch" "QMAKE_IOS_SIMULATOR_ARCHS=$apple_arch")
        # Qt 5.5 emits an ordinary Copy Files phase for QMAKE_BUNDLE_DATA.
        # Ask Xcode to sign the embedded dynamic framework with the app's identity.
        local pbx="$work/app/BatchPrinter.xcodeproj/project.pbxproj"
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
        local options=(-project "$work/app/BatchPrinter.xcodeproj" -scheme BatchPrinter -configuration Release -sdk "$apple_sdk" -derivedDataPath "$work/DerivedData" "ARCHS=$apple_arch" ONLY_ACTIVE_ARCH=YES)
        if [[ $apple_sdk == iphoneos ]]; then
            [[ -z ${BATCHPRINTER_IOS_TEAM:-} ]] || options+=("DEVELOPMENT_TEAM=$BATCHPRINTER_IOS_TEAM")
            xcodebuild "${options[@]}" -archivePath "$work/device.xcarchive" archive
            xcrun lipo "$work/device.xcarchive/Products/Applications/BatchPrinter.app/BatchPrinter" -verify_arch "$apple_arch"
            xcodebuild -exportArchive -archivePath "$work/device.xcarchive" -exportPath "$work/export" -exportOptionsPlist "$BATCHPRINTER_IOS_EXPORT_OPTIONS"
            local packages=("$work/export/"*.ipa)
            [[ ${#packages[@]} == 1 ]] || fail 'Expected one exported IPA'
            publish "${packages[0]}" "BatchPrinter-$version-$target.ipa"
        else
            xcodebuild "${options[@]}" "CONFIGURATION_BUILD_DIR=$work/simulator" CODE_SIGNING_ALLOWED=NO build
            local app=$work/simulator/BatchPrinter.app
            xcrun lipo "$app/BatchPrinter" -verify_arch "$apple_arch"
            file "$app/licenses/mbedtls-NOTICE.txt"
            codesign --force --sign - "$app"
            ditto -c -k --keepParent "$app" "$work/simulator.zip"
            publish "$work/simulator.zip" "BatchPrinter-$version-$target.app.zip"
        fi
    fi
}

windows_release() {
    tool cygpath
    local build=${MSBUILD_EXE_PATH:-MSBuild.exe}
    build=$(cygpath -u "$build")
    tool "$build"
    export XUEYELINGSHUANG="$(cygpath -m "$root")/"
    export CLOUD_REBUILD=$(cygpath -u "${CLOUD_REBUILD:-$root/common/CloudRebuild/CloudRebuild1.2.exe}")
    tool "$CLOUD_REBUILD"
    local kit
    kit=$(cygpath -u "${QTDIR:?Select the x64 Qt 5.5.1 VS2013 SDK using QTDIR}")
    [[ $("$kit/bin/qmake.exe" -query QT_VERSION) == 5.5.1 ]] || fail 'Expected Qt 5.5.1'
    bash "$src/version_release.sh" 64 </dev/null
    MSYS2_ARG_CONV_EXCL='*' "$build" "$(cygpath -w "$src/BatchPrinter.sln")" /t:Rebuild /p:Configuration=Release /p:Platform=x64
    BATCHPRINTER_PACKAGE_ONLY=1 BATCHPRINTER_TOOLS_DIR="$tools" sh "$root/lib/setup.sh"
    local name=BatchPrinter-$version-Windows-x64-Setup.exe
    publish "$root/lib/$name" "$name"
}

case "${1:-}" in -h|--help) usage; exit 0;; esac
[[ $# != 0 ]] || set -- "$(native_target)"
targets=()
for target in "$@"; do
    case "$target" in mac-intel) target=mac-intel64;;
        linux-amd64|linux-i386|arm32|arm64|windows-x64|mac-intel64|mac-apple-silicon64|android32|android64|iOS-arm64|iOS-intel-simulator64|iOS-apple-silicon-simulator64) ;;
        *) fail "Unknown target. See --help.";;
    esac
    case " ${targets[*]:-} " in *" $target "*) ;; *) targets+=("$target");; esac
done
tools=$(cd "$tools" && pwd -P)
for target in "${targets[@]}"; do (
    if [[ $target != windows-x64 ]]; then select_kit; else tool cygpath; fi
); done
for target in "${targets[@]}"; do (
    work=$(mktemp -d "${TMPDIR:-/tmp}/batchprinter-$target.XXXXXXXX")
    pending=
    trap 'rm -rf -- "$work"; if [[ -n $pending ]]; then rm -f -- "$pending"; fi' EXIT
    if [[ $target == windows-x64 ]]; then windows_release; exit; fi
    select_kit
    printf 'Building BatchPrinter %s Release for %s using %s\n' "$version" "$target" "$qmake"
    ui="$work/app"
    export PDFIUM_LIBRARY="$(setting PDFIUM_LIBRARY)"
    if [[ -n $PDFIUM_LIBRARY ]]; then
        [[ -n ${BATCHPRINTER_PDFIUM_LICENSE_DIR:-} ]] || fail "External PDFium requires matching licenses"
        export PDFIUM_HEADERS=${BATCHPRINTER_PDFIUM_HEADERS:-${PDFIUM_HEADERS:-}}
    fi
    prepare_licenses
    case "$target" in linux-*|arm*) build_linux_sdk ;; *) prepare_sources ;; esac
    case "$target" in android*) android_release;; mac-*|iOS-*) apple_release;; *) linux_release;; esac
); done
