librariesrely=()

:<<!EOF!
#--------------------------------------------------------------------
DllRelyTest_bit=$1
DllRelyTest_dlllib=$2
DllRelyTest_debugRelease=$3
DllRelyTest_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" DllRelyTest "$DllRelyTest_bit" "$DllRelyTest_dlllib" "$DllRelyTest_debugRelease" "$DllRelyTest_allSame"
fi
librariesrely+=($'project\tDllRelyTest\t'"$DllRelyTest_dlllib")
!EOF!

thirdparty="${XUEYELINGSHUANG}tools/thirdparty.sh"
records=$(bash "$thirdparty" --print-rely mbedtls "$1" lib "$3" "$4") || exit 1
# Wasm 在独立事务中编译，构建私有 include 排在公共 SDK 之前。
# 将本次编译使用的头移入节点目录，事务只登记并发布归档。
if [[ $1 == wasm* && -n ${CLOUD_REBUILD_PRIVATE_INCLUDE:-} && -n $records ]]; then
    private=$CLOUD_REBUILD_PRIVATE_INCLUDE
    staged="${CLOUD_REBUILD_SDK_ROOT:?}/include/mbedtls"
    mkdir -p -- "$private/mbedtls" "$private/psa" || exit 1
    mv -f -- "$staged"/mbedtls/*.h "$private/mbedtls/" || exit 1
    mv -f -- "$staged"/psa/*.h "$private/psa/" || exit 1
    mv -f -- "$staged/mbedtls_sdk_config.h" "$private/" || exit 1
    rmdir -- "$staged/mbedtls" "$staged/psa" "$staged" || exit 1
fi
while IFS= read -r record; do
    if [[ -n $record ]]; then librariesrely+=("$record"); fi
done <<< "$records"

printf 'CLOUD_REBUILD_LIBRARIESRELY\t%s\n' "${librariesrely[@]}" return