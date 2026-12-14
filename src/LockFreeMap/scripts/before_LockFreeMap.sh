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

# 模块和静态库共用一个发布宏头，只允许在不同 SDK 根发布。
# librely 传给 before 的是依赖链接方式，本库实际链接方式必须从当前构建会话读取。
if [[ "$1" == wasm32 || "$1" == wasm64 ]] && [[ -n "${CLOUD_WASM_SESSION:-}" ]]; then
    if ! "${CLOUD_REBUILD_PYTHON:-python}" -c '
import json, os, pathlib
state = json.loads(pathlib.Path(os.environ["CLOUD_WASM_SESSION"]).read_text(encoding="utf-8"))
linkage = state["nodes"]["LockFreeMap"]["linkage"]
other = "LockFreeMapAPI.js" if linkage == "lib" else "LockFreeMapWasmSDK.json"
sdk = pathlib.Path(state["sdk"]) / "include" / "LockFreeMap"
if (sdk / other).exists():
    raise SystemExit("LockFreeMap requires a separate Wasm SDK root for each linkage")
metadata = sdk / "LockFreeMapWasmSDK.json"
if linkage == "lib" and metadata.is_file():
    data = json.loads(metadata.read_text(encoding="utf-8"))
    threaded = state.get("mapPthreads", False)
    if data.get("pthreads", False) is not threaded:
        raise SystemExit("LockFreeMap requires a separate Wasm SDK root for each thread model")
elif linkage == "dll" and (sdk / "LockFreeMapAPI.js").is_file():
    source = (sdk / "LockFreeMapAPI.js").read_text(encoding="utf-8")
    data = json.loads(source.rsplit("\n// SDK identity: ", 1)[1].splitlines()[0])
else:
    data = None
if data is not None and (data.get("bits") != state["bits"] or data.get("configuration") != state["mode"]):
    raise SystemExit("LockFreeMap requires a separate Wasm SDK root for each target and configuration")
'; then
        exit 1
    fi
fi

printf 'CLOUD_REBUILD_LIBRARIESRELY\t%s\n' "${librariesrely[@]}" return