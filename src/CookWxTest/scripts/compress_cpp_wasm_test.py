"""Exercise the public C++ Compress SDK on wasm32, Memory64 and native VS2013."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import types
sys.dont_write_bytecode = True

ROOT = Path(__file__).resolve().parents[3]
if os.name == 'nt':
    sys.path.insert(0, str(ROOT / 'src/Compress/scripts'))
    import rebuild_Compress as wasm_sdk
else:
    entry = ROOT / 'src/Compress/scripts/CMakeLists.txt'
    support = entry.read_text(encoding='utf-8').split('set(wasm_sdk_support [====[\n', 1)[1].split('\n]====])', 1)[0]
    wasm_sdk = types.ModuleType('cmake_compress_sdk')
    wasm_sdk.__file__ = str(entry)
    exec(compile(support, str(entry), 'exec'), wasm_sdk.__dict__)
managed_home = wasm_sdk.managed_home


def resolve(root):
    installation = wasm_sdk.locate_sdk(root)
    home = managed_home(root)
    cmake = os.environ.get('CMAKE_COMMAND') or shutil.which('cmake')
    if not cmake:
        cmake = home / 'cmake/bin' / ('cmake.exe' if os.name == 'nt' else 'cmake')
    if os.name == 'nt':
        vc_tools = os.environ.get('VS120COMNTOOLS')
        if not vc_tools:
            raise ValueError('VS2013 tools are required for the native caller test')
        make = Path(vc_tools).resolve().parents[1] / 'VC/bin/nmake.exe'
    else:
        make = shutil.which('make')
    return dict(sdk=installation, env=dict(os.environ, EMSDK=str(installation),
        EM_CONFIG=str(installation / '.emscripten'), EMSDK_PYTHON=sys.executable),
        cmake=cmake, make=os.environ.get('WASM_MAKE_PROGRAM') or make,
        toolchain=installation / 'upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    output = args.output.resolve()
    if output.exists() or (ROOT / 'src/temp').resolve() not in output.parents:
        raise ValueError('Use a fresh owned directory under src/temp')
    output.mkdir(parents=True)
    tools = resolve(ROOT)
    node = managed_home(ROOT) / 'node' / ('node.exe' if os.name == 'nt' else 'bin/node')
    if not node.is_file(): node = shutil.which('node')
    if not node: raise ValueError('Node 24 or later is required for the Memory64 test')
    sdk = output / 'sdk'
    wasm_sdk.SDK_ROOT = sdk
    cloud = os.environ.get('CLOUD_REBUILD') or str(ROOT / 'common/CloudRebuild' / ('CloudRebuild1.2.exe' if os.name == 'nt' else 'CloudRebuild1.2'))
    env = dict(tools['env'], CLOUD_REBUILD_SDK_ROOT=str(sdk), CLOUD_REBUILD=cloud, CLOUD_REBUILD_PYTHON=sys.executable, WASM_BUILD_ROOT=str(ROOT / 'src/temp/Compress' / output.name / 'sdk-build'))
    results = []
    def run(name, command):
        completed = subprocess.run([str(arg) for arg in command], env=env,
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300)
        (output / (name + '.log')).write_bytes(completed.stdout)
        if completed.returncode: raise RuntimeError(name + ': failed; see log')
        return completed.stdout.decode('utf-8', errors='replace')
    source = ROOT / 'src/CookWxTest/scripts/CompressCppWasmTest.cpp'
    def build_sdk(name, bits, mode):
        if os.name == 'nt':
            run(name, [sys.executable, ROOT / 'src/Compress/scripts/rebuild_Compress.py', 'wasm' + str(bits), 'lib', mode, 'same'])
        else:
            build = ROOT / 'src/temp/Compress' / output.name / name
            run(name + '-configure', [tools['cmake'], '-S', ROOT / 'src/Compress/scripts', '-B', build,
                '-DCMAKE_TOOLCHAIN_FILE=' + str(tools['toolchain']), '-DBIT=wasm' + str(bits), '-DDLLLIB=lib',
                '-DDEBUGRELEASE=' + mode, '-DWASM_BUILD_SCOPE=same', '-DWASM_SDK_PUBLISH=ON'])
            run(name + '-build', [tools['cmake'], '--build', build, '--target', 'Compress'])
    for bits in (32, 64):
        for mode in ('debug', 'release'):
            name = str(bits) + '-' + mode
            build_sdk(name + '-sdk', bits, mode)
            data = wasm_sdk.validate('Compress', bits, mode)
            binary = output / (name + '.js')
            vendor = sdk / 'lib/libzstd.a'
            run(name + '-link', [tools['sdk'] / 'upstream/emscripten/em++.bat' if os.name == 'nt' else tools['sdk'] / 'upstream/emscripten/em++',
                source, sdk / 'lib' / data['archive'], vendor, '-I' + str(sdk / 'include/wasm'), '-std=c++11',
                '-DSTATIC_LIB', '-DCOMPRESS_NO_AUTOLINK', '-fexceptions', '-sMEMORY64=' + str(int(bits == 64)),
                '-sENVIRONMENT=node', '-sEXIT_RUNTIME=1', '-o', binary])
            report = json.loads(run(name + '-run', [node, binary]).strip().splitlines()[-1])
            assert report['bits'] == bits and report['checks'] > 250
            results.append(dict(target=name, **report))
        # Check the existing CMake target name without compiling gateway code.
        consumer = output / ('cpp-caller-' + str(bits))
        consumer.mkdir()
        cmake_text = '''cmake_minimum_required(VERSION 3.13)
{preamble}
project(CompressCaller C CXX)
add_subdirectory("{scripts}" "{library_build}")
add_executable(Caller "{source}")
target_include_directories(Caller PRIVATE "{headers}")
target_link_libraries(Caller PRIVATE CompressWasmCore)
target_compile_options(Caller PRIVATE -fexceptions -sMEMORY64={memory64})
target_link_options(Caller PRIVATE -fexceptions -sMEMORY64={memory64} -sENVIRONMENT=node -sEXIT_RUNTIME=1)
'''.format(preamble='set(WASM_MEMORY64 0)\nif(BIT MATCHES "64$")\n    set(WASM_MEMORY64 1)\n    set(CMAKE_C_FLAGS_INIT "-sMEMORY64=1")\n    set(CMAKE_CXX_FLAGS_INIT "-sMEMORY64=1")\nendif()\nif(CMAKE_HOST_WIN32 AND "${CMAKE_TOOLCHAIN_FILE}" MATCHES "[ \\t]")\n    set_property(GLOBAL PROPERTY RULE_LAUNCH_COMPILE "cmd.exe /d /c call")\n    set_property(GLOBAL PROPERTY RULE_LAUNCH_LINK "cmd.exe /d /c call")\nendif()',
           scripts=(ROOT / 'src/Compress/scripts').as_posix(), source=source.as_posix(),
           headers=(sdk / 'include/wasm').as_posix(), memory64=int(bits == 64),
           library_build=(ROOT / 'src/temp/Compress' / output.name / ('cpp-caller-' + str(bits))).as_posix())
        (consumer / 'CMakeLists.txt').write_text(cmake_text, encoding='utf-8')
        run(str(bits) + '-caller-configure', [tools['cmake'], '-S', consumer, '-B', consumer / 'build',
            '-DCMAKE_TOOLCHAIN_FILE=' + str(tools['toolchain']), '-DBIT=wasm' + str(bits), '-DDLLLIB=lib',
            '-DDEBUGRELEASE=release', '-DCMAKE_BUILD_TYPE=Release', '-G', 'NMake Makefiles' if os.name == 'nt' else 'Unix Makefiles',
            '-DCMAKE_MAKE_PROGRAM=' + str(tools['make'])])
        run(str(bits) + '-caller-build', [tools['cmake'], '--build', consumer / 'build', '--target', 'Caller'])
        report = json.loads(run(str(bits) + '-caller-run', [node, consumer / 'build/Caller.js']).strip().splitlines()[-1])
        assert report['bits'] == bits and report['checks'] > 250
        results.append(dict(target=str(bits) + '-CMake-Cpp-caller', **report))
    if os.name == 'nt':
        vcvars = Path(tools['make']).parent.parent / 'vcvarsall.bat'
        setup = subprocess.check_output('cmd.exe /d /c call "' + str(vcvars) + '" amd64 >nul && set',
                                        env=env, stderr=subprocess.STDOUT).decode('utf-8', errors='replace')
        for line in setup.splitlines():
            key, separator, value = line.partition('=')
            if separator and key: env[key] = value
        native = output / 'native'
        native.mkdir()
        # VS2013原生库使用正式CompressTest入口与同一before准备的SDK。
        run('native-compress-sdk', [cloud, 'Compress', '64', 'lib', 'release', 'only'])
        run('native-platform-test-sdk', [cloud, 'PlatformTest', '64', 'lib', 'release', 'only'])
        run('native-configure', [tools['cmake'], '-S', ROOT / 'src/CompressTest/CompressTest',
            '-B', native / 'build', '-G', 'NMake Makefiles', '-DSDK_ROOT=' + str(sdk),
            '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_MAKE_PROGRAM=' + str(tools['make'])])
        run('native-build', [tools['cmake'], '--build', native / 'build', '--config', 'Release', '--target', 'CompressTest'])
        report = json.loads(run('native-run', [native / 'build/CompressTest.exe']).strip().splitlines()[-1])
        assert report['bits'] == 64 and report['checks'] > 250
        results.append(dict(target='VS2013-x64-release', **report))
    result = dict(cases=results, passCount=len(results), gatewayRebuilt=False, wechatTested=False)
    (output / 'result.json').write_text(json.dumps(result, indent=2), encoding='utf-8')
    print(json.dumps(result))


if __name__ == '__main__':
    main()