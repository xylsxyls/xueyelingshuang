librariesrely=()

:<<!EOF!
#--------------------------------------------------------------------
DllRelyTest_bit=$1
DllRelyTest_dlllib=$2
DllRelyTest_debugRelease=$3
DllRelyTest_allSame=$4
"$CLOUD_REBUILD" DllRelyTest $DllRelyTest_bit $DllRelyTest_dlllib $DllRelyTest_debugRelease $DllRelyTest_allSame
!EOF!

# Account consumes codecs and protocol declarations. The application chooses NetSender.
account_dependency_kind=$2
# CloudRebuild passes lib to before for librely; same retains the requested kind.
if [[ $1 == wasm32 ]] || [[ $1 == wasm64 ]]; then
    if [[ $4 == only ]]; then
        # No dependency build in only. Account's codec ABI consumes prepared C++ archives.
        account_dependency_kind=lib
    elif [[ $2 != lib ]]; then
        echo "Account Wasm calls the C++ codec ABI: use dll librely, or prepare static dependencies before only; dll same has no cross-module C++ bridge." >&2
        exit 2
    fi
fi
for account_dependency in CorrespondParam NetInterface; do
    if [[ $4 != only ]]; then
        "$CLOUD_REBUILD" "$account_dependency" "$1" "$account_dependency_kind" "$3" "$4" || exit $?
    fi
    librariesrely+=($'project\t'"$account_dependency"$'\t'"$account_dependency_kind")
done

printf 'CLOUD_REBUILD_LIBRARIESRELY\t%s\n' "${librariesrely[@]}" return