"$CLOUD_REBUILD" MysqlCpp "${1:-32}" lib release same
mysqlcpp_build_status=$?
if [ "$mysqlcpp_build_status" -ne 0 ]; then
    exit "$mysqlcpp_build_status"
fi
"$CLOUD_REBUILD" PlatformTest "${1:-32}" dll release same || exit $?

# 白盒测试单独准备目标驱动头，公开 SDK 仍用于链接。
target="${1:-32}"
thirdparty="${XUEYELINGSHUANG}tools/thirdparty.sh"
platform=$(bash "$thirdparty" --target-platform "$target") || exit 1
driver_sdk="${XUEYELINGSHUANG}src/temp/MysqlCppTest/driver/$platform${target: -2}/release"
CLOUD_REBUILD_SDK_ROOT="$driver_sdk" THIRDPARTY_INCLUDE_NAME=mysql-connector-cpp \
    bash "$thirdparty" mysqlcpp "$target" lib release only