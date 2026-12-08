set -e
bit=${1:-64}
"$CLOUD_REBUILD" NetSender "$bit" lib release same
"$CLOUD_REBUILD" CDump "$bit" lib release same