"""Exercise the single-file Windows installer using unmodified official archives."""
import argparse
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'src/DllTest/scripts'))
from rebuild_DllTest import resolve


def execute(args):
    output = args.output.resolve()
    if output.exists():
        raise ValueError('Choose a new output directory')
    output.mkdir(parents=True)
    shell = shutil.which('sh') or str(Path(os.environ['ProgramFiles']) / 'Git/bin/sh.exe')
    script = args.packages.resolve() / 'install_wasm_windows.sh'
    env = dict(os.environ, PYTHONUTF8='1')
    env['PATH'] = str(Path(sys.executable).parent) + os.pathsep + env.get('PATH', '')
    cases = []

    def configured_script(directory, target):
        directory.mkdir(parents=True, exist_ok=True)
        original = script.read_text(encoding='utf-8')
        declaration = "INSTALL_DIR='D:/BuildTools/WebAssembly'"
        if original.count(declaration) != 1:
            raise AssertionError('The installer must default to D:/BuildTools/WebAssembly')
        value = target.as_posix() if isinstance(target, Path) else target
        path = directory / script.name
        path.write_bytes(original.replace(declaration, 'INSTALL_DIR=' + shlex.quote(value), 1).encode('utf-8'))
        return path

    def check(case_id, installer, parameters, expected, text, process_env=None):
        result = subprocess.run([shell, str(installer)] + [str(value) for value in parameters], env=process_env or env,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, encoding='utf-8', errors='replace', timeout=900)
        (output / (case_id + '.log')).write_text(result.stdout, encoding='utf-8')
        passed = result.returncode == expected and text in result.stdout
        cases.append(dict(id=case_id, passed=passed, exitCode=result.returncode))
        print(case_id + ': ' + ('PASS' if passed else 'FAIL'), flush=True)
        if not passed:
            print(result.stdout, flush=True)
            raise AssertionError(case_id)
        return result.stdout

    check('WASM-INSTALL-001', script, [output / 'unused'], 2, 'Run without arguments')
    check('WASM-INSTALL-002', script, [output / 'unused', 'extra'], 2, 'Run without arguments')
    empty_script = configured_script(output / 'empty setting', '')
    check('WASM-INSTALL-003', empty_script, [], 2, 'INSTALL_DIR must not be empty')
    existing = output / 'existing'
    existing.mkdir()
    sentinel = existing / 'keep.txt'
    sentinel.write_text('unchanged')
    existing_script = configured_script(output / 'existing setting', existing)
    check('WASM-INSTALL-004', existing_script, [], 1, 'Destination already exists')
    if sentinel.read_text() != 'unchanged':
        raise AssertionError('An existing installation was modified')
    missing = output / 'missing packages'
    missing.mkdir()
    target = output / 'not installed'
    missing_script = configured_script(missing, target)
    check('WASM-INSTALL-005', missing_script, [], 1, 'Missing official package')
    if target.exists():
        raise AssertionError('Missing packages created a destination')
    (missing / 'emscripten-3.1.74-windows-x64.zip').write_bytes(b'broken official package')
    check('WASM-INSTALL-006', missing_script, [], 1, 'SHA256 mismatch')
    if target.exists():
        raise AssertionError('A corrupt package created a destination')
    installed_script = args.packages.resolve() / script.name
    if installed_script.read_bytes() != script.read_bytes():
        raise AssertionError('Delivered installer differs from source')
    installed = output / 'installation with spaces'
    fixture_script = configured_script(output / 'local official packages', installed)
    for name in ('emscripten-3.1.74-windows-x64.zip', 'cmake-3.31.6-windows-x86_64.zip', 'node-v24.0.0-win-x64.zip'):
        try:
            os.link(args.packages / name, fixture_script.parent / name)
        except OSError:
            shutil.copy2(args.packages / name, fixture_script.parent / name)
    check('WASM-INSTALL-007', fixture_script, [], 0, '[wasm-install] PASS:')
    tracked = [installed / 'installation.json', installed / 'emsdk-3.1.74/.emscripten']
    unchanged = [path.read_bytes() for path in tracked]
    check('WASM-INSTALL-010', fixture_script, [], 0, 'Already installed:')
    if [path.read_bytes() for path in tracked] != unchanged:
        raise AssertionError('Repeated installation changed configuration or metadata')
    stale = output / 'stale python commands'
    stale.mkdir()
    for name in ('py', 'python', 'python3'):
        shim = stale / name
        shim.write_text('#!/bin/sh\nexit 1\n', encoding='utf-8')
        shim.chmod(0o755)
    stale_env = dict(env, PATH=str(stale) + os.pathsep + env['PATH'])
    recovered = check('WASM-INSTALL-012', fixture_script, [], 0, 'Using registered Python:', stale_env)
    if 'Already installed:' not in recovered:
        raise AssertionError('Registered Python did not finish the installer')
    incomplete = output / 'incomplete managed installation'
    incomplete.mkdir()
    metadata = incomplete / 'installation.json'
    metadata.write_text(json.dumps({'owner': 'CloudRebuild Wasm toolchain'}), encoding='utf-8')
    original_metadata = metadata.read_bytes()
    partial_script = configured_script(output / 'partial setting', incomplete)
    check('WASM-INSTALL-011', partial_script, [], 1, 'Existing installation is incomplete')
    if metadata.read_bytes() != original_metadata:
        raise AssertionError('Incomplete installation was overwritten')
    before = dict(os.environ)
    names = ('EMSDK', 'EM_CONFIG', 'CMAKE_COMMAND', 'WASM_MAKE_PROGRAM', 'CLOUD_WASM_HOME')
    saved = {name: os.environ.get(name) for name in names}
    try:
        for name in names:
            os.environ.pop(name, None)
        os.environ['CLOUD_WASM_HOME'] = str(installed)
        tools = resolve(ROOT)
    finally:
        for name, value in saved.items():
            if value is None:
                os.environ.pop(name, None)
            else:
                os.environ[name] = value
    if os.environ != before or Path(tools['sdk']).parent != installed:
        raise AssertionError('Tool selection leaked or selected another installation')
    source = output / 'cmake source'
    source.mkdir()
    preamble = 'set(WASM_MEMORY64 0)\nif(BIT MATCHES "64$")\n    set(WASM_MEMORY64 1)\n    set(CMAKE_C_FLAGS_INIT "-sMEMORY64=1")\n    set(CMAKE_CXX_FLAGS_INIT "-sMEMORY64=1")\nendif()\nif(CMAKE_HOST_WIN32 AND "${CMAKE_TOOLCHAIN_FILE}" MATCHES "[ \\t]")\n    set_property(GLOBAL PROPERTY RULE_LAUNCH_COMPILE "cmd.exe /d /c call")\n    set_property(GLOBAL PROPERTY RULE_LAUNCH_LINK "cmd.exe /d /c call")\nendif()'
    (source / 'CMakeLists.txt').write_text('cmake_minimum_required(VERSION 3.13)\n' + preamble + '\nproject(InstallProbe C CXX)\nadd_library(probe_library STATIC library.cpp)\nadd_executable(probe probe.cpp)\ntarget_link_libraries(probe PRIVATE probe_library)\n', encoding='utf-8')
    (source / 'library.cpp').write_text('unsigned pointer_bytes() { return sizeof(void*); }\n', encoding='utf-8')
    (source / 'probe.cpp').write_text('#include <iostream>\n#include <string>\nunsigned pointer_bytes();\nint main() { std::cout << std::string("pointer_bytes=") << pointer_bytes() << "\\n"; return 0; }\n', encoding='utf-8')
    for bits in (32, 64):
        case_id = 'WASM-INSTALL-' + ('008' if bits == 32 else '009')
        build = output / ('cmake-build-' + str(bits))
        command = [tools['cmake'], '-S', str(source), '-B', str(build), '-G', 'NMake Makefiles',
                   '-DCMAKE_MAKE_PROGRAM=' + tools['make'], '-DCMAKE_TOOLCHAIN_FILE=' + str(tools['toolchain']),
                   '-DBIT=' + str(bits)]
        with (output / (case_id + '.log')).open('w', encoding='utf-8') as log:
            for operation in (command, [tools['cmake'], '--build', str(build)]):
                subprocess.run(operation, env=tools['env'], stdout=log, stderr=subprocess.STDOUT, check=True, timeout=300)
            result = subprocess.check_output([str(installed / 'node/node.exe'), str(build / 'probe.js')],
                                             env=tools['env'], encoding='utf-8', timeout=30).strip()
            log.write(result + '\n')
        if result != 'pointer_bytes=' + str(bits // 8):
            raise AssertionError('CMake compiled the wrong ABI')
        cases.append(dict(id=case_id, passed=True, bits=bits))
        print(case_id + ': PASS', flush=True)
    report = dict(passed=len(cases), total=len(cases), cases=cases, installation=str(installed),
                  compiler=tools['compiler'], officialPackages=str(args.packages.resolve()))
    (output / 'result.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
    print('PASS %d/%d' % (len(cases), len(cases)), flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--packages', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    try:
        execute(parser.parse_args())
    except (ValueError, OSError, AssertionError, subprocess.SubprocessError) as error:
        print('FAILED: ' + str(error), file=sys.stderr)
        sys.exit(1)