set -e
bit="${1:-32}"
"$CLOUD_REBUILD" ScreenScript "$bit" dll debug same
"$CLOUD_REBUILD" CKeyboard "$bit" dll debug only
"$CLOUD_REBUILD" CMouseConfig "$bit" dll debug same
"$CLOUD_REBUILD" CKeyboardConfig "$bit" dll debug only
"$CLOUD_REBUILD" NetSender "$bit" dll debug same
"$CLOUD_REBUILD" StockCharge "$bit" dll debug same
"$CLOUD_REBUILD" SQLite "$bit" dll debug same
"$CLOUD_REBUILD" HiRedis "$bit" dll debug same
"$CLOUD_REBUILD" SqlString "$bit" dll debug same
"$CLOUD_REBUILD" IntDateTime "$bit" dll debug same
"$CLOUD_REBUILD" Cini "$bit" dll debug same
"$CLOUD_REBUILD" Ctxt "$bit" dll debug same
"$CLOUD_REBUILD" QtControls "$bit" dll debug same
