"$CLOUD_REBUILD" Semaphore 32 dll debug same
status=$?
if [ "$status" -ne 0 ]; then
    exit "$status"
fi
"$CLOUD_REBUILD" PlatformTest 32 dll debug same