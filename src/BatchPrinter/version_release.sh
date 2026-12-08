set -e
bit=${1:-64}
"$CLOUD_REBUILD" PdfEngine "$bit" dll release same
"$CLOUD_REBUILD" ReadWriteMutex "$bit" dll release same
"$CLOUD_REBUILD" IntDateTime "$bit" dll release only
"$CLOUD_REBUILD" LogManager "$bit" dll release only
"$CLOUD_REBUILD" CDump "$bit" dll release same
"$CLOUD_REBUILD" CTaskThreadManager "$bit" dll release same
"$CLOUD_REBUILD" LockFreeQueue "$bit" dll release same
# Account client-only on MSBuild; do not package server storage with the desktop UI.
"$CLOUD_REBUILD" NetSender "$bit" dll release same
"$CLOUD_REBUILD" Account "$bit" dll release only
"$CLOUD_REBUILD" BatchPrinterCore "$bit" dll release only
"$CLOUD_REBUILD" QssString "$bit" dll release only
"$CLOUD_REBUILD" EO_XmlSax2Parser "$bit" dll release same
"$CLOUD_REBUILD" QtControls "$bit" dll release only
"$CLOUD_REBUILD" ManagerBase "$bit" dll release same
"$CLOUD_REBUILD" DialogManager "$bit" dll release only