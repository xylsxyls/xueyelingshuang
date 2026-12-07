librariesrely=()
# The selected SDK owns the unique NetSender/NetSenderAPI.h entry.
pdfreader_sender=${PDFREADER_SENDER_TARGET:-NetSender}
case "$pdfreader_sender" in
    NetSender|NetWork) ;;
    *) echo "Unsupported PdfReaderCore gateway provider: $pdfreader_sender" >&2; exit 2 ;;
esac
for dependency in PdfEngine LogManager LockFreeQueue Semaphore CTaskThreadManager "$pdfreader_sender" Account; do
    if [[ $4 != only ]]; then
        "$CLOUD_REBUILD" "$dependency" "$1" "$2" "$3" "$4" || exit $?
    fi
    librariesrely+=($'project\t'"$dependency"$'\t'"$2")
done
printf 'CLOUD_REBUILD_LIBRARIESRELY\t%s\n' "${librariesrely[@]}" return