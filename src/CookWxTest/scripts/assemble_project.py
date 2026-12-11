"""Assemble an isolated CookWx test project from the selected SDK."""
import argparse
import json
import os
import subprocess
from pathlib import Path
import shutil
import sys
import tempfile
import uuid

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[3]
SOURCE = ROOT / 'src/CookWx'
if os.name == 'nt':
    sys.path.insert(0, str(SOURCE / 'scripts'))
    from rebuild_CookWx import copy_sdk, replace_directory, sdk_driver
else:
    replace_directory = os.replace
    cmake_source = (SOURCE / 'scripts/CMakeLists.txt').read_text(encoding='utf-8')
    sdk_support = cmake_source.split('set(cook_sdk_driver [====[' + chr(10), 1)[1].split(chr(10) + ']====])', 1)[0]
    exec(compile(sdk_support, str(SOURCE / 'scripts/CMakeLists.txt'), 'exec'))

    def copy_sdk(driver, sdk_root, output, bit, mode, identities):
        temporary = ROOT / 'src/temp/CookWx'
        temporary.mkdir(parents=True, exist_ok=True)
        cmake = os.environ.get('CMAKE_COMMAND') or 'cmake'
        env = dict(os.environ, CLOUD_REBUILD_SDK_ROOT=str(sdk_root), CLOUD_REBUILD_PYTHON=sys.executable)
        with tempfile.TemporaryDirectory(dir=temporary) as build:
            subprocess.run([cmake, '-S', str(SOURCE / 'scripts'), '-B', build, '-DBIT=wasm' + str(bit),
                            '-DDLLLIB=dll', '-DDEBUGRELEASE=' + mode, '-DWASM_BUILD_SCOPE=only',
                            '-DCOOK_TEST_CACHE=' + str(output)], env=env, check=True)
            subprocess.run([cmake, '--build', build, '--target', 'CookWx'], env=env, check=True)

RUNTIME_SUFFIXES = {'.js', '.json', '.wxml', '.wxss', '.wxs', '.png', '.jpg', '.jpeg', '.svg', '.gif', '.webp', '.ttf', '.mp3', '.wav'}


def assemble(destination, mode='release', bit=32, address=None, port=None, protocol=3, ca=None, hostname='localhost', product=100, sdk_root=None):
    destination = Path(destination).resolve()
    # Never overwrite source, SDK, repository root or an unrelated project.
    if SOURCE == destination or SOURCE in destination.parents or destination in SOURCE.parents:
        raise ValueError('Assembly destination must be outside src/CookWx')
    allowed = (ROOT / 'src/temp', ROOT / 'src/NetGatewayTest/temp')
    if not any(parent in destination.parents for parent in allowed):
        raise ValueError('Destination must be an owned build/test project under src/temp or src/NetGatewayTest/temp; production uses src/CookWx directly')
    if destination.exists():
        marker = destination / 'network/connectionConfig.js'
        if not marker.is_file() or 'cookWxAssemblyVersion' not in marker.read_text(encoding='utf-8'):
            raise ValueError('Refusing to replace a project without CookWx assembly ownership: ' + str(destination))
    if bit not in (32, 64):
        raise ValueError('Expected a wasm32 or Memory64 SDK target')
    sdk_root = Path(sdk_root).resolve() if sdk_root else ROOT
    if (sdk_root / 'lib/WasmBuild.lock').exists():
        raise ValueError('Public Wasm SDK is being built; assemble after the build finishes')
    driver = sdk_driver()
    driver.ROOT = ROOT
    driver.SDK_ROOT = sdk_root
    identities = {library: driver.validate(library, bit, mode, linkage='dll') for library in ('Account', 'NetPeer')}
    network_entry = sdk_root / 'include/NetSender/NetSenderAPI.js'
    if identities['NetPeer'].get('entryAlias') != 'NetSender' or not network_entry.is_file():
        raise ValueError('Rebuild NetPeer to prepare the unified NetSender entry before assembly')
    settings_text = (SOURCE / 'network/connectionConfig.js').read_text(encoding='utf-8')
    settings = json.loads(settings_text.split('Object.freeze(', 1)[1].rsplit(')', 1)[0].strip().rstrip(';'))
    settings.update(protocol=protocol, product=product, serviceId=product, cookWxAssemblyVersion=1,
                    wasmBits=bit, configuration=mode)
    if address is not None: settings['address'] = address
    if port is not None: settings['port'] = port
    if not isinstance(settings['port'], int) or not 1024 <= settings['port'] <= 65535:
        raise ValueError('Invalid gateway port')
    if protocol != 3 or ca:
        raise ValueError('The complete NetPeer application uses protocol 3 with its fixed trust root; omit --ca')
    destination.parent.mkdir(parents=True, exist_ok=True)
    stage = destination.parent / (destination.name + '-staging-' + uuid.uuid4().hex)
    stage.mkdir()
    backup = None
    try:
        for file in SOURCE.rglob('*'):
            relative = file.relative_to(SOURCE)
            if not file.is_file() or relative.parts[0] in ('scripts', 'cache') or file.name == 'project.private.config.json': continue
            if file.suffix.lower() not in RUNTIME_SUFFIXES: continue
            if file.is_symlink(): raise ValueError('Do not assemble symlink sources: ' + str(file))
            target = stage / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(str(file), str(target))
        # The test copy receives its own SDK below and has no source build scripts.
        project_config = stage / 'project.config.json'
        config = json.loads(project_config.read_text(encoding='utf-8'))
        config.get('scripts', {}).pop('beforeCompile', None)
        project_config.write_text(json.dumps(config, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
        (stage / 'cache').mkdir()
        copy_sdk(driver, sdk_root, stage / 'cache', bit, mode, identities)
        settings['accountWasmSha256'] = identities['Account']['wasmSha256']
        settings['wasmSha256'] = identities['NetPeer']['wasmSha256']
        (stage / 'network/connectionConfig.js').write_bytes(("'use strict'\n// Generated by assemble_project.py for an isolated test project. Public routing and SDK identity only.\nmodule.exports = Object.freeze(" + json.dumps(settings, indent=2) + ')').encode('utf-8'))
        if (sdk_root / 'lib/WasmBuild.lock').exists():
            raise ValueError('SDK build started during assembly; previous project retained')
        for library, data in identities.items():
            if driver.validate(library, bit, mode, linkage='dll') != data:
                raise ValueError('SDK changed during assembly; previous project retained')
        if destination.exists():
            backup = Path(tempfile.mkdtemp(prefix=destination.name + '-backup-', dir=str(destination.parent)))
            backup.rmdir()
            replace_directory(destination, backup)
        try:
            replace_directory(stage, destination)
        except BaseException:
            if backup: replace_directory(backup, destination)
            raise
        if backup: shutil.rmtree(str(backup))
    finally:
        if stage.exists(): shutil.rmtree(str(stage))
    print('CookWx assembled: ' + str(destination) + ' (wasm' + str(bit) + ', ' + mode + ')')
    return destination


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', required=True, type=Path, help='Destination for the isolated test project')
    parser.add_argument('--configuration', choices=('debug', 'release'), default='release')
    parser.add_argument('--bits', type=int, choices=(32, 64), default=32)
    parser.add_argument('--address')
    parser.add_argument('--port', type=int)
    parser.add_argument('--protocol', type=int, choices=(2, 3), default=3)
    parser.add_argument('--ca', type=Path)
    parser.add_argument('--hostname', default='localhost')
    parser.add_argument('--product', type=int, default=100)
    parser.add_argument('--sdk-root', type=Path, help='Public or isolated SDK include/lib directory')
    parser.add_argument('--wasm-js', type=Path, help='Compatibility argument; must name the selected public NetPeerAPI.js')
    parser.add_argument('--account-js', type=Path, help='Compatibility argument; must name the public AccountAPI.js')
    args = parser.parse_args()
    if args.sdk_root is None:
        args.sdk_root = ROOT if args.bits == 32 else ROOT / 'lib/Wasm64SDK'
    try:
        for value, library in [(args.wasm_js, 'NetPeer'), (args.account_js, 'Account')]:
            if value is not None and value.resolve() != (args.sdk_root / 'include' / library / (library + 'API.js')).resolve():
                raise ValueError('Select SDKs through CloudRebuild; assembly accepts the public ' + library + 'API.js only')
        assemble(args.output, args.configuration, args.bits, args.address, args.port, args.protocol, args.ca, args.hostname, args.product, args.sdk_root)
        return 0
    except (ValueError, OSError, KeyError) as error:
        print('CookWx assembly FAILED: ' + str(error), file=sys.stderr)
        return 1


if __name__ == '__main__':
    sys.exit(main())
