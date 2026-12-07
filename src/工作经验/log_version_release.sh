"$CLOUD_REBUILD" NetSender 32 lib release same
"$CLOUD_REBUILD" NetWork 32 lib release same
"$CLOUD_REBUILD" CDump 32 lib release same
"$CLOUD_REBUILD" Compress 32 lib release same
"$CLOUD_REBUILD" Cini 32 lib release same
"$CLOUD_REBUILD" LogManager 32 lib release same
"$CLOUD_REBUILD" CRandom 32 lib release same
"$CLOUD_REBUILD" CHook 32 lib release same
"$CLOUD_REBUILD" CStopWatch 32 lib release same
"$CLOUD_REBUILD" DialogManager 32 lib release same
"$CLOUD_REBUILD" CMouse 32 dll release librely
"$CLOUD_REBUILD" CScreen 32 dll release librely
"$CLOUD_REBUILD" ScreenScript 32 dll release only
"$CLOUD_REBUILD" CKeyboard 32 dll release only

#--------------------------------------------------------------------
schema="${XUEYELINGSHUANG}src/LogTest/LogTest"
if [[ -n ${PROTOC_EXECUTABLE:-} ]]; then
    protoc=$PROTOC_EXECUTABLE
    actual=$("$protoc" --version) || exit 1
    [[ ${actual%$'\r'} == "libprotoc 3.3.0" ]] || { echo "Expected protoc 3.3.0, found $actual" >&2; exit 1; }
else
    tool=$(bash "${XUEYELINGSHUANG}tools/thirdparty.sh" --host-tool protobuf-3.3.0 protoc) || exit 1
    protoc="${XUEYELINGSHUANG}tools/protobuf-3.3.0/$tool"
fi
"$protoc" -I="$schema" --cpp_out="$schema" "$schema/LogTestMessage.proto" || exit 1

"$protoc" -I="$schema" --cpp_out="${XUEYELINGSHUANG}src/LogSender/LogSender/src" "$schema/LogTestMessage.proto" || exit 1

"$CLOUD_REBUILD" LogSender 32 dll release only