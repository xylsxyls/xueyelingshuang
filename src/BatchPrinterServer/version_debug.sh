set -e
bit=${1:-32}
"$CLOUD_REBUILD" NetSender "$bit" dll debug same
"$CLOUD_REBUILD" CDump "$bit" dll debug same