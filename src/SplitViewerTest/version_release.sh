#!/bin/sh
splitviewer_bit=64
if [ "$(uname -s)" = Linux ]; then . "$(dirname "$0")/../../props/SplitViewerLinux.sh" || exit $?; fi
"$CLOUD_REBUILD" CStringManager "$splitviewer_bit" dll release same
"$CLOUD_REBUILD" CSystem "$splitviewer_bit" dll release same
"$CLOUD_REBUILD" IntDateTime "$splitviewer_bit" dll release only
"$CLOUD_REBUILD" LogManager "$splitviewer_bit" dll release only
"$CLOUD_REBUILD" Semaphore "$splitviewer_bit" dll release same
"$CLOUD_REBUILD" CTaskThreadManager "$splitviewer_bit" dll release same
"$CLOUD_REBUILD" LockFreeQueue "$splitviewer_bit" dll release same
"$CLOUD_REBUILD" LockFreeMap "$splitviewer_bit" dll release same
"$CLOUD_REBUILD" NetSender "$splitviewer_bit" dll release same
"$CLOUD_REBUILD" CorrespondParam "$splitviewer_bit" dll release same
"$CLOUD_REBUILD" Account "$splitviewer_bit" dll release only
"$CLOUD_REBUILD" SplitViewerCore "$splitviewer_bit" dll release only
"$CLOUD_REBUILD" CDump "$splitviewer_bit" dll release same
"$CLOUD_REBUILD" QssString "$splitviewer_bit" dll release only
"$CLOUD_REBUILD" EO_XmlSax2Parser "$splitviewer_bit" dll release same
"$CLOUD_REBUILD" QtControls "$splitviewer_bit" dll release only
"$CLOUD_REBUILD" ManagerBase "$splitviewer_bit" dll release same
"$CLOUD_REBUILD" DialogManager "$splitviewer_bit" dll release only