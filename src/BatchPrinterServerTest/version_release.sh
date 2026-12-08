set -e
bit=${1:-64}
"$CLOUD_REBUILD" NetSender "$bit" lib release same
"$CLOUD_REBUILD" CDump "$bit" lib release same
"$CLOUD_REBUILD" PdfEngine "$bit" lib release same
"$CLOUD_REBUILD" LogManager "$bit" lib release same
"$CLOUD_REBUILD" Account "$bit" lib release only
"$CLOUD_REBUILD" BatchPrinterCore "$bit" lib release only