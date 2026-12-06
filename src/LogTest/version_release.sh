"$CLOUD_REBUILD" NetSender "${1:-64}" lib release same || exit 1
"$CLOUD_REBUILD" CDump "${1:-64}" lib release same || exit 1
"$CLOUD_REBUILD" LogManager "${1:-64}" lib release same || exit 1

#--------------------------------------------------------------------
bash "${XUEYELINGSHUANG}tools/thirdparty.sh" protobuf-3.3.0 "${1:-64}" lib release same || exit 1
schema="${XUEYELINGSHUANG}src/LogTest/LogTest"
if [[ -n ${PROTOC_EXECUTABLE:-} ]]; then
    protoc=$PROTOC_EXECUTABLE
    actual=$("$protoc" --version) || exit 1
    [[ ${actual%$'\r'} == "libprotoc 3.3.0" ]] || { echo "Expected protoc 3.3.0, found $actual" >&2; exit 1; }
else
    tool=$(bash "${XUEYELINGSHUANG}tools/thirdparty.sh" --host-tool protobuf-3.3.0 protoc) || exit 1
    protoc="${XUEYELINGSHUANG}tools/protobuf-3.3.0/$tool"
fi
"$protoc" -I="$schema" --cpp_out="$schema" "$schema/LogTestMessage.proto"