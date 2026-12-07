"""Verify independent Compress builds and SDK rollback in an owned repository."""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import types
sys.dont_write_bytecode = True

ROOT = Path(__file__).resolve().parents[3]


def fingerprints(sdk):
    return {str(path.relative_to(sdk)): hashlib.sha256(path.read_bytes()).hexdigest()
            for parent in ('include', 'lib') for path in (sdk / parent).rglob('*') if path.is_file()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cloud', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    output = args.output.resolve()
    if output.exists() or (ROOT / 'src/temp').resolve() not in output.parents:
        raise ValueError('Use a fresh owned output directory under src/temp')
    output.mkdir(parents=True)
    fixture = output / 'repository'
    for directory in ['src/Compress/scripts', 'src/Compress/Compress/src', 'tools/zstandard/include', 'tools/zstandard/lib/wasm']:
        shutil.copytree(ROOT / directory, fixture / directory,
                        ignore=shutil.ignore_patterns('__pycache__', '*.log', '@AutomationLog.txt'))
    shutil.copy2(ROOT / 'tools/thirdparty.sh', fixture / 'tools/thirdparty.sh')
    sdk = fixture / 'SDK with spaces'
    env = dict(os.environ, XUEYELINGSHUANG=str(fixture), CLOUD_REBUILD_PYTHON=sys.executable,
               CLOUD_REBUILD_SDK_ROOT=str(sdk), WASM_BUILD_ROOT=str(fixture / 'src/temp/Compress/build'),
               **({'CMAKE_COMMAND': str(output / 'must-not-use-cmake.exe')} if os.name == 'nt' else {}))
    cases = []

    def run(name, arguments, code=0, environment=env):
        result = subprocess.run([str(args.cloud.resolve())] + arguments, env=environment,
                                stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300)
        (output / (name + '.log')).write_bytes(result.stdout)
        if result.returncode != code:
            raise AssertionError(name + ': exit ' + str(result.returncode) + '\n' + result.stdout.decode('utf-8', errors='replace')[-4000:])
        assert not (sdk / 'lib/WasmBuild.lock').exists(), name + ': leaked lock'
        cases.append(dict(name=name, exitCode=result.returncode))

    for target in ['wasm32', 'wasm64']:
        run('fresh-' + target, ['Compress', target, 'lib', 'release', 'same'])
        assert (sdk / 'lib/Compress.a').read_bytes().startswith(b'!<arch>\n')
        assert (sdk / 'include/wasm/Compress/CompressAPI.h').is_file()
        assert (sdk / 'include/zstandard/zstd.h').is_file()
        assert not list((sdk / 'include/Compress').glob('*.h'))
        assert not list((sdk / 'include/Compress').glob('*.js'))
    before = fingerprints(sdk)
    for name, arguments in [('old-syntax', ['Compress', '32', 'wasm', 'release', 'same']),
                            ('invalid-bit', ['Compress', 'wasm128', 'lib', 'release', 'same']),
                            ('invalid-mode', ['Compress', 'wasm64', 'lib', 'relase', 'same']),
                            ('invalid-scope', ['Compress', 'wasm64', 'lib', 'release', 'wrong'])]:
        run(name, arguments, 2)
        assert fingerprints(sdk) == before
    run('missing-compiler', ['Compress', 'wasm64', 'lib', 'release', 'only'], 1,
        dict(env, EMSDK=str(output / 'missing-compiler')))
    assert fingerprints(sdk) == before
    broken = fixture / 'src/Compress/Compress/src/Broken.cpp'
    broken.write_text('#error intentional compile failure\n')
    try:
        run('compile-rollback', ['Compress', 'wasm64', 'lib', 'release', 'same'], 1)
        assert fingerprints(sdk) == before
    finally:
        broken.unlink()
    archive = sdk / 'lib/libzstd.a'
    payload = archive.read_bytes()
    archive.unlink()
    try:
        run('only-restores-missing-vendor', ['Compress', 'wasm64', 'lib', 'release', 'only'])
        assert archive.read_bytes() == payload
    finally:
        archive.write_bytes(payload)
    # only仍执行本库before；缺失tools中的归档时必须失败并保留已有SDK。
    wasm_archives = fixture / 'tools/zstandard/lib/wasm/static'
    vendor = wasm_archives / 'x64/release/libzstd.a'
    original = vendor.read_bytes()
    before = fingerprints(sdk)
    vendor.unlink()
    try:
        run('missing-vendor-rollback', ['Compress', 'wasm64', 'lib', 'release', 'only'], 1)
        assert fingerprints(sdk) == before
    finally:
        vendor.write_bytes(original)

    if os.name == 'nt':
        spec = importlib.util.spec_from_file_location('contract_sdk', fixture / 'src/Compress/scripts/rebuild_Compress.py')
        reader = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(reader)
    else:
        entry = fixture / 'src/Compress/scripts/CMakeLists.txt'
        support = entry.read_text(encoding='utf-8').split('set(wasm_sdk_support [====[\n', 1)[1].split('\n]====])', 1)[0]
        reader = types.ModuleType('contract_sdk')
        reader.__file__ = str(entry)
        exec(compile(support, str(entry), 'exec'), reader.__dict__)
    reader.SDK_ROOT = sdk
    reader.validate('Compress', 64, 'release', linkage='lib')

    def invalid(name, operation):
        try:
            operation()
        except ValueError:
            cases.append(dict(name=name, rejected=True))
        else:
            raise AssertionError(name + ': accepted invalid SDK')

    invalid('sdk-target', lambda: reader.validate('Compress', 32, 'release'))
    invalid('sdk-configuration', lambda: reader.validate('Compress', 64, 'debug'))
    artifact = sdk / 'lib/Compress.a'
    valid = artifact.read_bytes()
    artifact.write_bytes((wasm_archives / 'x86/release/libzstd.a').read_bytes())
    try:
        invalid('sdk-archive-abi', lambda: reader.validate('Compress', 64, 'release'))
    finally:
        artifact.write_bytes(valid)
    invalid('archive-truncated', lambda: reader.archive_bits(valid[:-1]))
    invalid('archive-mixed-abi', lambda: reader.archive_bits(valid + (wasm_archives / 'x86/release/libzstd.a').read_bytes()[8:]))
    metadata = sdk / 'include/Compress/CompressWasmSDK.json'
    saved = fingerprints(sdk)
    original_validate = reader.validate
    def reject_publication(*unused):
        raise ValueError('injected validation failure')
    reader.validate = reject_publication
    try:
        invalid('publication-rollback', lambda: reader.commit_sdk('Compress', {metadata: b'bad metadata', artifact: None}, 64, 'release'))
    finally:
        reader.validate = original_validate
    assert fingerprints(sdk) == saved
    assert not list(sdk.rglob('*.wasm-publishing'))
    assert not (fixture / 'src/CloudRebuild').exists()
    result = dict(cases=cases, passCount=len(cases), sourceSdkUntouched=True, businessFunctionsExecuted=False)
    (output / 'result.json').write_text(json.dumps(result, indent=2), encoding='utf-8')
    print(json.dumps(result), flush=True)


if __name__ == '__main__':
    main()