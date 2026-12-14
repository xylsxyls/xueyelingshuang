set -e
"$CLOUD_REBUILD" LockFreeHashMap 32 dll release same
"$CLOUD_REBUILD" PlatformTest 32 dll release same