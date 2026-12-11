"""CloudRebuild entry for the CookWx Wasm dependencies and application bridge."""
import argparse
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import uuid

CLOUD_REBUILD_WASM_ENTRY = True
sys.dont_write_bytecode = True

ROOT = Path(__file__).resolve().parents[3]
SOURCE = ROOT / 'src/CookWx'


def replace_directory(source, destination):
    """Keep atomic publication; briefly tolerate Windows directory sharing locks."""
    for attempt in range(6):
        try:
            os.replace(str(source), str(destination))
            return
        except PermissionError as error:
            if os.name != 'nt' or getattr(error, 'winerror', None) not in (5, 32, 33) or attempt == 5:
                raise
            time.sleep(0.05 * (attempt + 1))


def sdk_driver():
    spec = importlib.util.spec_from_file_location('cook_wasm_sdk', str(ROOT / 'src/Account/scripts/rebuild_Account.py'))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def build_wire(driver, sdk_root, output, bit, mode):
    """Link Cook's bounded protobuf and hash adapter to the selected public static SDK."""
    driver.validate('NetInterface', bit, mode, linkage='lib')
    suffix = 'd' if mode == 'debug' else ''
    installation = driver.locate_sdk(ROOT)
    include = sdk_root / 'include'
    library = sdk_root / 'lib'
    inputs = ['NetInterface', 'NetChannel', 'CEncodeDecode', 'Compress', 'ProtoMessageManager',
              'Variant', 'CStringManager', 'LockFreeHashMap', 'LockFreeQueue']
    temporary = ROOT / 'src/temp/CookWx'
    temporary.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=temporary) as work:
        pre = Path(work) / 'environment.js'
        pre.write_text("var WebAssembly = Module['wasmApi'] || globalThis.WebAssembly;", encoding='utf-8')
        signatures = ['cookMessageCreate:_p', 'cookMessageDestroy:_p', 'cookMessageClear:_p',
                      'cookMessageParse:_pp_', 'cookMessageEncode:_pp_p', 'cookMessageSetValue:_p___p_',
                      'cookMessageGetValue:_p__pp_p', 'cookMessageSetCode:_p_p_', 'cookMessageGetCode:_ppp_p',
                      'cookHashCreate:_p', 'cookHashUpdate:_pp_', 'cookHashFinish:_pp_', 'cookHashDestroy:_p']
        command = [sys.executable, installation / 'upstream/emscripten/em++.py',
                   SOURCE / 'scripts/CookWire.cpp', '-o', output / 'CookWire.js',
                   '-O0' if mode == 'debug' else '-Os', '-fexceptions', '-std=c++11',
                   '-I', include / 'wasm', '-I', include / 'protobuf-3.3.0', '-I', include / 'mbedtls',
                   '-DMBEDTLS_CONFIG_FILE="mbedtls/mbedtls_sdk_config.h"', '--no-entry', '--pre-js', pre,
                   '-sMODULARIZE=1', '-sENVIRONMENT=web', '-sEXPORT_NAME=createCookWire',
                   '-sDISABLE_EXCEPTION_CATCHING=0', '-sFILESYSTEM=0', '-sALLOW_MEMORY_GROWTH=1',
                   '-sINITIAL_MEMORY=4194304', '-sMAXIMUM_MEMORY=33554432', '-sSTACK_SIZE=524288',
                   '-sEXPORTED_FUNCTIONS=["_malloc","_free"]', '-sMEMORY64=' + str(int(bit == 64))]
        if bit == 64:
            command.append('-sSIGNATURE_CONVERSIONS=' + json.dumps(signatures))
        command += ['-Wl,--start-group'] + [library / (name + suffix + '.a') for name in inputs]
        command += [library / n for n in ('libprotobuf-lite.a', 'libmbedtls.a', 'libzstd.a')] + ['-Wl,--end-group']
        env = dict(os.environ, EM_CONFIG=str(installation / '.emscripten'), EMSDK=str(installation))
        subprocess.run(command, check=True, env=env)


def pack_modules(driver, output, identities):
    files = [output / identity['wasm'] for identity in identities.values()]
    subprocess.run([sys.executable, '-B', SOURCE / 'scripts/pack_wasm.py',
                    driver.locate_sdk(ROOT), output / 'CookWire.wasm', *files], check=True)


def copy_sdk(driver, sdk_root, output, bit, mode, identities):
    build_wire(driver, sdk_root, output, bit, mode)
    for name, identity in identities.items():
        public = sdk_root / 'include' / name
        for filename in [name + 'API.js', *identity.get('adapters', {})]:
            shutil.copy2(public / filename, output / filename)
        shutil.copy2(sdk_root / 'lib' / identity['wasm'], output / identity['wasm'])
    shutil.copy2(sdk_root / 'include/Account/AccountProtocol.js', output / 'AccountProtocol.js')
    (output / 'NetSenderAPI.js').write_text("'use strict';\nmodule.exports = require('./NetPeerAPI.js');", encoding='utf-8')
    if (sdk_root / 'lib/WasmBuild.lock').exists() or any(
            driver.validate(name, bit, mode, linkage='dll') != identity for name, identity in identities.items()):
        raise ValueError('SDK changed during preparation')
    pack_modules(driver, output, identities)


def prepare_sdk(mode='release', bit=32, sdk_root=None):
    sdk_root = Path(sdk_root or ROOT).resolve()
    driver = sdk_driver()
    driver.ROOT, driver.SDK_ROOT = ROOT, sdk_root
    if (sdk_root / 'lib/WasmBuild.lock').exists():
        raise ValueError('Wait for the selected SDK build to finish')
    identities = {name: driver.validate(name, bit, mode, linkage='dll') for name in ('Account', 'NetPeer')}
    if identities['NetPeer'].get('entryAlias') != 'NetSender':
        raise ValueError('Prepare the matching NetSender SDK first')
    target = SOURCE / 'cache'
    if target.is_symlink() or (target.exists() and not target.is_dir()):
        raise ValueError('Invalid CookWx build cache: ' + str(target))
    work = ROOT / 'src/temp/CookWx' / ('cache-' + uuid.uuid4().hex)
    work.mkdir(parents=True)
    staged, backup = work / 'staged-0', work / 'previous-0'
    keep_backup = False
    try:
        staged.mkdir()
        copy_sdk(driver, sdk_root, staged, bit, mode, identities)
        if target.exists():
            replace_directory(target, backup)
        try:
            replace_directory(staged, target)
        except BaseException:
            try:
                if backup.exists():
                    replace_directory(backup, target)
            except OSError as error:
                keep_backup = True
                raise OSError('SDK rollback failed; original directory retained at ' + str(backup)) from error
            raise
    finally:
        if not keep_backup:
            shutil.rmtree(work)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('target', choices=('wasm32', 'wasm64'))
    parser.add_argument('linkage', choices=('dll',))
    parser.add_argument('mode', choices=('debug', 'release'))
    parser.add_argument('scope', choices=('same', 'librely', 'only'))
    args = parser.parse_args()
    bits = int(args.target[4:])
    default = ROOT if bits == 32 else ROOT / 'lib/Wasm64SDK'
    sdk_root = Path(os.environ.get('CLOUD_REBUILD_SDK_ROOT') or default).resolve()
    if args.scope != 'only':
        env = dict(os.environ, CLOUD_REBUILD_SDK_ROOT=str(sdk_root))
        for library in ('NetPeer', 'Account'):
            subprocess.run([env['CLOUD_REBUILD'], library, args.target, 'dll', args.mode, 'librely'],
                           env=env, check=True)
    prepare_sdk(args.mode, bits, sdk_root)


if __name__ == '__main__':
    main()
