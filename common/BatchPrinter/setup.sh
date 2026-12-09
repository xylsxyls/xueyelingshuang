#!/bin/sh
# Run from a native Release output directory or the published client directory.
set -eu
base=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)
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
    pkg="$stage/package"
    app="$pkg/opt/BatchPrinter"
    mkdir -p "$app/lib" "$pkg/usr/bin" "$pkg/usr/share/applications" "$pkg/DEBIAN"
    cp -p "$executable" "$app/BatchPrinter"
    copy_notices "$app/licenses"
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
    copy_notices "$app/Contents/Resources/licenses"
    set -- "$app" "-libpath=$base" -no-strip -always-overwrite
    if [ -n "${MAC_CODESIGN_IDENTITY:-}" ]; then
        require_tool codesign
        set -- "$@" "-sign-for-notarization=$MAC_CODESIGN_IDENTITY"
    fi
    "$deploy" "$@"
    if [ -n "${MAC_CODESIGN_IDENTITY:-}" ]; then codesign --verify --deep --strict "$app"; fi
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

