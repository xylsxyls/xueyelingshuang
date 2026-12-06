set -e
"$CLOUD_REBUILD" HiRedis 32 lib release same
"$CLOUD_REBUILD" PlatformTest 32 dll release same
