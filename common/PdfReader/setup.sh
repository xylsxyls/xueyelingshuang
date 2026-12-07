#!/bin/sh
# Package the already built product beside this script. Never build, install or launch it here.
base=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P) || exit 1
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
            if [ -s "$candidate/PdfReader/network-third-party.txt" ]; then
                tools_dir=$candidate
                break
            fi
        done
    fi
    [ -n "$tools_dir" ] || fail 'Set PDFREADER_TOOLS_DIR to the repository tools directory'
    tools_dir=$(CDPATH= cd -- "$tools_dir" && pwd -P) || fail 'Invalid PDFREADER_TOOLS_DIR'
    require_file "$tools_dir/PdfReader/network-third-party.txt"
}

copy_resources()
{
    require_file "$base/res/PdfReader.png"
    mkdir -p "$1/res" || fail 'Cannot prepare resources'
    cp -pR "$base/res/." "$1/res/" || fail 'Cannot copy resources'
    cp -p "$tools_dir/PdfReader/network-third-party.txt" "$1/" || fail 'Cannot copy network notices'
    for vendor in protobuf-3.3.0 mbedtls zstandard pdfium; do
        mkdir -p "$1/licenses/$vendor" || fail 'Cannot prepare license directory'
        cp -p "$tools_dir/$vendor/LICENSE" "$1/licenses/$vendor/" || fail "Cannot copy $vendor license"
    done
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
    require_tool ldd
    deploy=${LINUXDEPLOYQT:-linuxdeployqt}
    require_tool "$deploy"
    executable="$base/PdfReader1.1"
    [ -s "$executable" ] || executable="$base/PdfReader"
    require_file "$executable"
    [ "$(od -An -tx1 -N4 "$executable" | tr -d ' \r\n')" = 7f454c46 ] || fail 'Expected native ELF executable'
    machine=$(od -An -tx1 -j18 -N2 "$executable" | tr -d ' \r\n')
    case "$machine" in 3e00) arch=amd64 ;; b700) arch=arm64 ;; *) fail "Unsupported ELF machine: $machine" ;; esac
    stage=$(mktemp -d "$base/.pdfreader-setup.XXXXXX") || fail 'Cannot prepare package staging'
    package="$stage/package"
    app="$package/opt/PdfReader"
    mkdir -p "$app/bin" "$app/lib" "$package/DEBIAN" "$package/usr/bin" "$package/usr/share/applications" "$package/usr/share/icons/hicolor/1024x1024/apps" || fail 'Cannot prepare package directories'
    cp -p "$executable" "$app/bin/PdfReader" || fail 'Cannot copy executable'
    copy_resources "$app/bin"
    for name in PdfReaderCore PdfEngine pdfium Account NetSender ProcessWork SharedMemory CEncodeDecode Compress CorrespondParam NetInterface NetChannel CStringManager CSystem CTaskThreadManager Semaphore IntDateTime LogManager CDump QssString QtControls DialogManager EO_XmlSax2Parser ProtoMessageManager Variant; do
        for library in "$base/lib$name.so"*; do
            [ ! -e "$library" ] || cp -pP "$library" "$app/lib/" || fail "Cannot copy $library"
        done
    done
    require_file "$app/lib/libpdfium.so"
    printf '[Desktop Entry]\nType=Application\nName=PDF阅读器\nExec=PdfReader %%f\nIcon=PdfReader\nTerminal=false\nCategories=Office;Viewer;\n' > "$package/usr/share/applications/PdfReader.desktop" || fail 'Cannot write desktop entry'
    LD_LIBRARY_PATH="$app/lib:$base${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" "$deploy" "$app/bin/PdfReader" -bundle-non-qt-libs -no-strip -always-overwrite || fail 'Linux runtime deployment failed'
    for binary in "$app/bin/PdfReader" "$app/lib/"*.so*; do
        [ -e "$binary" ] || continue
        LD_LIBRARY_PATH="$app/lib" ldd "$binary" > "$stage/dependencies.txt" || fail "Dependency inspection failed: $binary"
        if grep -q 'not found' "$stage/dependencies.txt"; then fail "Unresolved dependencies: $binary"; fi
    done
    cp -p "$base/res/PdfReader.png" "$package/usr/share/icons/hicolor/1024x1024/apps/" || fail 'Cannot copy icon'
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