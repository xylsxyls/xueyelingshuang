#!/bin/sh
splitviewer_bit=64
if [ "$(uname -s)" = Linux ]; then . "$(dirname "$0")/../../props/SplitViewerLinux.sh" || exit $?; fi
"$CLOUD_REBUILD" NetSender "$splitviewer_bit" lib release same || exit $?
"$CLOUD_REBUILD" CDump "$splitviewer_bit" lib release same || exit $?
