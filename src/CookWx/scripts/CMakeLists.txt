cmake_minimum_required(VERSION 3.16)
project(CookWxWasm NONE)
set(WASM_SDK_LINKAGES dll)
if(NOT BIT MATCHES "^wasm(32|64)$" OR NOT DLLLIB STREQUAL "dll" OR
   NOT DEBUGRELEASE MATCHES "^(release|debug)$" OR NOT WASM_BUILD_SCOPE MATCHES "^(only|librely|same)$")
    message(FATAL_ERROR "Expected wasm32|wasm64 dll debug|release only|librely|same")
endif()

get_filename_component(repo "${CMAKE_CURRENT_SOURCE_DIR}/../../.." REALPATH)
file(RELATIVE_PATH build_path "${repo}/src/temp/CookWx" "${CMAKE_CURRENT_BINARY_DIR}")
if(build_path MATCHES "^[.][.]" OR IS_ABSOLUTE "${build_path}")
    message(FATAL_ERROR "Use a build directory under src/temp/CookWx")
endif()
if(DEFINED ENV{CLOUD_REBUILD_PYTHON})
    set(Python3_EXECUTABLE "$ENV{CLOUD_REBUILD_PYTHON}")
endif()
find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
if(DEFINED ENV{CLOUD_REBUILD_SDK_ROOT} AND NOT "$ENV{CLOUD_REBUILD_SDK_ROOT}" STREQUAL "")
    set(sdk "$ENV{CLOUD_REBUILD_SDK_ROOT}")
elseif(BIT STREQUAL "wasm64")
    set(sdk "${repo}/lib/Wasm64SDK")
else()
    set(sdk "${repo}")
endif()
if(NOT WASM_BUILD_SCOPE STREQUAL "only")
    foreach(dependency NetPeer Account)
        execute_process(COMMAND "${CMAKE_COMMAND}" -E env "CLOUD_REBUILD_SDK_ROOT=${sdk}"
            "$ENV{CLOUD_REBUILD}" "${dependency}" "${BIT}" dll "${DEBUGRELEASE}" librely RESULT_VARIABLE status)
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "Could not build ${dependency} for ${BIT}")
        endif()
    endforeach()
endif()

# Use the SDK validator provided by the non-Windows Account build entry.
set(cook_sdk_driver [====[
def sdk_driver():
    import types
    entry = ROOT / 'src/Account/scripts/CMakeLists.txt'
    source = entry.read_text(encoding='utf-8')
    support = source.split('set(wasm_sdk_support [====[' + chr(10), 1)[1].split(chr(10) + ']' + '====])', 1)[0]
    driver = types.ModuleType('cook_wasm_sdk')
    driver.__file__ = str(entry)
    exec(compile(support, str(entry), 'exec'), driver.__dict__)
    return driver
]====])
set(metadata "${CMAKE_CURRENT_BINARY_DIR}/sdk.py")
file(WRITE "${metadata}" "${cook_sdk_driver}" [====[

import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
ROOT, sdk, target, work = map(Path, sys.argv[2:6])
bits, mode = int(sys.argv[6]), sys.argv[7]
driver = sdk_driver()
driver.ROOT, driver.SDK_ROOT = ROOT, sdk
if sys.argv[1] == 'locate':
    print(driver.locate_sdk(ROOT))
    sys.exit(0)

def identity():
    if (sdk / 'lib/WasmBuild.lock').exists():
        raise ValueError('Selected SDK is being rebuilt')
    driver.validate('NetInterface', bits, mode, linkage='lib')
    values = {name: driver.validate(name, bits, mode, linkage='dll') for name in ('NetPeer', 'Account')}
    if values['NetPeer'].get('entryAlias') != 'NetSender':
        raise ValueError('NetPeer SDK is missing the NetSender entry')
    return values

values = identity()
manifest = work / 'cook-sdk.json'
if sys.argv[1] == 'validate':
    manifest.write_text(json.dumps(values), encoding='utf-8')
    sys.exit(0)
allowed = [ROOT / 'src/temp', ROOT / 'src/NetGatewayTest/temp']
if (target != ROOT / 'src/CookWx/cache' and not any(path in target.resolve().parents for path in allowed)) or target.name != 'cache' or target.is_symlink() or (target.exists() and not target.is_dir()):
    raise ValueError('Invalid CookWx build cache: ' + str(target))
temporary = Path(tempfile.mkdtemp(prefix='publish-', dir=work))
stage, backup = temporary / 'cache', temporary / 'previous'
try:
    stage.mkdir()
    for name, data in values.items():
        for f in [name + 'API.js', *data.get('adapters', {})]:
            shutil.copy2(sdk / 'include' / name / f, stage / f)
        shutil.copy2(sdk / 'lib' / data['wasm'], stage / data['wasm'])
    shutil.copy2(sdk / 'include/Account/AccountProtocol.js', stage / 'AccountProtocol.js')
    (stage / 'NetSenderAPI.js').write_text("'use strict';" + chr(10) + "module.exports = require('./NetPeerAPI.js');", encoding='utf-8')
    for f in ('CookWire.js', 'CookWire.wasm'):
        shutil.copy2(work / f, stage / f)
    subprocess.run([sys.executable, '-B', ROOT / 'src/CookWx/scripts/pack_wasm.py',
                    driver.locate_sdk(ROOT), stage / 'CookWire.wasm',
                    *(stage / data['wasm'] for data in values.values())], check=True)
    if json.loads(manifest.read_text(encoding='utf-8')) != values or identity() != values:
        raise ValueError('SDK changed during CookWx build')
    if target.exists():
        os.replace(target, backup)
    try:
        os.replace(stage, target)
    except BaseException:
        if backup.exists():
            os.replace(backup, target)
        raise
    if backup.exists():
        shutil.rmtree(backup)
finally:
    if not backup.exists():
        shutil.rmtree(temporary)
]====])

if(NOT COOK_TEST_CACHE)
    set(COOK_TEST_CACHE "${repo}/src/CookWx/cache")
endif()
string(SUBSTRING "${BIT}" 4 -1 bits)
set(metadata_args "${repo}" "${sdk}" "${COOK_TEST_CACHE}" "${CMAKE_CURRENT_BINARY_DIR}" "${bits}" "${DEBUGRELEASE}")
execute_process(COMMAND "${Python3_EXECUTABLE}" -B "${metadata}" locate ${metadata_args}
    RESULT_VARIABLE status OUTPUT_VARIABLE emsdk OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "Could not locate the Emscripten SDK")
endif()
set(pre "${CMAKE_CURRENT_BINARY_DIR}/environment.js")
file(WRITE "${pre}" "var WebAssembly = Module['wasmApi'] || globalThis.WebAssembly;")
set(memory -sMEMORY64=0)
if(bits STREQUAL "64")
    set(memory -sMEMORY64=1 [=[-sSIGNATURE_CONVERSIONS=["cookMessageCreate:_p","cookMessageDestroy:_p","cookMessageClear:_p","cookMessageParse:_pp_","cookMessageEncode:_pp_p","cookMessageSetValue:_p___p_","cookMessageGetValue:_p__pp_p","cookMessageSetCode:_p_p_","cookMessageGetCode:_ppp_p","cookHashCreate:_p","cookHashUpdate:_pp_","cookHashFinish:_pp_","cookHashDestroy:_p"]]=])
endif()
set(optimization -Os)
set(suffix "")
if(DEBUGRELEASE STREQUAL "debug")
    set(optimization -O0)
    set(suffix d)
endif()
foreach(lib NetInterface NetChannel CEncodeDecode Compress ProtoMessageManager Variant CStringManager LockFreeHashMap LockFreeQueue)
    list(APPEND archives "${sdk}/lib/${lib}${suffix}.a")
endforeach()
add_custom_target(CookWx
    COMMAND "${Python3_EXECUTABLE}" -B "${metadata}" validate ${metadata_args}
    COMMAND "${CMAKE_COMMAND}" -E env "EMSDK=${emsdk}" "EM_CONFIG=${emsdk}/.emscripten"
        "${Python3_EXECUTABLE}" "${emsdk}/upstream/emscripten/em++.py" "${CMAKE_CURRENT_SOURCE_DIR}/CookWire.cpp"
        -o "${CMAKE_CURRENT_BINARY_DIR}/CookWire.js" ${optimization} -fexceptions -std=c++11
        -I "${sdk}/include/wasm" -I "${sdk}/include/protobuf-3.3.0" -I "${sdk}/include/mbedtls"
        [=[-DMBEDTLS_CONFIG_FILE="mbedtls/mbedtls_sdk_config.h"]=] --no-entry --pre-js "${pre}"
        -sMODULARIZE=1 -sENVIRONMENT=web -sEXPORT_NAME=createCookWire -sDISABLE_EXCEPTION_CATCHING=0
        -sFILESYSTEM=0 -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=4194304 -sMAXIMUM_MEMORY=33554432
        -sSTACK_SIZE=524288 [=[-sEXPORTED_FUNCTIONS=["_malloc","_free"]]=] ${memory} -Wl,--start-group
        ${archives} "${sdk}/lib/libprotobuf-lite.a" "${sdk}/lib/libmbedtls.a" "${sdk}/lib/libzstd.a" -Wl,--end-group
    COMMAND "${Python3_EXECUTABLE}" -B "${metadata}" publish ${metadata_args}
    VERBATIM)
