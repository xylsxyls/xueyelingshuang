set -e
bit=${1:-32}
linkage=dll
if [[ $bit == wasm32 || $bit == wasm64 ]]; then linkage=lib; fi
"$CLOUD_REBUILD" Variant "$bit" "$linkage" debug same
"$CLOUD_REBUILD" PlatformTest "$bit" "$linkage" debug same