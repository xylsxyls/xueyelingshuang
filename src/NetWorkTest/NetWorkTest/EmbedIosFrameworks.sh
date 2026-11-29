#!/bin/bash
# 在测试应用的构建目录打包实际链接的 SDK 动态库。静态档案及 Apple 系统库由链接器处理。
set -eo pipefail
sdk=$1
app=${2%/}
executable=$3
identifier=$4
sysroot=$5
minimum=${IPHONEOS_DEPLOYMENT_TARGET:-$6}
generator=$7
framework_dir="$app/Frameworks"
frameworks=()
# 各二进制的改写参数依次存放，第一段属于应用，其余与 frameworks 顺序一致。
edits=()
offsets=(0)

fail() {
    echo "NetWorkTest iOS: $*" >&2
    exit 1
}

case "${PLATFORM_NAME:-$sysroot}" in
    *[Ss]imulator*) platform=iPhoneSimulator ;;
    *) platform=iPhoneOS ;;
esac
[[ "$identifier" =~ ^[a-zA-Z0-9.-]+$ ]] || fail "Invalid app identifier: $identifier"

owned_framework() {
    local item=$1 name=$2
    [[ -d "$item" && ! -L "$item" ]] &&
        grep -Fqs "<string>$identifier.runtime.$name</string>" "$item/Info.plist"
}

# 只读遍历完整依赖闭包，在生成包之前检查与宿主其他框架的名称冲突。
inspect() {
    local binary=$1 own=$2 load name new framework commands seen
    commands=$(xcrun otool -L "$binary")
    while IFS= read -r load; do
        case "$load" in
            /usr/lib/*|/System/Library/*|@rpath/libswift*.dylib) continue ;;
            *.dylib) name=${load##*/}; name=${name%.dylib} ;;
            @rpath/*.framework/*)
                # 重复构建时可从已改写的 App 得到同一闭包，其他框架由其原有部署步骤管理。
                name=${load##*/}
                [[ "$load" == "@rpath/$name.framework/$name" ]] || continue
                if [[ ! -f "$sdk/$name.dylib" ]] && ! owned_framework "$framework_dir/$name.framework" "$name"; then
                    continue
                fi ;;
            *) continue ;;
        esac
        [[ "$name" == "$own" ]] && continue
        [[ "$name" =~ ^[a-zA-Z0-9][a-zA-Z0-9.-]*$ ]] || fail "Invalid SDK framework identifier component: $name"
        [[ -f "$sdk/$name.dylib" ]] || fail "Missing SDK dependency $load in $sdk"
        framework="$framework_dir/$name.framework"
        if [[ -e "$framework" || -L "$framework" ]]; then
            owned_framework "$framework" "$name" || fail "Framework name already owned by another dependency: $name"
        fi
        for seen in "${frameworks[@]}"; do [[ "$seen" != "$name" ]] || break; done
        [[ "$seen" == "$name" ]] || frameworks+=("$name")
        new="@rpath/$name.framework/$name"
        [[ "$load" == "$new" ]] || edits+=(-change "$load" "$new")
    done <<< "$(printf '%s\n' "$commands" | sed -nE 's/^[[:space:]]+(.+) \(compatibility version .*$/\1/p')"
    offsets+=("${#edits[@]}")
}

inspect "$executable" ""
for ((index=0; index<${#frameworks[@]}; ++index)); do
    name=${frameworks[index]}
    inspect "$sdk/$name.dylib" "$name"
done
old_frameworks=()
for old in "$framework_dir"/*.framework; do
    name=${old##*/}; name=${name%.framework}
    if owned_framework "$old" "$name"; then old_frameworks+=("$name"); fi
done
if ((${#old_frameworks[@]} == 0 && ${#frameworks[@]} == 0)); then exit 0; fi

[[ ! -L "$app" && ! -L "$framework_dir" ]] || fail "The bundle and its Frameworks directory must be local directories"
app_root=$(cd -L -- "$app" && pwd -L)
exe_dir=$(cd -L -- "$(dirname "$executable")" && pwd -L)
exe_path="$exe_dir/${executable##*/}"
[[ -f "$exe_path" && "$exe_path" == "$app_root/"* ]] || fail "Expected an executable inside the bundle: $executable"

stage=$(mktemp -d "${app}.frameworks.XXXXXX")
candidate="$stage/${app##*/}"
backup="$stage/original"
cleanup() {
    local status=$?
    if ((status != 0)) && [[ -e "$backup" ]]; then
        if [[ -e "$app" || -L "$app" ]] || ! mv -- "$backup" "$app"; then
            echo "NetWorkTest iOS: original app retained at $backup" >&2
            return
        fi
    fi
    rm -rf -- "$stage" || echo "NetWorkTest iOS: could not remove staging directory $stage" >&2
}
trap cleanup EXIT
trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 143' TERM
# ditto 保留 Apple 扩展属性、资源叉、权限与符号链接。其他宿主可用归档复制验证构建脚本。
if [[ $(uname -s) == Darwin ]]; then
    ditto --rsrc --extattr --acl "$app" "$candidate"
else
    cp -a -- "$app" "$candidate"
fi
staged_executable="$candidate/${exe_path#"$app_root/"}"
# 包内相对链接原样保留。会把写操作引向原包或其他目录的链接须在改写前拒绝。
candidate_root=$(cd -P -- "$candidate" && pwd -P)
check_staged_target() {
    local target=$1 link parent
    [[ -e "$target" ]] || fail "Missing staged target: $target"
    while [[ -L "$target" ]]; do
        link=$(readlink "$target")
        case "$link" in /*) target=$link ;; *) target="$(dirname "$target")/$link" ;; esac
    done
    parent=$(cd -P -- "$(dirname "$target")" && pwd -P)
    [[ "$parent/" == "$candidate_root/"* ]] || fail "Staged target points outside the app: $1"
}
check_staged_target "$staged_executable"
if [[ "$generator" != Xcode && "${CODE_SIGNING_ALLOWED:-YES}" != NO ]]; then
    for target in "$candidate/_CodeSignature" "$candidate/_CodeSignature/CodeResources"; do
        if [[ -L "$target" ]]; then check_staged_target "$target"; fi
    done
fi
framework_dir="$candidate/Frameworks"
for name in "${old_frameworks[@]}"; do rm -rf -- "$framework_dir/$name.framework"; done
if ((${#frameworks[@]})); then mkdir -p -- "$framework_dir"; fi
for ((index=0; index<${#frameworks[@]}; ++index)); do
    name=${frameworks[index]}
    framework="$framework_dir/$name.framework"
    mkdir -- "$framework"
    cp -p -- "$sdk/$name.dylib" "$framework/$name"
    chmod u+w "$framework/$name"
    begin=${offsets[index+1]}
    count=$((offsets[index+2]-begin))
    xcrun install_name_tool -id "@rpath/$name.framework/$name" "${edits[@]:begin:count}" "$framework/$name"
    cat > "$framework/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleInfoDictionaryVersion</key><string>6.0</string>
<key>CFBundleExecutable</key><string>$name</string>
<key>CFBundleName</key><string>$name</string>
<key>CFBundleIdentifier</key><string>$identifier.runtime.$name</string>
<key>CFBundlePackageType</key><string>FMWK</string>
<key>CFBundleVersion</key><string>1</string>
<key>CFBundleShortVersionString</key><string>1.0</string>
<key>CFBundleSupportedPlatforms</key><array><string>$platform</string></array>
EOF
    if [[ -n "$minimum" ]]; then
        printf '<key>MinimumOSVersion</key><string>%s</string>\n' "$minimum" >> "$framework/Info.plist"
    fi
    printf '</dict></plist>\n' >> "$framework/Info.plist"
    if [[ "${CODE_SIGNING_ALLOWED:-YES}" != NO ]]; then
        identity=${EXPANDED_CODE_SIGN_IDENTITY:-}
        if [[ -z "$identity" && "$platform" == iPhoneSimulator ]]; then identity=-; fi
        [[ -n "$identity" ]] || fail "Device frameworks need the app's signing identity (EXPANDED_CODE_SIGN_IDENTITY)"
        codesign --force --sign "$identity" --timestamp=none "$framework"
    fi
done

if [[ "$generator" != Xcode && "$platform" == iPhoneOS && "${CODE_SIGNING_ALLOWED:-YES}" != NO ]]; then
    # 修改装载命令可能移除旧签名；先从已配置的设备产品保留实际授权，完成后按同一身份重签。
    [[ -n "${EXPANDED_CODE_SIGN_IDENTITY:-}" ]] && codesign -d --entitlements :- "$app" > "$stage/entitlements.plist" ||
        fail "Use Xcode to sign the device app, or supply a provisioned signed app and its signing identity"
fi
if ((offsets[1])); then
    xcrun install_name_tool "${edits[@]:0:offsets[1]}" "$staged_executable"
fi
# Xcode 会在构建阶段结束后签署 App。其他生成器重新签署已配置的设备产品并保留应用权限。
if [[ "$generator" != Xcode && "${CODE_SIGNING_ALLOWED:-YES}" != NO ]]; then
    if [[ "$platform" == iPhoneSimulator ]]; then
        codesign --force --sign "${EXPANDED_CODE_SIGN_IDENTITY:--}" --timestamp=none "$candidate"
    else
        entitlements=()
        if [[ -s "$stage/entitlements.plist" ]]; then entitlements=(--entitlements "$stage/entitlements.plist"); fi
        codesign --force --sign "$EXPANDED_CODE_SIGN_IDENTITY" "${entitlements[@]}" --timestamp=none "$candidate"
    fi
fi

# 同一文件系统上只做两次目录改名。第二次失败时 EXIT 恢复原包，恢复失败会报告原包备份路径。
trap '' HUP INT TERM
mv -- "$app" "$backup"
mv -- "$candidate" "$app"