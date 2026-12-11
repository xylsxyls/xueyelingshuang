"""Prepare the source project's runtime cache before WeChat DevTools compiles it."""
from contextlib import contextmanager
import errno
import hashlib
import json
import os
from pathlib import Path
import platform
import subprocess
import sys
import time

PROJECT = Path(__file__).resolve().parents[1]
ROOT = PROJECT.parents[1]
WORK = ROOT / 'src/temp/CookWx'
MODULES = ('Account', 'NetPeer')


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


@contextmanager
def build_lock(path):
    # Closing the handle releases the lock even if DevTools cancels the command.
    with path.open('a+b') as handle:
        if os.name == 'nt':
            import msvcrt
            handle.seek(0)
            while True:
                try:
                    msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
                    break
                except OSError as error:
                    if error.errno != errno.EACCES:
                        raise
                    time.sleep(0.25)
        else:
            import fcntl
            fcntl.flock(handle, fcntl.LOCK_EX)
        yield


def target(cache):
    # Keep a debug/Memory64 cache explicitly prepared with a version script.
    try:
        data = json.loads((cache / 'NetPeerAPI.js').read_text(encoding='utf-8')
                          .rsplit('\n// SDK identity: ', 1)[1].splitlines()[0])
        bits, mode = data['bits'], data['configuration']
    except (OSError, ValueError, IndexError, KeyError, TypeError):
        bits, mode = 32, 'release'
    bits = int(os.environ.get('WASM_BIT') or bits)
    if bits not in (32, 64) or mode not in ('debug', 'release'):
        raise ValueError('Invalid CookWx Wasm target')
    return bits, mode


def sdk_entries(sdk):
    return [sdk / 'include' / name / (name + 'API.js') for name in MODULES]


def snapshot(cache, sdk, bits, mode):
    suffix = 'd' if mode == 'debug' else ''
    files = {path.name: digest(path) for path in cache.iterdir() if path.is_file()}
    required = {'AccountProtocol.js', 'NetSenderAPI.js', 'CookWire.js', 'CookWire.wasm.br'}
    for name in MODULES:
        required.update((name + 'API.js', name + suffix + '.wasm.br'))
    if not required.issubset(files):
        raise ValueError('CookWx runtime cache is incomplete')
    inputs = [PROJECT / 'scripts' / name for name in ('CookWire.cpp', 'rebuild_CookWx.py', 'pack_wasm.py', 'CMakeLists.txt')]
    return {'bits': bits, 'mode': mode, 'sdk': str(sdk), 'files': files,
            'inputs': [digest(path) for path in inputs + sdk_entries(sdk)]}


def prepare():
    cache = PROJECT / 'cache'
    WORK.mkdir(parents=True, exist_ok=True)
    with build_lock(WORK / 'devtools.lock'):
        bits, mode = target(cache)
        public = ROOT if bits == 32 else ROOT / 'lib/Wasm64SDK'
        sdk = Path(os.environ.get('CLOUD_REBUILD_SDK_ROOT') or public).resolve()
        if not os.environ.get('CLOUD_REBUILD_SDK_ROOT') and not all(p.is_file() for p in sdk_entries(public)):
            folder = 'devtools-sdk' if (bits, mode) == (32, 'release') else f'devtools-sdk-{bits}-{mode}'
            sdk = WORK / folder
            # A terminated CloudRebuild can leave its SDK locked. Leave it intact.
            attempt = 0
            while (sdk / 'lib/WasmBuild.lock').exists():
                attempt += 1
                sdk = WORK / f'{folder}-{attempt}'
        receipt = WORK / 'devtools-cache.json'
        try:
            if json.loads(receipt.read_text(encoding='utf-8')) == snapshot(cache, sdk, bits, mode):
                print('[CookWx] cache ready')
                return
        except (OSError, ValueError):
            pass

        executable = ('CloudRebuild1.2.exe' if os.name == 'nt' else
                      'CloudRebuild1.2_arm64' if platform.machine().lower() in ('aarch64', 'arm64') else 'CloudRebuild1.2')
        cloud = os.environ.get('CLOUD_REBUILD') or str(ROOT / 'common/CloudRebuild' / executable)
        env = dict(os.environ, CLOUD_REBUILD=cloud, CLOUD_REBUILD_PYTHON=sys.executable,
                   CLOUD_REBUILD_SDK_ROOT=str(sdk), XUEYELINGSHUANG=ROOT.as_posix() + '/')
        scopes = ['only', 'librely'] if all(p.is_file() for p in sdk_entries(sdk)) else ['librely']
        for scope in scopes:
            print(f'[CookWx] preparing wasm{bits} {mode} cache ({scope})', flush=True)
            result = subprocess.run([cloud, 'CookWx', f'wasm{bits}', 'dll', mode, scope], cwd=ROOT, env=env)
            if result.returncode == 0:
                break
            if scope == 'librely':
                result.check_returncode()
        state = snapshot(cache, sdk, bits, mode)
        pending = receipt.with_suffix('.tmp')
        pending.write_text(json.dumps(state), encoding='utf-8')
        os.replace(pending, receipt)
        print('[CookWx] cache generated')


if __name__ == '__main__':
    try:
        prepare()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit('[CookWx] cache preparation failed: ' + str(error))
