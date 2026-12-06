#!/usr/bin/env bash
set -eu

# 只清理所选 SDK 的上游头目录。tools 保存编译输入，lib 保存链接库。
sdk_root=${CLOUD_REBUILD_SDK_ROOT:-${XUEYELINGSHUANG:?}}
sdk_root=$(cd -- "$sdk_root" && pwd -P)
headers="$sdk_root/include/libuv"
[[ $sdk_root != / && ! -L "$sdk_root/include" && ! -L "$headers" ]]
if [[ -d $headers ]]; then
    [[ $(cd -- "$headers" && pwd -P) == "$headers" ]]
    find "$headers" -depth \( -name '*.h' \( -type f -o -type l \) -o -type d -empty \) -delete
fi
