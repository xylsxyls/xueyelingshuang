set -e
bit=${1:-32}
"$CLOUD_REBUILD" PdfEngine "$bit" dll debug same
"$CLOUD_REBUILD" ReadWriteMutex "$bit" dll debug same
"$CLOUD_REBUILD" IntDateTime "$bit" dll debug only
"$CLOUD_REBUILD" LogManager "$bit" dll debug only
"$CLOUD_REBUILD" CDump "$bit" dll debug same
"$CLOUD_REBUILD" CTaskThreadManager "$bit" dll debug same
"$CLOUD_REBUILD" LockFreeQueue "$bit" dll debug same
# Account client-only on MSBuild; do not package server storage with the desktop UI.
"$CLOUD_REBUILD" NetSender "$bit" dll debug same
"$CLOUD_REBUILD" Account "$bit" dll debug only
"$CLOUD_REBUILD" BatchPrinterCore "$bit" dll debug only
"$CLOUD_REBUILD" QssString "$bit" dll debug only
"$CLOUD_REBUILD" EO_XmlSax2Parser "$bit" dll debug same
"$CLOUD_REBUILD" QtControls "$bit" dll debug only
"$CLOUD_REBUILD" ManagerBase "$bit" dll debug same
"$CLOUD_REBUILD" DialogManager "$bit" dll debug only