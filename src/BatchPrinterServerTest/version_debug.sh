set -e
bit=${1:-32}
"$CLOUD_REBUILD" NetSender "$bit" dll debug same
"$CLOUD_REBUILD" CDump "$bit" dll debug same
"$CLOUD_REBUILD" PdfEngine "$bit" dll debug same
"$CLOUD_REBUILD" LogManager "$bit" dll debug same
"$CLOUD_REBUILD" Account "$bit" dll debug only
"$CLOUD_REBUILD" BatchPrinterCore "$bit" dll debug only