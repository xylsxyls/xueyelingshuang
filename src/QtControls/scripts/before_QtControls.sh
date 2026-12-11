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
QssString_bit=$1
QssString_dlllib=$2
QssString_debugRelease=$3
QssString_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" QssString "$QssString_bit" "$QssString_dlllib" "$QssString_debugRelease" "$QssString_allSame"
fi
librariesrely+=($'project\tQssString\t'"$QssString_dlllib")

#--------------------------------------------------------------------
CSystem_bit=$1
CSystem_dlllib=$2
CSystem_debugRelease=$3
CSystem_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" CSystem "$CSystem_bit" "$CSystem_dlllib" "$CSystem_debugRelease" "$CSystem_allSame"
fi
librariesrely+=($'project\tCSystem\t'"$CSystem_dlllib")

#--------------------------------------------------------------------
EO_XmlSax2Parser_bit=$1
EO_XmlSax2Parser_dlllib=$2
EO_XmlSax2Parser_debugRelease=$3
EO_XmlSax2Parser_allSame=$4
if [[ $4 != only ]]; then
    "$CLOUD_REBUILD" EO_XmlSax2Parser "$EO_XmlSax2Parser_bit" "$EO_XmlSax2Parser_dlllib" "$EO_XmlSax2Parser_debugRelease" "$EO_XmlSax2Parser_allSame"
fi
librariesrely+=($'project\tEO_XmlSax2Parser\t'"$EO_XmlSax2Parser_dlllib")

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
