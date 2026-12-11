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

#--------------------------------------------------------------------
CStringManager_bit=$1
CStringManager_dlllib=$2
CStringManager_debugRelease=$3
CStringManager_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" CStringManager "$CStringManager_bit" "$CStringManager_dlllib" "$CStringManager_debugRelease" "$CStringManager_allSame" || exit 1
fi
librariesrely+=($'project\tCStringManager\t'"$CStringManager_dlllib")

thirdparty="${XUEYELINGSHUANG}tools/thirdparty.sh"
platform=$(bash "$thirdparty" --target-platform "$1") || exit 1
case "$platform" in
    windows|linux|arm) ;;
    mac-intel|mac-apple-silicon)
        [[ $1 == *64 ]] || { echo "MysqlCpp requires a 64-bit macOS target" >&2; exit 1; } ;;
    *) echo "MysqlCpp supports Windows, Linux and macOS" >&2; exit 1 ;;
esac

Semaphore_bit=$1
Semaphore_dlllib=$2
Semaphore_debugRelease=$3
Semaphore_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" Semaphore "$Semaphore_bit" "$Semaphore_dlllib" "$Semaphore_debugRelease" "$Semaphore_allSame" || exit 1
    # Semaphore 的 v120 工程输出到源码根 lib；将刚构建的同配置制品交给独立 SDK。
    if [[ $platform == windows && -n ${CLOUD_REBUILD_SDK_ROOT:-} ]]; then
        source_lib="${XUEYELINGSHUANG}lib"
        target_lib="$CLOUD_REBUILD_SDK_ROOT/lib"
        mkdir -p -- "$target_lib" || exit 1
        if [[ ! "$source_lib" -ef "$target_lib" ]]; then
            name=Semaphore
            if [[ $3 == debug ]]; then name=Semaphored; fi
            cp -- "$source_lib/$name.lib" "$target_lib/" || exit 1
            if [[ $2 == dll ]]; then cp -- "$source_lib/$name.dll" "$target_lib/" || exit 1; fi
        fi
    fi
fi
librariesrely+=($'project\tSemaphore\t'"$Semaphore_dlllib")

records=$(THIRDPARTY_INCLUDE_NAME=mysql-connector-cpp bash "$thirdparty" --print-rely mysqlcpp "$1" lib "$3" "$4") || exit 1
while IFS= read -r record; do
    if [[ -n $record ]]; then librariesrely+=("$record"); fi
done <<< "$records"

# Windows 的连接器在运行时加载客户端 DLL，仅发布；Linux 和 macOS 还需要链接客户端。
if [[ $platform == windows ]]; then
    THIRDPARTY_CRT=md bash "$thirdparty" mysqlclient "$1" dll "$3" "$4" || exit 1
else
    mysqlclient_link=dll
    if [[ ($platform == linux || $platform == arm) && $2 == lib && $3 == release && ($1 == 64 || $1 == arm64) ]]; then
        mysqlclient_link=lib
    fi
    records=$(bash "$thirdparty" --print-rely mysqlclient "$1" "$mysqlclient_link" "$3" "$4") || exit 1
    while IFS= read -r record; do
        if [[ -n $record ]]; then librariesrely+=("$record"); fi
    done <<< "$records"
fi

printf 'CLOUD_REBUILD_LIBRARIESRELY\t%s\n' "${librariesrely[@]}" return