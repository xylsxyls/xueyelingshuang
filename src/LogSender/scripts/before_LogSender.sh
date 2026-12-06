librariesrely=()
for dependency in ProcessWork ProtoMessageManager IntDateTime; do
    if [[ $4 != only ]]; then
        "$CLOUD_REBUILD" "$dependency" "$1" "$2" "$3" "$4" || exit 1
    fi
    librariesrely+=($'project\t'"$dependency"$'\t'"$2")
done

records=$(bash "${XUEYELINGSHUANG}tools/thirdparty.sh" --print-rely protobuf-3.3.0 "$1" lib "$3" "$4") || exit 1
while IFS= read -r record; do
    if [[ -n $record ]]; then librariesrely+=("$record"); fi
done <<< "$records"

schema="${XUEYELINGSHUANG}src/LogTest/LogTest"
if [[ -n ${PROTOC_EXECUTABLE:-} ]]; then
    protoc=$PROTOC_EXECUTABLE
    actual=$("$protoc" --version) || exit 1
    [[ ${actual%$'\r'} == "libprotoc 3.3.0" ]] || { echo "Expected protoc 3.3.0, found $actual" >&2; exit 1; }
else
    tool=$(bash "${XUEYELINGSHUANG}tools/thirdparty.sh" --host-tool protobuf-3.3.0 protoc) || exit 1
    protoc="${XUEYELINGSHUANG}tools/protobuf-3.3.0/$tool"
fi
"$protoc" -I="$schema" --cpp_out="${XUEYELINGSHUANG}src/LogSender/LogSender/src" "$schema/LogTestMessage.proto" || exit 1
printf 'CLOUD_REBUILD_LIBRARIESRELY\t%s\n' "${librariesrely[@]}" return