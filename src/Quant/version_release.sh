set -e
bit="${1:-32}"
"$CLOUD_REBUILD" NetSender "$bit" dll release same
"$CLOUD_REBUILD" ScreenScript "$bit" dll release same
"$CLOUD_REBUILD" CKeyboard "$bit" dll release only
"$CLOUD_REBUILD" CMouseConfig "$bit" dll release same
"$CLOUD_REBUILD" CKeyboardConfig "$bit" dll release only
"$CLOUD_REBUILD" StockCharge "$bit" dll release same
"$CLOUD_REBUILD" SQLite "$bit" dll release same
"$CLOUD_REBUILD" HiRedis "$bit" dll release same
"$CLOUD_REBUILD" SqlString "$bit" dll release same
"$CLOUD_REBUILD" IntDateTime "$bit" dll release same
"$CLOUD_REBUILD" Cini "$bit" dll release same
"$CLOUD_REBUILD" Ctxt "$bit" dll release same
"$CLOUD_REBUILD" QtControls "$bit" dll release same
