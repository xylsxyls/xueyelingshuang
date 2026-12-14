#!/bin/sh
arch=$1
if [ -z "$arch" ]; then
    case "$(uname -sm)" in
        "Linux aarch64"|"Linux arm64") arch=arm64 ;;
        "Linux armv7l"|"Linux armv8l") arch=arm32 ;;
        "Linux i"[3-6]86) arch=32 ;;
        *) arch=64 ;;
    esac
fi
"$CLOUD_REBUILD" NetSender "$arch" lib release same
