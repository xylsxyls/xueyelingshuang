set -e
"$CLOUD_REBUILD" HiRedis 32 lib debug same
"$CLOUD_REBUILD" PlatformTest 32 dll debug same
