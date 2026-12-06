"$CLOUD_REBUILD" NetSender "${1:-32}" dll debug same || exit 1
"$CLOUD_REBUILD" Cini "${1:-32}" dll debug same || exit 1
"$CLOUD_REBUILD" CDump "${1:-32}" dll debug same || exit 1