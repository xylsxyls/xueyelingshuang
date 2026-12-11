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
QtControls_bit=$1
QtControls_dlllib=$2
QtControls_debugRelease=$3
QtControls_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" QtControls "$QtControls_bit" "$QtControls_dlllib" "$QtControls_debugRelease" "$QtControls_allSame"
fi
librariesrely+=($'project\tQtControls\t'"$QtControls_dlllib")

#--------------------------------------------------------------------
ManagerBase_bit=$1
ManagerBase_dlllib=$2
ManagerBase_debugRelease=$3
ManagerBase_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" ManagerBase "$ManagerBase_bit" "$ManagerBase_dlllib" "$ManagerBase_debugRelease" "$ManagerBase_allSame"
fi
librariesrely+=($'project\tManagerBase\t'"$ManagerBase_dlllib")

#--------------------------------------------------------------------
QssString_bit=$1
QssString_dlllib=$2
QssString_debugRelease=$3
QssString_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" QssString "$QssString_bit" "$QssString_dlllib" "$QssString_debugRelease" "$QssString_allSame"
fi
librariesrely+=($'project\tQssString\t'"$QssString_dlllib")

#--------------------------------------------------------------------
CStringManager_bit=$1
CStringManager_dlllib=$2
CStringManager_debugRelease=$3
CStringManager_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" CStringManager "$CStringManager_bit" "$CStringManager_dlllib" "$CStringManager_debugRelease" "$CStringManager_allSame"
fi
librariesrely+=($'project\tCStringManager\t'"$CStringManager_dlllib")

printf 'CLOUD_REBUILD_LIBRARIESRELY\t%s\n' "${librariesrely[@]}" return
