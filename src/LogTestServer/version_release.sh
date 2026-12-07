"$CLOUD_REBUILD" NetSender "${1:-64}" lib release same || exit 1
"$CLOUD_REBUILD" Cini "${1:-64}" lib release same || exit 1
"$CLOUD_REBUILD" CDump "${1:-64}" lib release same || exit 1