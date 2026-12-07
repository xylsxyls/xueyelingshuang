"$CLOUD_REBUILD" NetSender 32 dll debug same || exit $?
"$CLOUD_REBUILD" CDump 32 dll debug same || exit $?
"$CLOUD_REBUILD" PdfEngine 32 dll debug same || exit $?
"$CLOUD_REBUILD" LogManager 32 dll debug same || exit $?
"$CLOUD_REBUILD" Account 32 dll debug only || exit $?
"$CLOUD_REBUILD" PdfReaderCore 32 dll debug only || exit $?