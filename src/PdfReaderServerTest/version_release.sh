"$CLOUD_REBUILD" NetSender 64 lib release same || exit $?
"$CLOUD_REBUILD" CDump 64 lib release same || exit $?
"$CLOUD_REBUILD" PdfEngine 64 lib release same || exit $?
"$CLOUD_REBUILD" LogManager 64 lib release same || exit $?
"$CLOUD_REBUILD" Account 64 lib release only || exit $?
"$CLOUD_REBUILD" PdfReaderCore 64 lib release only || exit $?