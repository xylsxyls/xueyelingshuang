#设置CMAKE最低版本
cmake_minimum_required(VERSION 3.15)

# 同一入口的脚本模式只发布头文件，不探测编译器或配置构建目标。
if(CMAKE_SCRIPT_MODE_FILE)
    # 成功归档或链接后发布本目标头文件。
    # 只删除本发布入口先前登记的旧头文件，保留 SDK 内其他文件。
    foreach(required SOURCE_DIR DESTINATION_DIR MACRO_HEADER)
        if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
            message(FATAL_ERROR "Missing header publication parameter: ${required}")
        endif()
    endforeach()
    file(GLOB headers "${SOURCE_DIR}/*.h" "${SOURCE_DIR}/*.hpp" "${SOURCE_DIR}/*.inl")
    if(NOT headers OR NOT EXISTS "${MACRO_HEADER}")
        message(FATAL_ERROR "Missing NetWork source headers")
    endif()
    file(MAKE_DIRECTORY "${DESTINATION_DIR}")
    set(manifest "${DESTINATION_DIR}/.NetWorkSdkHeaders.txt")
    set(names)
    foreach(header IN LISTS headers)
        get_filename_component(name "${header}" NAME)
        list(APPEND names "${name}")
    endforeach()
    if(EXISTS "${manifest}")
        file(STRINGS "${manifest}" previous)
        foreach(name IN LISTS previous)
            if(NOT name MATCHES "^[A-Za-z0-9_][A-Za-z0-9_.-]*\\.(h|hpp|inl)$")
                message(FATAL_ERROR "Invalid owned SDK header name: ${name}")
            endif()
            if(NOT name IN_LIST names)
                file(REMOVE "${DESTINATION_DIR}/${name}")
            endif()
        endforeach()
    endif()
    foreach(header IN LISTS headers)
        execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${header}" "${DESTINATION_DIR}"
            RESULT_VARIABLE result)
        if(NOT result EQUAL 0)
            message(FATAL_ERROR "Cannot publish NetWork header: ${header}")
        endif()
    endforeach()
    execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${MACRO_HEADER}"
        "${DESTINATION_DIR}/NetWorkMacro.h" RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "Cannot publish NetWork macro header")
    endif()
    string(REPLACE ";" "\n" names "${names}")
    file(WRITE "${manifest}" "${names}\n")
    return()
endif()
SET(CMAKE_CXX_STANDARD 11)

# Wasm: prepare dependencies, compile, then publish. Native CMake follows below.
if(BIT MATCHES "^wasm" OR DLLLIB STREQUAL "wasm" OR EMSCRIPTEN OR CMAKE_TOOLCHAIN_FILE MATCHES "Emscripten")
    cmake_minimum_required(VERSION 3.15)
    set(WASM_SDK_KIND static)
    set(WASM_SDK_LINKAGES lib dll)
    if(NOT DEFINED BIT)
        set(BIT wasm32)
    endif()
    if(BIT MATCHES "^wasm(32|64)$")
        set(wasm_bits "${CMAKE_MATCH_1}")
    elseif(EMSCRIPTEN AND BIT MATCHES "^(32|64)$")
        set(wasm_bits "${BIT}")
    else()
        message(FATAL_ERROR "Use BIT=wasm32 or wasm64")
    endif()
    set(BIT "wasm${wasm_bits}")
    if(NOT DEFINED DEBUGRELEASE)
        if(CMAKE_BUILD_TYPE STREQUAL "Debug")
            set(DEBUGRELEASE debug)
        else()
            set(DEBUGRELEASE release)
        endif()
    endif()
    if(NOT DEFINED ALLSAME)
        if(DEFINED WASM_BUILD_SCOPE)
            set(ALLSAME "${WASM_BUILD_SCOPE}")
        else()
            # Standalone target builds consume dependencies prepared by version.
            set(ALLSAME only)
        endif()
    endif()
    if(NOT DLLLIB MATCHES "^(dll|lib)$" OR NOT DEBUGRELEASE MATCHES "^(debug|release)$" OR NOT ALLSAME MATCHES "^(same|only|librely)$")
        message(FATAL_ERROR "Use DLLLIB=dll/lib, DEBUGRELEASE=debug/release and ALLSAME=same/only/librely")
    endif()
    if(DEBUGRELEASE STREQUAL "debug")
        set(wasm_configuration Debug)
    else()
        set(wasm_configuration Release)
    endif()
    if(CMAKE_BUILD_TYPE AND NOT CMAKE_BUILD_TYPE STREQUAL wasm_configuration)
        message(FATAL_ERROR "CMAKE_BUILD_TYPE disagrees with DEBUGRELEASE; use a separate build directory")
    endif()
    set(CMAKE_BUILD_TYPE "${wasm_configuration}" CACHE STRING "Prepared Wasm SDK configuration" FORCE)
    set(CMAKE_CONFIGURATION_TYPES "${wasm_configuration}" CACHE STRING "Prepared Wasm SDK configuration" FORCE)
    if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
        if(NOT DEFINED ENV{EMSDK})
            message(FATAL_ERROR "Set EMSDK or pass the Emscripten CMAKE_TOOLCHAIN_FILE")
        endif()
        set(CMAKE_TOOLCHAIN_FILE "$ENV{EMSDK}/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake")
    endif()
    # Emscripten 3.1.74's compiler probe must not receive MEMORY64=0.
    if(wasm_bits STREQUAL "64")
        set(CMAKE_C_FLAGS_INIT "-sMEMORY64=1")
        set(CMAKE_CXX_FLAGS_INIT "-sMEMORY64=1")
        set(wasm_memory64 1)
    else()
        set(wasm_memory64 0)
    endif()
    if(CMAKE_HOST_WIN32 AND CMAKE_TOOLCHAIN_FILE MATCHES "[ \t]")
        set_property(GLOBAL PROPERTY RULE_LAUNCH_COMPILE "cmd.exe /d /c call")
        set_property(GLOBAL PROPERTY RULE_LAUNCH_LINK "cmd.exe /d /c call")
    endif()
    get_filename_component(wasm_root "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
    if(DEFINED ENV{CLOUD_REBUILD_PYTHON})
        set(wasm_python "$ENV{CLOUD_REBUILD_PYTHON}")
    else()
        find_program(wasm_python NAMES python3 python)
        if(NOT wasm_python)
            message(FATAL_ERROR "Wasm requires Python >= 3.8")
        endif()
    endif()
    if(NOT DEFINED WASM_SDK_ROOT)
        set(WASM_SDK_ROOT "$ENV{CLOUD_REBUILD_SDK_ROOT}")
        if(NOT WASM_SDK_ROOT)
            set(WASM_SDK_ROOT "${wasm_root}")
        endif()
    endif()
    project(NetWorkWasm C CXX)
    if(NOT EMSCRIPTEN)
        message(FATAL_ERROR "Wasm requires Emscripten before project()")
    endif()
    # CMake owns this platform entry, including preparation and publication.
    # Python only reads binary SDK metadata; it never compiles this target.
    get_filename_component(wasm_binary_root "${CMAKE_CURRENT_BINARY_DIR}" ABSOLUTE)
    string(FIND "${wasm_binary_root}/" "${wasm_root}/src/temp/NetWork/" wasm_binary_position)
    if(NOT wasm_binary_position EQUAL 0)
        message(FATAL_ERROR "Use a build directory under src/temp/NetWork/")
    endif()
    set(wasm_sdk_support [====[
import os
import sys

if sys.version_info < (3, 8):
    sys.stderr.write('Wasm builds require Python >= 3.8\n')
    sys.exit(1)
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
sys.dont_write_bytecode = True

def StopBuildProcess(process):
    """Reap this build and its descendants; POSIX callers start a private process group."""
    # A reaped POSIX leader can leave its private group holding the output pipe.
    if os.name == 'nt' and process.poll() is not None:
        return
    try:
        if os.name == 'nt':
            command = os.path.join(os.environ.get('SystemRoot', r'C:\Windows'), 'System32', 'taskkill.exe')
            subprocess.run([command, '/PID', str(process.pid), '/T', '/F'], stdout=subprocess.DEVNULL,
                           stderr=subprocess.STDOUT, timeout=15, check=False)
        else:
            import signal
            os.killpg(process.pid, signal.SIGKILL)
    except (OSError, subprocess.TimeoutExpired):
        process.kill()
    finally:
        try:
            process.wait(timeout=10)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=10)


def managed_home(root):
    configured = os.environ.get('CLOUD_WASM_HOME')
    if configured: return Path(configured).expanduser().resolve()
    parent = Path(root.anchor) if os.name == 'nt' else Path.home()
    return parent / 'BuildTools' / 'WebAssembly'


def locate_sdk(root):
    explicit = os.environ.get('EMSDK')
    if explicit:
        candidate = Path(explicit).expanduser().resolve()
        if not (candidate / 'upstream/emscripten/emcc.py').is_file():
            raise ValueError('Set EMSDK to the SDK root, not its emscripten subdirectory: ' + str(candidate))
        return candidate
    candidates = [managed_home(root) / 'emsdk-3.1.74']
    for name in ('emcc', 'emcc.bat'):
        found = shutil.which(name)
        if found: candidates.append(Path(found).resolve().parents[2])
    for candidate in candidates:
        if (candidate / 'upstream/emscripten/emcc.py').is_file(): return candidate
    raise ValueError('Set EMSDK to an activated Emscripten 3.1.74 SDK, or prepare it under ' +
                     str(candidates[0]) + '. Install and activate the SDK before compiling.')


def signatures(root, library, exports=None):
    markers = sdk_setting(library, 'WASM_BUILD_EXPORT_MARKERS') or []
    if exports is None and not markers: return []
    source = root / 'src' / library / library / 'src'
    files = [file for file in source.iterdir() if file.suffix in ('.h', '.hpp', '.cpp', '.cc', '.cxx', '.c')]
    for header in sdk_setting(library, 'WASM_BUILD_ABI_HEADERS') or []:
        name, relative = header.split('/', 1)
        files.append(source / relative if name == library else SDK_ROOT / 'include' / 'wasm' / name / relative)
    # Read referenced source declarations, including their ABI typedefs. Do not
    # guess types from function names or read potentially stale installed headers.
    pending, visited = list(files), set()
    while pending:
        file = pending.pop().resolve()
        if file in visited: continue
        visited.add(file)
        content = file.read_text(encoding='utf-8-sig')
        for include in re.findall(r'^\s*#include\s*[<"]([^>"]+)[>"]', content, re.M):
            candidates = [file.parent / include]
            if '/' in include:
                owner, relative = include.split('/', 1)
                candidates.append(source / relative if owner == library else SDK_ROOT / 'include' / 'wasm' / owner / relative)
            for candidate in candidates:
                if candidate.is_file():
                    pending.append(candidate)
                    break
    text = '\n'.join(file.read_text(encoding='utf-8-sig') for file in sorted(visited))
    text = re.sub(r'/\*.*?\*/|//[^\n]*', '', text, flags=re.S)
    # Function aliases are declaration data, independent of project or function names.
    aliases = {}
    for original, target in re.findall(r'^\s*#define\s+(\w+)\s+(\w+)\s*$', text, re.M):
        aliases.setdefault(original, set()).add(target)

    def function_name(name):
        seen = set()
        while name in aliases:
            if name in seen: raise ValueError('Circular C ABI alias: ' + name)
            # Conditional headers also declare export/class macros. Only aliases
            # reached from an actual C function participate in its ABI identity.
            if len(aliases[name]) != 1: raise ValueError('Conflicting C ABI alias: ' + name)
            seen.add(name)
            name = next(iter(aliases[name]))
        return name

    text = re.sub(r'^\s*#.*$', '', text, flags=re.M)
    pointers = set(re.findall(r'\btypedef\s+(?:struct\s+)?\w+\s*\*\s*(\w+)\s*;', text))
    pointers.update(re.findall(r'\btypedef\s+[^;{}]*?\(\s*\*\s*(\w+)\s*\)\s*\([^;{}]*\)\s*;', text))
    pointers.add('size_t')
    scalars = {'void', 'bool', '_Bool', 'char', 'signed char', 'unsigned char',
               'short', 'short int', 'unsigned short', 'unsigned short int',
               'int', 'unsigned', 'unsigned int', 'long', 'long int', 'unsigned long',
               'unsigned long int', 'long long', 'long long int', 'unsigned long long',
               'unsigned long long int', 'float', 'double', 'intptr_t', 'uintptr_t'}
    scalars.update(sign + 'int' + str(width) + '_t' for sign in ('', 'u') for width in (8, 16, 32, 64))

    def conversion(declaration, argument):
        value = declaration.strip()
        if argument: value = re.sub(r'\b\w+\s*$', '', value).strip()
        value = re.sub(r'\b(?:const|volatile|restrict)\b', '', value).strip()
        if '*' in value or value in pointers: return 'p'
        if value in scalars: return '_'
        raise ValueError('Unclassified declared C ABI type: ' + declaration)

    # The compiler reads source marks; this table preserves the existing binding's pointer ABI.
    declarations = {}
    if exports is None:
        pattern = (r'\b(?:' + '|'.join(map(re.escape, markers)) + r'|EMSCRIPTEN_KEEPALIVE)\s+'
                   r'(?:[A-Za-z_]\w*API\s+)?'
                   r'([\w\s*]+?)\s+(\w+)\s*\(([^()]*?)\)')
        for returned, name, parameters in re.findall(pattern, text):
            declarations.setdefault(function_name(name), []).append((returned.strip(), parameters))
        names = set(re.findall(r'\b(?:' + '|'.join(map(re.escape, markers)) +
                               r'|EMSCRIPTEN_KEEPALIVE)\s+[\w\s*]+?\s+(\w+)\s*\(', text))
        names = set(function_name(name) for name in names)
        if names - declarations.keys():
            raise ValueError('Explicit simple C ABI declaration required: ' + ', '.join(sorted(names - declarations.keys())))
    else:
        for name in exports:
            pattern = r'\b(void|int32_t|uint32_t|const\s+(?:char|uint8_t)\s*\*)\s*\b' + re.escape(name) + r'\s*\(([^()]*)\)'
            declarations[name] = re.findall(pattern, text)
            if not declarations[name]: raise ValueError('No simple C ABI declaration for ' + name)
    result = []
    for name, matches in sorted(declarations.items()):
        found = set()
        for returned, parameters in matches:
            signature = conversion(returned, False)
            for parameter in parameters.split(','):
                if parameter.strip() not in ('', 'void'): signature += conversion(parameter, True)
            found.add(signature)
        if len(found) != 1: raise ValueError('Conflicting C ABI declarations: ' + name)
        value = found.pop()
        if 'p' in value: result.append(name + ':' + value)
    return result


ROOT = Path(os.environ.get('CMAKE_WASM_REPOSITORY_ROOT', str(Path(__file__).resolve().parents[3]))).resolve()
SDK_ROOT = ROOT
from pathlib import PurePosixPath

def sdk_header_files(directory):
    return sorted(path for path in directory.rglob('*') if path.is_file() and
                  path.suffix.lower() in ('.h', '.hpp', '.hh', '.inl', '.inc'))


def sdk_project_headers(source, library, linkage):
    """Preserve nested paths and select the project's own static or dynamic macro header."""
    entries = {path.relative_to(source).as_posix(): path for path in sdk_header_files(source)}
    macro = source / (library + ('MacroLib.h' if linkage == 'lib' else 'MacroDll.h'))
    public_macro = library + 'Macro.h'
    if macro.is_file():
        entries[public_macro] = macro
    for name, path in entries.items():
        if not path.is_file():
            raise ValueError('Missing public C++ SDK header: ' + str(path))
    if library + 'API.h' not in entries:
        raise ValueError('Missing public C++ SDK entry: ' + library)
    return entries


def sdk_vendor_name(archive):
    """A before record identifies the package; compilation reads the prepared SDK copy."""
    parts = PurePosixPath(archive).parts
    if len(parts) < 4 or parts[0] != 'tools' or '..' in parts or 'wasm' not in parts:
        raise ValueError('Invalid Wasm vendor archive record: ' + archive)
    return parts[1]


def sdk_checked_path(directory, relative):
    parts = PurePosixPath(relative).parts
    if not parts or '\\' in relative or ':' in relative or '..' in parts or PurePosixPath(relative).is_absolute():
        raise ValueError('Invalid SDK header path: ' + relative)
    path = directory.joinpath(*parts)
    if directory.resolve() not in path.resolve().parents:
        raise ValueError('Header outside prepared SDK: ' + relative)
    return path


def sdk_static_header_alias(library):
    aliases = sdk_setting(library, 'WASM_SDK_ENTRY_ALIAS') or []
    if not aliases:
        return None
    if len(aliases) != 1 or not aliases[0].isidentifier() or aliases[0] == library:
        raise ValueError('Expected one distinct public SDK header alias for ' + library)
    return aliases[0]


def sdk_removed_headers(sdk, library, current):
    """Return deletions of previously owned project headers; retain unrelated SDK files."""
    if not library.isidentifier():
        raise ValueError('Invalid SDK library name: ' + library)
    metadata = sdk / 'include' / library / (library + 'WasmSDK.json')
    module = sdk / 'include' / library / (library + 'API.js')
    receipts = []
    if metadata.is_file():
        receipts.append(json.loads(metadata.read_text(encoding='utf-8')))
    if module.is_file():
        receipts.append(identity(module))
    removed = {}
    for receipt in receipts:
        previous = receipt.get('projectHeaderSha256', {})
        if receipt.get('library') != library or not isinstance(previous, dict):
            raise ValueError('Invalid previous SDK header ownership: ' + library)
        for relative in previous:
            path = sdk_checked_path(sdk / 'include' / 'wasm' / library, relative)
            if relative not in current:
                removed[path] = None
    return removed


def sdk_header_updates(source, sdk, library, linkage, vendors, data):
    """Return project header writes and record the exact third-party headers prepared by before."""
    public = sdk / 'include' / 'wasm' / library
    contents = {relative: path.read_bytes() for relative, path in sdk_project_headers(source, library, linkage).items()}
    data['projectHeaderSha256'] = {relative: hashlib.sha256(payload).hexdigest() for relative, payload in contents.items()}
    vendor_headers = {}
    include = sdk / 'include'
    for vendor in sorted({sdk_vendor_name(relative) for relative in vendors}):
        for path in sdk_header_files(include / vendor):
            relative = path.relative_to(include).as_posix()
            vendor_headers[relative] = hashlib.sha256(path.read_bytes()).hexdigest()
    data['vendorHeaderSha256'] = vendor_headers
    updates = sdk_removed_headers(sdk, library, contents)
    updates.update({public / relative: payload for relative, payload in contents.items()})
    return updates


def sdk_receipt_paths(sdk, data):
    """Resolve only the paths owned by the receipt. Native and other vendor headers stay separate."""
    library = data['library']
    if not library.isidentifier():
        raise ValueError('Invalid SDK library name: ' + library)
    project = data.get('projectHeaderSha256')
    vendors = data.get('vendorHeaderSha256')
    if not isinstance(project, dict) or library + 'API.h' not in project or not isinstance(vendors, dict):
        raise ValueError('Rebuild ' + library + ' with same/librely to publish its C++ SDK headers')
    include = sdk / 'include'
    for relative, digest in project.items():
        yield sdk_checked_path(include / 'wasm' / library, relative), digest
    alias = sdk_static_header_alias(library) if data.get('kind') == 'static' else None
    if data.get('staticHeaderAlias') != alias:
        raise ValueError('Rebuild ' + library + ' to publish the matching static SDK header alias')
    if alias:
        header = alias + 'API.h'
        if header not in project:
            raise ValueError('Missing SDK provider header in receipt: ' + header)
        yield sdk_checked_path(include / 'wasm' / alias, header), project[header]
    owners = {sdk_vendor_name(archive) for archive in data.get('vendorSha256', {})}
    for relative, digest in vendors.items():
        if PurePosixPath(relative).parts[0] not in owners:
            raise ValueError('Unexpected Wasm vendor header: ' + relative)
        yield sdk_checked_path(include, relative), digest


def sdk_verify(sdk, data):
    for path, digest in sdk_receipt_paths(sdk, data):
        if not path.is_file() or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Missing or mismatched prepared Wasm header: ' + str(path))
BUILD_LINKAGES = {}
MARKER = '\n// SDK identity: '

def archive_bits(payload):
    """Check every relocatable Wasm object, including its declared Memory64 ABI."""
    if not payload.startswith(b'!<arch>\n'):
        raise ValueError('Expected a Wasm static archive')
    offset, targets = 8, set()
    while offset < len(payload):
        header = payload[offset:offset + 60]
        if len(header) != 60 or header[58:] != b'`\n': raise ValueError('Invalid archive member header')
        try: size = int(header[48:58].strip())
        except ValueError: raise ValueError('Invalid archive member size')
        offset += 60
        if size < 0 or offset + size > len(payload): raise ValueError('Truncated archive member')
        body = payload[offset:offset + size]
        offset += size + size % 2
        if offset > len(payload): raise ValueError('Truncated archive padding')
        name = header[:16].strip()
        if name in (b'/', b'//', b'/SYM64/'): continue
        if name.startswith(b'#1/'):
            length = int(name[3:])
            if length > len(body): raise ValueError('Invalid archive long name')
            body = body[length:]
        if body[:8] != b'\x00asm\x01\x00\x00\x00':
            raise ValueError('Archive member is not a relocatable Wasm object')
        cursor, features = [8], None
        def number(end):
            value, shift = 0, 0
            while cursor[0] < end and shift < 35:
                byte = body[cursor[0]]
                cursor[0] += 1
                value |= (byte & 127) << shift
                if not byte & 128: return value
                shift += 7
            raise ValueError('Invalid Wasm object section length')
        def string(end):
            length = number(end)
            if cursor[0] + length > end: raise ValueError('Truncated Wasm object string')
            value = body[cursor[0]:cursor[0] + length]
            cursor[0] += length
            return value
        while cursor[0] < len(body):
            section = body[cursor[0]]
            cursor[0] += 1
            end = number(len(body)) + cursor[0]
            if end > len(body): raise ValueError('Truncated Wasm object section')
            if section == 0 and string(end) == b'target_features':
                if features is not None: raise ValueError('Duplicate Wasm target features')
                features = set()
                for _ in range(number(end)):
                    if cursor[0] >= end or body[cursor[0]] not in (43, 45): raise ValueError('Invalid Wasm target feature')
                    enabled = body[cursor[0]] == 43
                    cursor[0] += 1
                    feature = string(end)
                    if enabled: features.add(feature)
                if cursor[0] != end: raise ValueError('Invalid Wasm target features length')
            cursor[0] = end
        if features is None: raise ValueError('Missing Wasm object target features')
        targets.add(64 if b'memory64' in features else 32)
    if len(targets) != 1: raise ValueError('Empty or mixed-ABI Wasm archive')
    return targets.pop()


def sdk_kind(library, linkage=None):
    linkage = linkage or BUILD_LINKAGES.get(library)
    if linkage is not None:
        if linkage not in ('lib', 'dll'): raise ValueError('Invalid Wasm linkage: ' + linkage)
        return 'static' if linkage == 'lib' else 'module'
    kind = sdk_setting(library, 'WASM_SDK_KIND') or ['module']
    if kind not in (['module'], ['static']): raise ValueError('Invalid WASM_SDK_KIND for ' + library)
    return kind[0]


def artifact_digest(data):
    return data['archiveSha256'] if data.get('kind') == 'static' else data['wasmSha256']


def validate_vendor_identity(data):
    sdk_verify(SDK_ROOT, data)
    for relative, expected in data.get('vendorSha256', {}).items():
        sdk_vendor_name(relative)
        prepared = SDK_ROOT / 'lib' / Path(relative).name
        if not prepared.is_file() or hashlib.sha256(prepared.read_bytes()).hexdigest() != expected:
            raise ValueError('Rebuild SDK: vendor identity changed: ' + relative)


def wasm_bits(payload):
    if payload[:8] != b'\x00asm\x01\x00\x00\x00':
        raise ValueError('Expected a Wasm v1 module')
    cursor = [8]
    memories = []
    def number(end):
        result, shift = 0, 0
        while cursor[0] < end and shift < 70:
            value = payload[cursor[0]]
            cursor[0] += 1
            result |= (value & 127) << shift
            if not value & 128: return result
            shift += 7
        raise ValueError('Invalid Wasm section length')
    while cursor[0] < len(payload):
        section = payload[cursor[0]]
        cursor[0] += 1
        size = number(len(payload))
        end = cursor[0] + size
        if end > len(payload): raise ValueError('Truncated Wasm section')
        if section == 5:
            count = number(end)
            if count != 1: raise ValueError('SDK requires exactly one defined linear memory')
            flags = number(end)
            if flags & 2: raise ValueError('Shared Wasm memory is not enabled for this SDK')
            number(end)
            if flags & 1: number(end)
            memories.append(64 if flags & 4 else 32)
        cursor[0] = end
    if len(memories) != 1: raise ValueError('SDK must define its own linear memory')
    return memories[0]


def identity(js):
    text = js.read_text(encoding='utf-8')
    if MARKER not in text:
        raise ValueError('Missing SDK identity: ' + str(js))
    lines = text.rsplit(MARKER, 1)[1].splitlines()
    if not lines: raise ValueError('Empty SDK identity: ' + str(js))
    data = json.loads(lines[0])
    if not isinstance(data, dict) or not {'library', 'bits', 'configuration', 'wasm', 'wasmSha256', 'dependencies'}.issubset(data):
        raise ValueError('Invalid SDK identity: ' + str(js))
    return data


def validate(library, bit, mode, active=None, linkage=None):
    if not library.isidentifier(): raise ValueError('Invalid SDK library name')
    active = set() if active is None else active
    if library in active: raise ValueError('Circular SDK identity dependency')
    active.add(library)
    js = SDK_ROOT / 'include' / library / (library + 'API.js')
    metadata = js.with_name(library + 'WasmSDK.json')
    if sdk_kind(library, linkage) == 'static':
        data = json.loads(metadata.read_text(encoding='utf-8'))
        expected = library + ('d' if mode == 'debug' else '') + '.a'
        required = {'kind', 'library', 'bits', 'configuration', 'archive', 'archiveSha256', 'dependencies'}
        if not isinstance(data, dict) or not required.issubset(data) or data['kind'] != 'static':
            raise ValueError('Invalid static SDK identity: ' + str(metadata))
        if (data['library'] != library or data['bits'] != bit or data['configuration'] != mode or
            data['archive'] != expected or not isinstance(data['dependencies'], dict)):
            raise ValueError('Static SDK target/configuration mismatch: ' + str(metadata))
        archive = SDK_ROOT / 'lib' / expected
        payload = archive.read_bytes()
        if archive_bits(payload) != bit or hashlib.sha256(payload).hexdigest() != data['archiveSha256']:
            raise ValueError('Static SDK archive identity mismatch: ' + str(archive))
        validate_vendor_identity(data)
        for dep, digest in data['dependencies'].items():
            if artifact_digest(validate(dep, bit, mode, active, data.get('dependencyLinkages', {}).get(dep))) != digest:
                raise ValueError('Rebuild ' + library + ': dependency changed: ' + dep)
        active.remove(library)
        return data
    data = identity(js)
    expected = library + ('d' if mode == 'debug' else '') + '.wasm'
    if data['wasm'] != expected or not isinstance(data['dependencies'], dict):
        raise ValueError('Invalid SDK dependency/name identity: ' + str(js))
    wasm = SDK_ROOT / 'lib' / expected
    if data['library'] != library or data['bits'] != bit or data['configuration'] != mode:
        raise ValueError('SDK target/configuration mismatch: ' + str(js))
    payload = wasm.read_bytes()
    if wasm_bits(payload) != bit or hashlib.sha256(payload).hexdigest() != data['wasmSha256']:
        raise ValueError('JS/Wasm identity mismatch: ' + str(wasm))
    validate_vendor_identity(data)
    alias = data.get('entryAlias')
    if alias is not None:
        if not alias.isidentifier() or alias == library:
            raise ValueError('Invalid public SDK entry alias: ' + str(alias))
        entry = SDK_ROOT / 'include' / alias / (alias + 'API.js')
        if not entry.is_file() or hashlib.sha256(entry.read_bytes()).hexdigest() != data.get('entryAliasSha256'):
            raise ValueError('SDK entry alias identity mismatch: ' + str(entry))
    for name, digest in data.get('adapters', {}).items():
        if Path(name).name != name or not name.endswith('.js') or hashlib.sha256(
                (js.parent / name).read_bytes()).hexdigest() != digest:
            raise ValueError('SDK adapter identity mismatch: ' + name)
    for dep, digest in data['dependencies'].items():
        current = validate(dep, bit, mode, active, 'dll')
        if current.get('kind') == 'static' or current['wasmSha256'] != digest:
            raise ValueError('Rebuild ' + library + ': dependency changed: ' + dep)
    active.remove(library)
    return data


def sdk_setting(library, name):
    """Read literal SDK declarations; other CMake logic remains CMake's responsibility."""
    entry = ROOT / 'src' / library / 'scripts/CMakeLists.txt'
    if not entry.is_file(): return None
    text = entry.read_text(encoding='utf-8-sig')
    found = re.findall(r'^[ \t]*set\(' + re.escape(name) + r'(?:[ \t]+([^()\r\n]*))?\)', text, re.M)
    if not found:
        if re.search(r'^[ \t]*set\(' + re.escape(name) + r'(?:\s|\))', text, re.M):
            raise ValueError('Expected a single-line literal SDK declaration for ' + name)
        return None
    if len(found) != 1: raise ValueError('Duplicate ' + name + ' in ' + str(entry))
    values = found[0].split()
    if not all(re.fullmatch(r'[A-Za-z0-9_./@=*-]+', value) for value in values):
        raise ValueError('Expected literal SDK values for ' + name)
    return values


def protocol_constants(library):
    output = sdk_setting(library, 'WASM_SDK_PROTOCOL_OUTPUT')
    if output is None: return {}
    if len(output) != 1 or output[0] not in (library + 'Protocol.js', library + 'GatewayProtocol.js'):
        raise ValueError('Invalid SDK protocol output for ' + library)
    prefix = sdk_setting(library, 'WASM_SDK_PROTOCOL_PREFIX')
    headers = sdk_setting(library, 'WASM_SDK_PROTOCOL_HEADERS')
    if not prefix or len(prefix) != 1 or not prefix[0].isidentifier() or not headers:
        raise ValueError('Incomplete SDK protocol declarations for ' + library)
    values = {}
    for header in headers:
        parts = Path(header).parts
        if len(parts) < 2 or not parts[0].isidentifier() or '..' in parts:
            raise ValueError('Invalid SDK protocol header: ' + header)
        base = ROOT / 'src' / library / library / 'src' if parts[0] == library else SDK_ROOT / 'include' / 'wasm' / parts[0]
        path = sdk_checked_path(base, Path(*parts[1:]).as_posix())
        pattern = r'\b(' + re.escape(prefix[0]) + r'[A-Z0-9_]+)\s*=\s*(0x[0-9a-fA-F]+|[0-9]+)[Uu]?\b'
        for name, value in re.findall(pattern, path.read_text(encoding='utf-8-sig')):
            number = int(value, 16 if value.lower().startswith('0x') else 10)
            if name in values and values[name] != number: raise ValueError('Conflicting SDK constant: ' + name)
            values[name] = number
    required = set(sdk_setting(library, 'WASM_SDK_PROTOCOL_REQUIRED') or [])
    if not values or not required.issubset(values):
        raise ValueError('Incomplete ' + library + ' protocol constants: ' + ', '.join(sorted(required - values.keys())))
    body = "'use strict';\n// Generated from SDK CMake declarations and C/C++ headers.\nmodule.exports = Object.freeze({\n"
    body += ',\n'.join('    ' + name + ': ' + str(value) for name, value in values.items()) + '\n});'
    return {ROOT / 'include' / library / output[0]: body.encode('utf-8')}


def prepared_inputs(library):
    """Read actual before-script results, or the last published SDK receipt for only."""
    session = os.environ.get('CLOUD_WASM_SESSION')
    if session:
        state = json.loads(Path(session).read_text(encoding='utf-8'))
        node = state['nodes'].get(library)
        if node is not None: return node['inputs']
    public = SDK_ROOT / 'include' / library
    metadata = public / (library + 'WasmSDK.json')
    js = public / (library + 'API.js')
    linkage = BUILD_LINKAGES.get(library)
    if linkage == 'lib' or linkage is None and metadata.is_file():
        data = json.loads(metadata.read_text(encoding='utf-8'))
    elif js.is_file():
        data = identity(js)
    else:
        raise ValueError('No prepared dependency receipt for ' + library + '; run same or librely first')
    if 'preparedInputs' not in data:
        raise ValueError('Old dependency receipt for ' + library + '; run same or librely once to migrate')
    return data['preparedInputs']


def dependencies(library):
    return list(prepared_inputs(library)['dependencies'])


def runtime_dependencies(library):
    return [name for name, kind in prepared_inputs(library)['dependencies'].items() if kind == 'dll']


def vendor_libraries(library, bit, mode='release'):
    result = {}
    for name in prepared_inputs(library)['vendors']:
        sdk_vendor_name(name)
        path = SDK_ROOT / 'lib' / Path(name).name
        payload = path.read_bytes()
        if archive_bits(payload) != bit:
            raise ValueError('Expected wasm' + str(bit) + ' vendor archive: ' + name)
        result[name] = hashlib.sha256(payload).hexdigest()
    return result


def dependency_linkages(library, linkage=None, scope=None):
    return dict(prepared_inputs(library)['dependencies'])


def plan(library, linkage, scope, active=None):
    """Follow recorded before calls. Never infer dependencies from CMake or shell text."""
    if not library.isidentifier(): raise ValueError('Invalid library name: ' + library)
    active = set() if active is None else active
    if library in active: raise ValueError('Circular Wasm dependency: ' + library)
    if library in BUILD_LINKAGES:
        if BUILD_LINKAGES[library] != linkage: raise ValueError('Conflicting Wasm linkage for ' + library)
        return
    if not active and linkage not in (sdk_setting(library, 'WASM_SDK_LINKAGES') or []):
        raise ValueError('No Wasm ' + linkage + ' entry for ' + library)
    active.add(library)
    children = dependency_linkages(library)
    for dep, kind in children.items(): plan(dep, kind, scope, active)
    active.remove(library)
    BUILD_LINKAGES[library] = linkage


def session_node(session, library, linkage, bit, mode, scope, parent=None):
    """Register one actual before invocation; return True for an already completed node."""
    state = json.loads(session.read_text(encoding='utf-8'))
    if Path(state['sdk']).resolve() != SDK_ROOT or state['bits'] != bit or state['mode'] != mode:
        raise ValueError('Invalid inherited Wasm SDK session')
    if not Path(state['lock']).is_file(): raise ValueError('Expired Wasm SDK session')
    if parent:
        if not state['active'] or state['active'][-1] != parent: raise ValueError('Invalid before parent: ' + parent)
    if library in state['active']: raise ValueError('Circular before dependency: ' + ' -> '.join(state['active'] + [library]))
    node = state['nodes'].get(library)
    if node is not None:
        if node['linkage'] != linkage: raise ValueError('Conflicting before linkage for ' + library)
        if node['done']:
            session.write_text(json.dumps(state), encoding='utf-8')
            validate(library, bit, mode, linkage=linkage)
            return True
    inputs = dict(dependencies={}, vendors=[], headers=[])
    state['nodes'][library] = dict(linkage=linkage, inputs=inputs, done=False)
    state['active'].append(library)
    session.write_text(json.dumps(state), encoding='utf-8')
    return False


def before_receipt(session, library, records):
    """Use only explicit records returned by CloudRebuild's stdout pipe."""
    state = json.loads(session.read_text(encoding='utf-8'))
    inputs = dict(dependencies={}, vendors=[], headers=[])
    for line in records.splitlines():
        fields = line.split('\t')
        if len(fields) < 2 or fields[0] != 'CLOUD_REBUILD_LIBRARIESRELY': raise ValueError('Unexpected CloudRebuild stdout')
        kind = fields[1]
        if kind == 'begin':
            if fields[2:] != [library]: raise ValueError('Invalid before owner')
        elif kind == 'project':
            if len(fields) != 4 or not fields[2].isidentifier() or fields[3] not in ('lib', 'dll'):
                raise ValueError('Invalid before project declaration')
            previous = inputs['dependencies'].get(fields[2])
            if previous is not None and previous != fields[3]: raise ValueError('Conflicting dependency declaration')
            inputs['dependencies'][fields[2]] = fields[3]
        elif kind == 'librariesrely':
            if len(fields) != 3: raise ValueError('Invalid CloudRebuild link list')
            inputs['librariesrely'] = fields[2]
        elif kind in ('vendor', 'header'):
            if len(fields) != 3: raise ValueError('Invalid before input')
            key = 'vendors' if kind == 'vendor' else 'headers'
            if fields[2] not in inputs[key]: inputs[key].append(fields[2])
        else:
            raise ValueError('Unsupported Wasm before record: ' + kind)
    state['nodes'][library]['inputs'] = inputs
    session.write_text(json.dumps(state), encoding='utf-8')


def wasm_color_enabled():
    """Detect terminal color once per caller; inherited choice keeps nested pipe output consistent."""
    if 'NO_COLOR' in os.environ: return False
    configured = os.environ.get('CLOUD_WASM_COLOR')
    if configured is not None: return configured == '1'
    if os.environ.get('TERM') == 'dumb': return False
    if not sys.stderr.isatty():
        # Git Bash mintty exposes a pipe to native Python; file redirection must remain plain.
        import stat
        return bool(os.name == 'nt' and os.environ.get('MSYSTEM') and os.environ.get('TERM') and
                    stat.S_ISFIFO(os.fstat(sys.stderr.fileno()).st_mode))
    if os.name == 'nt':
        import ctypes
        import msvcrt
        console = ctypes.windll.kernel32
        handle = ctypes.c_void_p(msvcrt.get_osfhandle(sys.stderr.fileno()))
        mode = ctypes.c_ulong()
        if not console.GetConsoleMode(handle, ctypes.byref(mode)): return False
        if not console.SetConsoleMode(handle, mode.value | 4): return False
    return True


def wasm_message(message, color='32'):
    """Write one flushed status line; reset color before the compiler can emit diagnostics."""
    if wasm_color_enabled(): message = '\x1b[' + color + 'm' + message + '\x1b[0m'
    sys.stderr.write(message + '\n')
    sys.stderr.flush()


def before_output(command, environment):
    """Forward dependency diagnostics live; keep stdout protocol separate and retain a bounded error tail."""
    with tempfile.TemporaryFile(dir=Path(environment['CLOUD_REBUILD_PRIVATE_INCLUDE']).parent) as records:
        tail = ''
        with subprocess.Popen(command, env=environment, stdout=records, stderr=subprocess.PIPE,
                              text=True, encoding='utf-8', errors='replace', bufsize=1,
                              start_new_session=os.name != 'nt') as process:
            try:
                for line in process.stderr:
                    sys.stderr.write(line)
                    sys.stderr.flush()
                    tail = (tail + line)[-8192:]
                status = process.wait()
            except BaseException:
                StopBuildProcess(process)
                raise
        if status:
            raise ValueError('before ' + command[2] + ' failed (' + str(status) + '):\n' + tail.strip())
        records.seek(0)
        return records.read().decode('utf-8')


def prepare_before(session, library, target, linkage, mode, scope, environment):
    """CloudRebuild runs the shell and brokers explicit inputs; only still prepares vendors."""
    import platform
    cloud = environment.get('CLOUD_REBUILD') or str(ROOT / 'common' / 'CloudRebuild' / ('CloudRebuild1.2.exe' if os.name == 'nt' else 'CloudRebuild1.2_arm64' if platform.machine().lower() in ('arm64', 'aarch64') else 'CloudRebuild1.2'))
    environment = dict(environment, CLOUD_REBUILD=cloud, CLOUD_WASM_COLOR='1' if wasm_color_enabled() else '0')
    command = [cloud, '--before', library, target, 'lib' if scope == 'librely' else linkage,
               mode, 'only' if scope == 'only' else 'same']
    records = before_output(command, environment)
    before_receipt(session, library, records)
    active = set()
    visited = set()
    def collect(name):
        if name in active or len(active) >= 128 or len(visited) >= 1024:
            raise ValueError('Circular or excessive dependency graph: ' + name)
        if name in visited: return
        active.add(name)
        state = json.loads(session.read_text(encoding='utf-8'))
        for child, kind in state['nodes'][name]['inputs']['dependencies'].items():
            # Completed nested builds already carry their own explicit before reports.
            current = json.loads(session.read_text(encoding='utf-8'))
            node = current['nodes'].get(child)
            if node is not None and node['linkage'] != kind: raise ValueError('Conflicting dependency: ' + child)
            if kind == 'dll':
                # An existing runtime module keeps its own sealed build receipt.
                # The caller's dll choice must not reinterpret its embedded static inputs.
                if node is not None and not node['done']:
                    raise ValueError('Circular or unfinished Wasm module dependency: ' + child)
                if node is None:
                    data = validate(child, int(target[4:]), mode, linkage='dll')
                    if 'preparedInputs' not in data:
                        raise ValueError('Old dependency receipt for ' + child + '; rebuild the module first')
                    current['nodes'][child] = dict(linkage=kind, done=True, inputs=data['preparedInputs'])
                    session.write_text(json.dumps(current), encoding='utf-8')
                continue
            if node is None:
                data = validate(child, int(target[4:]), mode, linkage=kind)
                current['nodes'][child] = dict(linkage=kind, done=True, inputs=data['preparedInputs'])
                session.write_text(json.dumps(current), encoding='utf-8')
            collect(child)
        active.remove(name)
        visited.add(name)
    collect(library)


def check_librariesrely(value, inputs, origin=None):
    """An optional caller-supplied prepared closure must match the actual before declarations."""
    if value is None: return
    expected = [Path(path).resolve() for path in inputs['archives'] + inputs['vendor_paths']]
    supplied = []
    for item in value.split(';') if value else []:
        if not item or any(char in item for char in '\r\n\t'):
            raise ValueError('Invalid --librariesrely item')
        path = Path(item)
        path = path.resolve() if path.is_absolute() else (SDK_ROOT / 'lib' / path).resolve()
        # Public SDK paths identify the same declared inputs after transactional staging.
        # Rebase only that SDK's lib subtree; other paths still require an exact match.
        if origin is not None and Path(item).is_absolute():
            try:
                relative = path.relative_to(Path(origin).resolve() / 'lib')
            except ValueError:
                pass
            else:
                path = (SDK_ROOT / 'lib' / relative).resolve()
        if not path.is_file(): raise ValueError('Missing --librariesrely input: ' + item)
        if path not in supplied: supplied.append(path)
    if set(supplied) != set(expected):
        raise ValueError('--librariesrely must match the prepared static dependency closure from before')


def complete_node(session, library):
    state = json.loads(session.read_text(encoding='utf-8'))
    if state['nodes'][library]['done'] and not state['active']: return
    if not state['active'] or state['active'].pop() != library: raise ValueError('Invalid before completion order')
    state['nodes'][library]['done'] = True
    session.write_text(json.dumps(state), encoding='utf-8')


def publish(library, build, bit, mode, compiler, sdk, vendors):
    if sdk_kind(library) == 'static':
        publish_static(library, build, bit, mode, compiler, sdk, vendors)
        return
    stem = library + ('d' if mode == 'debug' else '')
    js = build / (stem + '.js')
    wasm = build / (stem + '.wasm')
    if wasm_bits(wasm.read_bytes()) != bit:
        raise ValueError('Compiler produced the wrong Wasm memory target: ' + str(wasm))
    data = dict(library=library, bits=bit, configuration=mode, compiler=compiler, vendorSha256=vendors, preparedInputs=prepared_inputs(library),
                wasm=wasm.name, wasmSha256=hashlib.sha256(wasm.read_bytes()).hexdigest(),
                dependencies={dep: validate(dep, bit, mode, linkage='dll')['wasmSha256']
                              for dep in dependencies(library) if BUILD_LINKAGES[dep] == 'dll'},
                buildDependencies={dep: artifact_digest(validate(dep, bit, mode)) for dep in dependencies(library)},
                buildDependencyLinkages={dep: BUILD_LINKAGES[dep] for dep in dependencies(library)})
    source = ROOT / 'src' / library / library / 'src'
    published_headers = sdk_header_updates(source, SDK_ROOT, library, 'dll', vendors, data)
    alias = sdk_setting(library, 'WASM_SDK_ENTRY_ALIAS') or []
    alias_content = None
    if alias:
        if len(alias) != 1 or not alias[0].isidentifier() or alias[0] == library:
            raise ValueError('Expected one distinct public SDK entry alias')
        alias_content = ("'use strict';\nmodule.exports = require('../" + library + '/' + library + "API.js');").encode('utf-8')
        data.update(entryAlias=alias[0], entryAliasSha256=hashlib.sha256(alias_content).hexdigest())
    adapters = {path.name: content for path, content in protocol_constants(library).items()}
    data['adapters'] = {name: hashlib.sha256(content).hexdigest() for name, content in adapters.items()}
    body = js.read_text(encoding='utf-8').rstrip()
    body += MARKER + json.dumps(data, sort_keys=True, separators=(',', ':'))
    body += '\nmodule.exports.sdk = Object.freeze(' + json.dumps(data, sort_keys=True) + ');'
    target = SDK_ROOT / 'include' / library
    target.mkdir(parents=True, exist_ok=True)
    # Validate first, then publish with rollback. Identity checks reject an interrupted pair.
    updates = {SDK_ROOT / 'lib' / wasm.name: wasm.read_bytes(), target / (library + 'API.js'): body.encode('utf-8')}
    updates.update(published_headers)
    if alias_content is not None:
        updates[SDK_ROOT / 'include' / alias[0] / (alias[0] + 'API.js')] = alias_content
    previous_js = target / (library + 'API.js')
    if previous_js.is_file():
        for name in identity(previous_js).get('adapters', {}):
            if Path(name).name != name or not name.endswith('.js'): raise ValueError('Invalid previous SDK adapter')
            updates[target / name] = None
    # Clean up the notice generated by older builds; the application owns its notice list.
    updates[target / (library + 'WasmLICENSE.txt')] = None
    updates.update({target / name: content for name, content in adapters.items()})
    commit_sdk(library, updates, bit, mode)
    wasm_message('[wasm] PASS ' + library + ' ' + str(bit) + ' ' + mode + ': ' + str(wasm.stat().st_size) + ' bytes')


def commit_sdk(library, updates, bit, mode):
    previous = {path: path.read_bytes() if path.exists() else None for path in updates}
    try:
        for path, content in updates.items():
            path.parent.mkdir(parents=True, exist_ok=True)
            if content is None:
                if path.exists(): path.unlink()
                continue
            staged = path.with_name(path.name + '.wasm-publishing')
            staged.write_bytes(content)
            os.replace(str(staged), str(path))
        validate(library, bit, mode)
    except BaseException:
        for path, content in previous.items():
            if content is None:
                if path.exists(): path.unlink()
            else:
                path.write_bytes(content)
        raise
    finally:
        for path in updates:
            staged = path.with_name(path.name + '.wasm-publishing')
            if staged.exists(): staged.unlink()


def publish_static(library, build, bit, mode, compiler, sdk, vendors):
    archive = build / (library + ('d' if mode == 'debug' else '') + '.a')
    payload = archive.read_bytes()
    if archive_bits(payload) != bit: raise ValueError('Compiler produced the wrong static Wasm target')
    data = dict(kind='static', library=library, bits=bit, configuration=mode, compiler=compiler,
                archive=archive.name, archiveSha256=hashlib.sha256(payload).hexdigest(), vendorSha256=vendors, preparedInputs=prepared_inputs(library),
                dependencies={dep: artifact_digest(validate(dep, bit, mode)) for dep in dependencies(library)},
                dependencyLinkages={dep: BUILD_LINKAGES[dep] for dep in dependencies(library)})
    target = SDK_ROOT / 'include' / library
    source = ROOT / 'src' / library / library / 'src'
    published_headers = sdk_header_updates(source, SDK_ROOT, library, 'lib', vendors, data)
    updates = {SDK_ROOT / 'lib' / archive.name: payload,
               target / (library + 'WasmSDK.json'): json.dumps(data, indent=2, sort_keys=True).encode('utf-8')}
    updates.update(published_headers)
    updates[target / (library + 'WasmLICENSE.txt')] = None
    commit_sdk(library, updates, bit, mode)
    wasm_message('[wasm] PASS ' + library + ' ' + str(bit) + ' ' + mode + ': C++ static archive ' + str(len(payload)) + ' bytes')


def build_inputs(library, bit, mode, linkage, scope, private):
    """Describe declared source/header/link inputs; never invoke a compiler."""
    import shutil
    BUILD_LINKAGES.clear()
    plan(library, linkage, scope)
    names = list(BUILD_LINKAGES)
    # A runtime module owns its static closure. Validate its identity above, but
    # never link that closure into its caller (or cross-module imports collide).
    linked = set()
    def visit_static(name):
        if name in linked: return
        linked.add(name)
        for child, kind in dependency_linkages(name).items():
            if kind == 'lib': visit_static(child)
    visit_static(library)
    vendors = {}
    for name in names:
        if name in linked: vendors.update(vendor_libraries(name, bit, mode))
    vendor_paths = []
    for relative, digest in vendors.items():
        source = ROOT / relative
        prepared = SDK_ROOT / 'lib' / source.name
        if not prepared.is_file() or hashlib.sha256(prepared.read_bytes()).hexdigest() != digest:
            raise ValueError('Missing or mismatched prepared Wasm vendor: ' + str(prepared))
        vendor_paths.append(prepared)
    source = ROOT / 'src' / library / library / 'src'
    headers = sdk_project_headers(source, library, linkage)
    private_headers = private / 'include' / library
    for previous in sdk_header_files(private_headers):
        if previous.relative_to(private_headers).as_posix() not in headers:
            previous.unlink()
    for relative, header in headers.items():
        target = private_headers / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(header, target)
    for name in set(names) - {library}:
        validate(name, bit, mode, linkage=BUILD_LINKAGES[name])
    for name in names:
        for provider in prepared_inputs(name)['headers']:
            if not provider.isidentifier() or not (SDK_ROOT / 'include' / 'wasm' / provider / (provider + 'API.h')).is_file():
                raise ValueError('Missing prepared header dependency: ' + provider)
    sources = sorted(file for file in source.iterdir() if file.suffix in ('.cpp', '.cc', '.cxx', '.c'))
    if not sources: raise ValueError('No Wasm sources: ' + library)
    includes = [private / 'include', source, SDK_ROOT / 'include' / 'wasm']
    for vendor in sorted({(ROOT / name).relative_to(ROOT / 'tools').parts[0] for name in vendors}):
        if vendor != 'zlib': includes.append(SDK_ROOT / 'include' / vendor)
    # Upstream include names (google/..., mbedtls/...) must select the target SDK
    # before any legacy native copies still present at the shared include root.
    includes.append(SDK_ROOT / 'include')
    definitions = ['STATIC_LIB'] + (sdk_setting(library, 'WASM_BUILD_DEFINITIONS') or [])
    if runtime_dependencies(library):
        definitions += sdk_setting(library, 'WASM_BUILD_RUNTIME_DEFINITIONS') or []
    config = sdk_setting(library, 'WASM_BUILD_CONFIG_HEADER') or []
    if config: definitions.append('MBEDTLS_CONFIG_FILE="' + config[0] + '"')
    archives = [SDK_ROOT / 'lib' / (name + ('d' if mode == 'debug' else '') + '.a')
                for name in reversed(names) if name != library and name in linked and BUILD_LINKAGES[name] == 'lib']
    conversions = []
    if bit == 64:
        # Compatibility data for the library's existing C binding, not an export list.
        conversions = signatures(ROOT, library, None)
    return dict(sources=sources, includes=includes, definitions=definitions, archives=archives,
                vendors=vendors, vendor_paths=vendor_paths, conversions=conversions,
                runtime=[name for name in dependencies(library) if BUILD_LINKAGES[name] == 'dll'])


def stage_sdk(destination, libraries=None):
    """Snapshot existing Wasm receipts/inputs; link selection comes from actual before results."""
    import shutil
    baseline = {}
    selected = set(libraries or [])
    vendors = set()
    include = SDK_ROOT / 'include'
    if include.is_dir():
        for public in include.iterdir():
            if not public.is_dir(): continue
            metadata = public / (public.name + 'WasmSDK.json')
            js = public / (public.name + 'API.js')
            data = None
            if metadata.is_file(): data = json.loads(metadata.read_text(encoding='utf-8'))
            elif js.is_file() and MARKER in js.read_text(encoding='utf-8'): data = identity(js)
            if data is not None:
                selected.add(public.name)
                vendors.update(data.get('vendorSha256', {}))
    def copy(source):
        relative = source.relative_to(SDK_ROOT)
        baseline[relative.as_posix()] = hashlib.sha256(source.read_bytes()).hexdigest() if source.is_file() else None
        if source.is_file():
            target = destination / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source, target)
    # Header-only providers have no archive receipt. The Wasm namespace excludes native macros.
    for header in sdk_header_files(include / 'wasm'): copy(header)
    for name in selected:
        source = SDK_ROOT / 'include' / name
        for file in source.rglob('*'):
            if file.is_file() and (file.suffix == '.js' or file.name.endswith('WasmSDK.json')): copy(file)
        entry = source / (name + 'API.js')
        if entry.is_file() and MARKER in entry.read_text(encoding='utf-8'):
            alias = identity(entry).get('entryAlias')
            if alias:
                if not alias.isidentifier() or alias == name: raise ValueError('Invalid SDK entry alias')
                copy(SDK_ROOT / 'include' / alias / (alias + 'API.js'))
        for suffix in ('.a', 'd.a', '.wasm', 'd.wasm'): copy(SDK_ROOT / 'lib' / (name + suffix))
    for relative in vendors:
        source = ROOT / relative
        copy(SDK_ROOT / 'lib' / source.name)
        vendor = source.relative_to(ROOT / 'tools').parts[0]
        for header in (SDK_ROOT / 'include' / vendor).rglob('*'):
            if header.is_file(): copy(header)
    destination.mkdir(parents=True, exist_ok=True)
    (destination / '.wasm-baseline.json').write_text(json.dumps(baseline), encoding='utf-8')


def validate_staged_origin(destination):
    baseline = json.loads((SDK_ROOT / '.wasm-baseline.json').read_text(encoding='utf-8'))
    for relative, expected in baseline.items():
        current = destination / relative
        actual = hashlib.sha256(current.read_bytes()).hexdigest() if current.is_file() else None
        if actual != expected:
            raise ValueError('Prepared SDK changed during CMake only build: ' + relative)


def publish_tree(destination, libraries, bit, mode):
    """Commit one complete SDK batch, restoring every replaced file on failure."""
    updates = {}
    files = set()
    for name in libraries:
        data = validate(name, bit, mode)
        files.add(SDK_ROOT / 'lib' / data.get('archive', data.get('wasm')))
        public = SDK_ROOT / 'include' / name
        files.update(path for path, digest in sdk_receipt_paths(SDK_ROOT, data))
        if data.get('entryAlias'):
            alias = data['entryAlias']
            files.add(SDK_ROOT / 'include' / alias / (alias + 'API.js'))
        if data.get('kind') == 'static':
            files.add(public / (name + 'WasmSDK.json'))
        else:
            files.add(public / (name + 'API.js'))
            files.update(public / adapter for adapter in data.get('adapters', {}))
        for relative in data.get('vendorSha256', {}):
            source = ROOT / relative
            files.add(SDK_ROOT / 'lib' / source.name)
    for file in files:
        updates[destination / file.relative_to(SDK_ROOT)] = file.read_bytes()
    for name in libraries:
        current = validate(name, bit, mode)
        updates.update(sdk_removed_headers(destination, name, current['projectHeaderSha256']))
        updates[destination / 'include' / name / (name + 'WasmLICENSE.txt')] = None
        previous_js = destination / 'include' / name / (name + 'API.js')
        if previous_js.is_file():
            current = validate(name, bit, mode)
            for adapter in identity(previous_js).get('adapters', {}):
                if Path(adapter).name != adapter or not adapter.endswith('.js'): raise ValueError('Invalid previous SDK adapter')
                if adapter not in current.get('adapters', {}): updates[previous_js.parent / adapter] = None
    previous = {path: path.read_bytes() if path.is_file() else None for path in updates}
    try:
        for path, content in updates.items():
            path.parent.mkdir(parents=True, exist_ok=True)
            if content is None:
                if path.exists(): path.unlink()
            else:
                temporary = path.with_name(path.name + '.wasm-publishing')
                temporary.write_bytes(content)
                os.replace(temporary, path)
        # Keep a configured CMake build's snapshot current after its own successful publication.
        baseline_file = SDK_ROOT / '.wasm-baseline.json'
        if baseline_file.is_file():
            baseline = json.loads(baseline_file.read_text(encoding='utf-8'))
            baseline.update({path.relative_to(destination).as_posix(): None for path in updates})
            for relative in baseline:
                file = destination / relative
                baseline[relative] = hashlib.sha256(file.read_bytes()).hexdigest() if file.is_file() else None
            baseline_file.write_text(json.dumps(baseline), encoding='utf-8')
    except BaseException:
        for path, content in previous.items():
            if content is None:
                if path.exists(): path.unlink()
            else: path.write_bytes(content)
        raise
    finally:
        for path in updates:
            temporary = path.with_name(path.name + '.wasm-publishing')
            if temporary.exists(): temporary.unlink()

if __name__ == '__main__':
    library = 'NetWork'
    root = ROOT

    parser = argparse.ArgumentParser(description='Prepare and publish the CMake Wasm target ' + library)
    parser.add_argument('target', type=str.lower, choices=['wasm32', 'wasm64'])
    parser.add_argument('linkage', type=str.lower, choices=['lib', 'dll'])
    parser.add_argument('mode', type=str.lower, choices=['debug', 'release'])
    parser.add_argument('scope', type=str.lower, choices=['same', 'only', 'librely'], nargs='?', default='only')
    parser.add_argument('--output-root', type=Path)
    parser.add_argument('--librariesrely', help='Semicolon-separated prepared static link inputs')
    # CMake compiles through its own entry and uses these data/publication steps only.
    phase = parser.add_mutually_exclusive_group(required=True)
    phase.add_argument('--prepare-only', type=Path, help=argparse.SUPPRESS)
    phase.add_argument('--publish-only', type=Path, help=argparse.SUPPRESS)
    parser.add_argument('--session', type=Path, help=argparse.SUPPRESS)
    parser.add_argument('--commit-to', type=Path, help=argparse.SUPPRESS)
    parser.add_argument('--emscripten-root', type=Path, help=argparse.SUPPRESS)
    options = parser.parse_args()
    bits = int(options.target[4:])
    SDK_ROOT = (options.output_root or Path(os.environ.get('CLOUD_REBUILD_SDK_ROOT') or str(root))).resolve()
    lock = None
    lockfile = None

    def Compiler():
        installation = options.emscripten_root.resolve().parents[1] if options.emscripten_root else locate_sdk(root)
        compiler = installation / 'upstream/emscripten'
        for name in ('emcc.py', 'em++.py', 'emar.py'):
            if not (compiler / name).is_file(): raise ValueError('Missing Emscripten tool: ' + str(compiler / name))
        config = Path(os.environ.get('EM_CONFIG') or str(installation / '.emscripten')).resolve()
        if not config.is_file(): raise ValueError('Activate the selected Emscripten SDK: ' + str(config))
        environment = dict(os.environ, EMSDK=str(installation), EM_CONFIG=str(config), EMSDK_PYTHON=sys.executable, PYTHONUTF8='1')
        environment['PATH'] = os.pathsep.join([str(Path(sys.executable).parent), str(compiler), environment.get('PATH', '')])
        output = subprocess.check_output([sys.executable, str(compiler / 'emcc.py'), '--version'], env=environment, stderr=subprocess.STDOUT).decode('utf-8', errors='replace')
        version = next((line for line in output.splitlines() if line.startswith('emcc ')), '')
        if not re.search(r'\b3\.1\.74(?:-git)?(?:\s|$)', version): raise ValueError('Prepared vendors require Emscripten 3.1.74: ' + version)
        print('[wasm] Python ' + sys.executable + '\n[wasm] Emscripten ' + str(compiler) + '\n[wasm] ' + version)
        return compiler, environment, version

    try:
        compiler, environment, version = Compiler()
        inherited = options.session or os.environ.get('CLOUD_WASM_SESSION')
        destination = options.commit_to or (None if inherited else SDK_ROOT)
        if options.publish_only and not inherited:
            raise ValueError('Missing prepared Wasm build session')
        directory = options.prepare_only or options.publish_only
        directory = directory.resolve()
        directory.mkdir(parents=True, exist_ok=True)
        if inherited:
            session = Path(inherited).resolve()
            state = json.loads(session.read_text(encoding='utf-8'))
            SDK_ROOT = Path(state['sdk']).resolve()
        else:
            lockfile = destination / 'lib/WasmBuild.lock'
            lockfile.parent.mkdir(parents=True, exist_ok=True)
            lock = os.open(str(lockfile), os.O_CREAT | os.O_EXCL | os.O_WRONLY)
            stage_sdk(directory / 'sdk')
            SDK_ROOT = directory / 'sdk'
            marker = lockfile
            if options.prepare_only:
                # Configure exits before CMake builds. Publication locks and checks the snapshot again.
                os.close(lock)
                lockfile.unlink()
                lock = None
                marker = directory / 'batch.lock'
                marker.write_text(library, encoding='utf-8')
            session = directory / 'session.json'
            state = dict(sdk=str(SDK_ROOT), origin=str(destination.resolve()), bits=bits, mode=options.mode, nodes={}, active=[], lock=str(marker))
            session.write_text(json.dumps(state), encoding='utf-8')
        os.environ['CLOUD_WASM_SESSION'] = str(session)
        environment.update(CLOUD_WASM_SESSION=str(session), CLOUD_WASM_PARENT=library,
                           CLOUD_REBUILD_PYTHON=sys.executable, CLOUD_REBUILD_SDK_ROOT=SDK_ROOT.as_posix(),
                           XUEYELINGSHUANG=root.as_posix() + '/')
        # Dependencies use their own src/temp/<library> directory.
        environment.pop('WASM_BUILD_ROOT', None)
        if not options.publish_only:
            if session_node(session, library, options.linkage, bits, options.mode, options.scope,
                                os.environ.get('CLOUD_WASM_PARENT')):
                sys.exit(0)
            environment['CLOUD_REBUILD_PRIVATE_INCLUDE'] = (directory / 'include').as_posix()
            prepare_before(session, library, options.target, options.linkage, options.mode, options.scope, environment)
        inputs = build_inputs(library, bits, options.mode, options.linkage, options.scope, directory)
        check_librariesrely(prepared_inputs(library)['librariesrely'], inputs)
        check_librariesrely(options.librariesrely, inputs, state.get('origin', str(SDK_ROOT)))
        planned = dict(BUILD_LINKAGES)
        conversions = directory / (library + '-conversions.json')
        conversions.write_text(json.dumps(inputs['conversions']), encoding='utf-8')
        if options.prepare_only:
            # One CMake call prepares before dependencies and writes all validated inputs.
            values = dict(sources=inputs['sources'], includes=inputs['includes'], definitions=inputs['definitions'],
                          archives=inputs['archives'], vendors=inputs['vendor_paths'], runtime=inputs['runtime'],
                          session=[session], conversions=[conversions])
            text = ''
            for key, items in values.items():
                text += 'set(wasm_' + key + '\n' + ''.join('  [==[' + str(item).replace('\\', '/') + ']==]\n' for item in items) + ')\n'
            (directory / (library + '-inputs.cmake')).write_text(text, encoding='utf-8')
            sys.exit(0)
        publish(library, directory, bits, options.mode, version, compiler, inputs['vendors'])
        complete_node(session, library)
        if destination:
            if options.publish_only:
                destination = destination.resolve()
                lockfile = destination / 'lib/WasmBuild.lock'
                lockfile.parent.mkdir(parents=True, exist_ok=True)
                lock = os.open(str(lockfile), os.O_CREAT | os.O_EXCL | os.O_WRONLY)
                validate_staged_origin(destination)
            publish_tree(destination, planned, bits, options.mode)
        sys.exit(0)
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as error:
        wasm_message('[wasm] ' + library + ' FAILED: ' + str(error), '31')
        sys.exit(1)
    finally:
        if lock is not None:
            os.close(lock)
            lockfile.unlink()

]====])
    set(wasm_driver "${CMAKE_CURRENT_BINARY_DIR}/NetWork-sdk-inputs.py")
    file(WRITE "${wasm_driver}" "${wasm_sdk_support}")
    set(wasm_prepare "${CMAKE_COMMAND}" -E env "CMAKE_WASM_REPOSITORY_ROOT=${wasm_root}"
        "${wasm_python}" "${wasm_driver}"
        "${BIT}" "${DLLLIB}" "${DEBUGRELEASE}" "${ALLSAME}" --emscripten-root "${EMSCRIPTEN_ROOT_PATH}")
    if(DEFINED LIBRARIESRELY)
        string(REPLACE ";" "\\;" wasm_librariesrely "${LIBRARIESRELY}")
        list(APPEND wasm_prepare "--librariesrely=${wasm_librariesrely}")
    endif()
    # Refresh private headers when any owned header changes, including SDK-only entries.
    file(GLOB_RECURSE wasm_input_files CONFIGURE_DEPENDS "${wasm_root}/src/NetWork/NetWork/src/*")
    set(wasm_header_inputs ${wasm_input_files})
    list(FILTER wasm_header_inputs INCLUDE REGEX "\\.([hH]|[hH][pP][pP]|[hH][hH]|[iI][nN][lL]|[iI][nN][cC])$")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${wasm_header_inputs})
    set(wasm_header_inventory "${CMAKE_CURRENT_BINARY_DIR}/NetWorkSdkHeaders.txt")
    string(REPLACE ";" "\n" wasm_header_names "${wasm_header_inputs}")
    file(GENERATE OUTPUT "${wasm_header_inventory}" CONTENT "${wasm_header_names}\n")
    execute_process(COMMAND ${wasm_prepare} --output-root "${WASM_SDK_ROOT}"
        --prepare-only "${CMAKE_CURRENT_BINARY_DIR}" RESULT_VARIABLE wasm_status)
    if(NOT wasm_status EQUAL 0)
        message(FATAL_ERROR "Wasm parameter, toolchain or dependency preparation failed")
    endif()
    include("${CMAKE_CURRENT_BINARY_DIR}/NetWork-inputs.cmake")
    if(DLLLIB STREQUAL "lib")
        add_library(NetWork STATIC ${wasm_sources})
        add_library(NetWorkWasmCore ALIAS NetWork)
        set_target_properties(NetWork PROPERTIES PREFIX "" SUFFIX ".a")
    else()
        add_executable(NetWork ${wasm_sources})
        set_target_properties(NetWork PROPERTIES SUFFIX ".js")
    endif()
    # A successful archive/link is required even when only an unused public header changed.
    set(wasm_publish_dependency "${CMAKE_CURRENT_BINARY_DIR}/NetWorkSdkHeaders.cpp")
    add_custom_command(OUTPUT "${wasm_publish_dependency}"
        COMMAND "${CMAKE_COMMAND}" -E touch "${wasm_publish_dependency}"
        DEPENDS ${wasm_header_inputs} "${wasm_header_inventory}" "${CMAKE_CURRENT_LIST_FILE}"
        VERBATIM)
    target_sources(NetWork PRIVATE "${wasm_publish_dependency}")
    set_target_properties(NetWork PROPERTIES DEBUG_POSTFIX "" ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
    foreach(wasm_config DEBUG RELEASE)
        set_target_properties(NetWork PROPERTIES
            ARCHIVE_OUTPUT_DIRECTORY_${wasm_config} "${CMAKE_CURRENT_BINARY_DIR}"
            RUNTIME_OUTPUT_DIRECTORY_${wasm_config} "${CMAKE_CURRENT_BINARY_DIR}")
    endforeach()
    if(DEBUGRELEASE STREQUAL "debug")
        set_target_properties(NetWork PROPERTIES OUTPUT_NAME NetWorkd)
        set(wasm_optimization -O0 -g1)
    else()
        set_target_properties(NetWork PROPERTIES OUTPUT_NAME NetWork)
        set(wasm_optimization -O2)
    endif()
    target_compile_features(NetWork PUBLIC cxx_std_11)
    target_compile_definitions(NetWork PUBLIC STATIC_LIB PRIVATE ${wasm_definitions})
    # Keep local quoted headers separate from system <...> lookup on Windows hosts.
    set(wasm_local_source "${wasm_root}/src/NetWork/NetWork/src")
    list(REMOVE_ITEM wasm_includes "${wasm_local_source}")
    target_include_directories(NetWork PUBLIC ${wasm_includes})
    target_compile_options(NetWork PRIVATE "-iquote${wasm_local_source}")
    target_compile_options(NetWork PRIVATE -fexceptions -fPIC "-sMEMORY64=${wasm_memory64}" ${wasm_optimization})
    if(DLLLIB STREQUAL "dll")
        set(wasm_initial_memory 16777216)
        set(wasm_maximum_memory 134217728)
        if(DEFINED WASM_BUILD_INITIAL_MEMORY)
            set(wasm_initial_memory "${WASM_BUILD_INITIAL_MEMORY}")
        endif()
        if(DEFINED WASM_BUILD_MAXIMUM_MEMORY)
            set(wasm_maximum_memory "${WASM_BUILD_MAXIMUM_MEMORY}")
        endif()
        file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/NetWork-environment.js"
            "var WebAssembly = Module['wasmApi'] || globalThis.WebAssembly;\n"
            "var performance = Module['performance'] || globalThis.performance;\n")
        target_link_options(NetWork PRIVATE --no-entry -fexceptions "-sMEMORY64=${wasm_memory64}" ${wasm_optimization}
            -sEXPORT_KEEPALIVE=1 "-sEXPORTED_FUNCTIONS=[\"_malloc\",\"_free\"]"
            --pre-js "${CMAKE_CURRENT_BINARY_DIR}/NetWork-environment.js"
            -sASSERTIONS=0 -sMODULARIZE=1 -sEXPORT_NAME=createNetWork -sENVIRONMENT=web -sFILESYSTEM=0
            -sALLOW_MEMORY_GROWTH=1 "-sINITIAL_MEMORY=${wasm_initial_memory}" "-sMAXIMUM_MEMORY=${wasm_maximum_memory}"
            -sSTACK_SIZE=1048576 -sDISABLE_EXCEPTION_CATCHING=0 -sALLOW_TABLE_GROWTH=1
            "-sEXPORTED_RUNTIME_METHODS=[\"addFunction\",\"removeFunction\"]")
        if(wasm_bits STREQUAL "64")
            target_link_options(NetWork PRIVATE "-sSIGNATURE_CONVERSIONS=@${wasm_conversions}")
        endif()
        if(WASM_BUILD_BIGINT)
            target_link_options(NetWork PRIVATE -sWASM_BIGINT=1)
        endif()
        if(wasm_runtime)
            foreach(wasm_bridge IN LISTS WASM_BUILD_RUNTIME_JS_LIBRARY)
                target_link_options(NetWork PRIVATE --js-library "${wasm_root}/src/NetWork/${wasm_bridge}")
            endforeach()
        endif()
        target_link_libraries(NetWork PRIVATE -Wl,--whole-archive ${wasm_archives} -Wl,--no-whole-archive
            -Wl,--start-group ${wasm_vendors} -Wl,--end-group)
    else()
        target_link_libraries(NetWork INTERFACE ${wasm_archives} ${wasm_vendors})
    endif()
    if(WASM_SDK_PUBLISH)
        set(wasm_commit_arguments)
        if(NOT DEFINED ENV{CLOUD_WASM_SESSION})
            set(wasm_commit_arguments --commit-to "${WASM_SDK_ROOT}")
        endif()
        add_custom_command(TARGET NetWork POST_BUILD COMMAND ${wasm_prepare}
            --session "${wasm_session}" --publish-only "${CMAKE_CURRENT_BINARY_DIR}"
            ${wasm_commit_arguments} VERBATIM)
    endif()
    return()
endif()

# Native SDK entry: before/version prepares dependencies; CMake builds this library only.
cmake_minimum_required(VERSION 3.15)
if(NOT BIT MATCHES "^(32|64|arm32|arm64)$")
    message(FATAL_ERROR "Set BIT to 32, 64, arm32 or arm64")
endif()
if(NOT DLLLIB MATCHES "^(dll|lib)$")
    message(FATAL_ERROR "Set DLLLIB to dll or lib")
endif()
if(DEBUGRELEASE STREQUAL "debug")
    set(native_configuration Debug)
elseif(DEBUGRELEASE STREQUAL "release")
    set(native_configuration Release)
else()
    message(FATAL_ERROR "Set DEBUGRELEASE to debug or release")
endif()
if(CMAKE_BUILD_TYPE AND NOT CMAKE_BUILD_TYPE STREQUAL native_configuration)
    message(FATAL_ERROR "CMAKE_BUILD_TYPE disagrees with DEBUGRELEASE; use a separate build directory")
endif()
set(CMAKE_BUILD_TYPE "${native_configuration}" CACHE STRING "Prepared SDK configuration" FORCE)
# Xcode also uses the one configuration of the separately prepared dependency SDK.
set(CMAKE_CONFIGURATION_TYPES "${native_configuration}" CACHE STRING "Prepared SDK configuration" FORCE)

# Explicit NDK/Apple/Linux toolchains own their compiler, sysroot and target flags.
if(CMAKE_TOOLCHAIN_FILE OR CMAKE_SYSTEM_NAME STREQUAL "Android")
elseif(CMAKE_HOST_APPLE OR CMAKE_SYSTEM_NAME MATCHES "^(Darwin|iOS)$")
    if(BIT STREQUAL "64")
        set(native_apple_arch x86_64)
    elseif(BIT STREQUAL "arm64")
        set(native_apple_arch arm64)
    else()
        message(FATAL_ERROR "Apple targets require BIT=64 or arm64")
    endif()
    if(NOT CMAKE_OSX_ARCHITECTURES)
        set(CMAKE_OSX_ARCHITECTURES "${native_apple_arch}" CACHE STRING "Apple target architecture")
    endif()
elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    cmake_host_system_information(RESULT native_host_arch QUERY OS_PLATFORM)
    string(TOLOWER "${native_host_arch}" native_host_arch)
    if(BIT STREQUAL "32" OR BIT STREQUAL "64")
        if(NOT native_host_arch MATCHES "^(x86_64|amd64|i[3-6]86|x86)$")
            message(FATAL_ERROR "An x86 cross toolchain is required on this host")
        endif()
        string(APPEND CMAKE_C_FLAGS " -m${BIT}")
        string(APPEND CMAKE_CXX_FLAGS " -m${BIT}")
    elseif(BIT STREQUAL "arm32" AND NOT native_host_arch MATCHES "^arm(v[5-8].*)?$")
        set(CMAKE_SYSTEM_NAME Linux)
        set(CMAKE_SYSTEM_PROCESSOR arm)
        if(NOT CMAKE_C_COMPILER)
            set(CMAKE_C_COMPILER arm-linux-gnueabihf-gcc)
        endif()
        if(NOT CMAKE_CXX_COMPILER)
            set(CMAKE_CXX_COMPILER arm-linux-gnueabihf-g++)
        endif()
    elseif(BIT STREQUAL "arm64" AND NOT native_host_arch MATCHES "^(aarch64|arm64)$")
        set(CMAKE_SYSTEM_NAME Linux)
        set(CMAKE_SYSTEM_PROCESSOR aarch64)
        if(NOT CMAKE_C_COMPILER)
            set(CMAKE_C_COMPILER aarch64-linux-gnu-gcc)
        endif()
        if(NOT CMAKE_CXX_COMPILER)
            set(CMAKE_CXX_COMPILER aarch64-linux-gnu-g++)
        endif()
    endif()
elseif(CMAKE_HOST_WIN32)
    message(FATAL_ERROR "Windows uses before + rebuild or Visual Studio; native CMake is for other target platforms")
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "iOS" AND NOT DEFINED CMAKE_TRY_COMPILE_TARGET_TYPE)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
endif()
project(NetWork LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_SYSTEM_NAME MATCHES "^(Linux|Android|Darwin|iOS)$")
    message(FATAL_ERROR "Unsupported native CMake target; Windows uses rebuild or Visual Studio")
endif()
if(DEFINED EXPECTED_TARGET_SYSTEM AND NOT CMAKE_SYSTEM_NAME STREQUAL EXPECTED_TARGET_SYSTEM)
    message(FATAL_ERROR "The toolchain target disagrees with EXPECTED_TARGET_SYSTEM")
endif()
if(BIT STREQUAL "32" OR BIT STREQUAL "arm32")
    set(native_pointer_bytes 4)
else()
    set(native_pointer_bytes 8)
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL native_pointer_bytes)
    message(FATAL_ERROR "BIT disagrees with the actual compiler pointer size")
endif()
if(APPLE)
    if(BIT STREQUAL "arm64")
        set(native_apple_arch arm64)
    elseif(BIT STREQUAL "64")
        set(native_apple_arch x86_64)
    else()
        message(FATAL_ERROR "Apple targets require BIT=64 or arm64")
    endif()
    if(NOT CMAKE_OSX_ARCHITECTURES STREQUAL native_apple_arch)
        message(FATAL_ERROR "BIT disagrees with CMAKE_OSX_ARCHITECTURES; prepare each ABI separately")
    endif()
endif()
if(ANDROID)
    if(BIT STREQUAL "32")
        set(native_android_abi x86)
    elseif(BIT STREQUAL "64")
        set(native_android_abi x86_64)
    elseif(BIT STREQUAL "arm32")
        set(native_android_abi armeabi-v7a)
    else()
        set(native_android_abi arm64-v8a)
    endif()
    set(native_resolved_abi "${CMAKE_ANDROID_ARCH_ABI}")
    if(NOT native_resolved_abi)
        set(native_resolved_abi "${ANDROID_ABI}")
    endif()
    if(NOT native_resolved_abi STREQUAL native_android_abi)
        message(FATAL_ERROR "BIT disagrees with the selected Android NDK ABI")
    endif()
endif()
# Check the instruction set, calling convention and pointer width used by both compilers.
if(BIT STREQUAL "32")
    set(native_arch_condition "defined(__i386__) || defined(_M_IX86)")
elseif(BIT STREQUAL "64")
    set(native_arch_condition "defined(__x86_64__) || defined(_M_X64)")
elseif(BIT STREQUAL "arm32")
    set(native_arch_condition "defined(__arm__) && defined(__ARMEL__) && defined(__ARM_ARCH_7A__)")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        string(APPEND native_arch_condition " && defined(__ARM_PCS_VFP)")
    elseif(ANDROID)
        string(APPEND native_arch_condition " && !defined(__ARM_PCS_VFP)")
    endif()
else()
    set(native_arch_condition "(defined(__aarch64__) || defined(__arm64__)) && defined(__AARCH64EL__)")
endif()
if(ANDROID)
    set(native_os_condition "defined(__ANDROID__)")
elseif(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(native_os_condition "defined(__APPLE__) && defined(__ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__)")
elseif(APPLE)
    set(native_os_condition "defined(__APPLE__) && defined(__ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__)")
else()
    set(native_os_condition "defined(__linux__) && !defined(__ANDROID__)")
endif()
include(CheckCSourceCompiles)
include(CheckCXXSourceCompiles)
set(native_saved_try_compile "${CMAKE_TRY_COMPILE_TARGET_TYPE}")
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(native_abi_probe "#if !(${native_arch_condition}) || !(${native_os_condition})\n#error Wrong target ABI\n#endif\ntypedef char nativePointerWidth[(sizeof(void*) == ${native_pointer_bytes}) ? 1 : -1];\nint nativeAbiCheck(void) { return 0; }")
unset(NATIVE_REQUESTED_C_ABI_MATCHES CACHE)
unset(NATIVE_REQUESTED_CXX_ABI_MATCHES CACHE)
check_c_source_compiles("${native_abi_probe}" NATIVE_REQUESTED_C_ABI_MATCHES)
check_cxx_source_compiles("${native_abi_probe}" NATIVE_REQUESTED_CXX_ABI_MATCHES)
if(native_saved_try_compile)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE "${native_saved_try_compile}")
else()
    unset(CMAKE_TRY_COMPILE_TARGET_TYPE)
endif()
if(NOT NATIVE_REQUESTED_C_ABI_MATCHES OR NOT NATIVE_REQUESTED_CXX_ABI_MATCHES)
    message(FATAL_ERROR "Both NetWork compilers must match the SDK for BIT=${BIT}")
endif()

get_filename_component(native_repository "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
set(native_default_sdk "${native_repository}")
if(DEFINED ENV{CLOUD_REBUILD_SDK_ROOT} AND NOT "$ENV{CLOUD_REBUILD_SDK_ROOT}" STREQUAL "")
    set(native_default_sdk "$ENV{CLOUD_REBUILD_SDK_ROOT}")
endif()
set(SDK_ROOT "${native_default_sdk}" CACHE PATH "Target SDK prepared by before/version")
get_filename_component(SDK_ROOT "${SDK_ROOT}" ABSOLUTE)
set(native_source "${CMAKE_CURRENT_SOURCE_DIR}/../NetWork/src")
file(GLOB native_sources CONFIGURE_DEPENDS "${native_source}/*.c" "${native_source}/*.cpp" "${native_source}/*.cc" "${native_source}/*.cxx")
if(NOT native_sources)
    message(FATAL_ERROR "No implementation sources found")
endif()
if(DLLLIB STREQUAL "lib")
    add_library(NetWork STATIC ${native_sources})
    target_compile_definitions(NetWork PUBLIC STATIC_LIB)
else()
    add_library(NetWork SHARED ${native_sources})
endif()
if(DLLLIB STREQUAL "dll" AND CMAKE_SYSTEM_NAME MATCHES "^(Linux|Android)$")
    target_link_options(NetWork PRIVATE "-Wl,--no-undefined")
endif()
set_target_properties(NetWork PROPERTIES POSITION_INDEPENDENT_CODE ON DEBUG_POSTFIX d
    ARCHIVE_OUTPUT_DIRECTORY "${SDK_ROOT}/lib" LIBRARY_OUTPUT_DIRECTORY "${SDK_ROOT}/lib")
foreach(native_config DEBUG RELEASE)
    set_target_properties(NetWork PROPERTIES
        ARCHIVE_OUTPUT_DIRECTORY_${native_config} "${SDK_ROOT}/lib"
        LIBRARY_OUTPUT_DIRECTORY_${native_config} "${SDK_ROOT}/lib")
endforeach()
target_include_directories(NetWork PUBLIC "${SDK_ROOT}/include")
target_compile_options(NetWork PRIVATE "$<$<CONFIG:Release>:-O2>" "$<$<CONFIG:Release>:-g>")
if(APPLE)
    set_target_properties(NetWork PROPERTIES MACOSX_RPATH ON INSTALL_NAME_DIR "@rpath")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set_target_properties(NetWork PROPERTIES BUILD_RPATH "$ORIGIN" INSTALL_RPATH "$ORIGIN")
endif()

# CloudRebuild or the IDE supplies the existing dependency list; never build dependencies here.
set(native_prepared_libraries)
foreach(native_dependency IN LISTS LIBRARIESRELY)
    if(NOT native_dependency)
        continue()
    endif()
    if(IS_ABSOLUTE "${native_dependency}")
        set(native_dependency_path "${native_dependency}")
    else()
        set(native_dependency_path "${SDK_ROOT}/lib/${native_dependency}")
    endif()
    if(NOT EXISTS "${native_dependency_path}" OR IS_DIRECTORY "${native_dependency_path}")
        message(FATAL_ERROR "Missing prepared dependency: ${native_dependency_path}; run before/version for this target first")
    endif()
    list(APPEND native_prepared_libraries "${native_dependency_path}")
endforeach()
if(native_prepared_libraries)
    if(CMAKE_SYSTEM_NAME MATCHES "^(Linux|Android)$")
        target_link_libraries(NetWork PUBLIC "-Wl,--start-group" ${native_prepared_libraries} "-Wl,--end-group")
    else()
        target_link_libraries(NetWork PUBLIC ${native_prepared_libraries})
    endif()
endif()

# Publish this library's headers only; before/CloudRebuild remains responsible for dependencies.
file(GLOB native_headers CONFIGURE_DEPENDS "${native_source}/*.h" "${native_source}/*.hpp" "${native_source}/*.inl")
if(DLLLIB STREQUAL "lib")
    set(native_macro "${native_source}/NetWorkMacroLib.h")
else()
    set(native_macro "${native_source}/NetWorkMacroDll.h")
endif()
if(NOT EXISTS "${native_macro}")
    set(native_macro "${native_source}/NetWorkMacro.h")
endif()
# SDK-only public headers must trigger a successful archive/link before publication.
# The inventory also changes when a header is added or removed.
set(native_header_inventory "${CMAKE_CURRENT_BINARY_DIR}/NetWorkSdkHeaders.txt")
string(REPLACE ";" "\n" native_header_names "${native_headers}")
file(GENERATE OUTPUT "${native_header_inventory}" CONTENT "${native_header_names}\n")
set(native_publish_dependency "${CMAKE_CURRENT_BINARY_DIR}/NetWorkSdkHeaders.cpp")
add_custom_command(OUTPUT "${native_publish_dependency}"
    COMMAND "${CMAKE_COMMAND}" -E touch "${native_publish_dependency}"
    DEPENDS ${native_headers} "${native_header_inventory}" "${CMAKE_CURRENT_LIST_FILE}"
        "${CMAKE_CURRENT_LIST_DIR}/after_NetWork.sh"
    VERBATIM)
target_sources(NetWork PRIVATE "${native_publish_dependency}")
add_custom_command(TARGET NetWork POST_BUILD
    COMMAND "${CMAKE_COMMAND}" "-DSOURCE_DIR=${native_source}"
        "-DDESTINATION_DIR=${SDK_ROOT}/include/NetWork" "-DMACRO_HEADER=${native_macro}"
        -P "${CMAKE_CURRENT_LIST_FILE}"
    VERBATIM)


find_package(Threads REQUIRED)
target_link_libraries(NetWork PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
# 独立源码或 SDK 消费工程在目标工具链上只链接探针，无需运行 ARM 程序。
function(network_link_arm_atomics target scope)
    string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" processor)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR
       (NOT processor MATCHES "^(arm|aarch64)" AND NOT BIT MATCHES "^arm(32|64)$"))
        return()
    endif()
    include(CheckCXXSourceCompiles)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE EXECUTABLE)
    set(CMAKE_CXX_STANDARD 11)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(probe [=[
        #include <atomic>
        #include <stdint.h>
        std::atomic<uint32_t> word(0);
        std::atomic<uint64_t> counter(0);
        std::atomic<void*> pointer(nullptr);
        int main(int argc, char** argv) {
            uint64_t expected = 0;
            counter.compare_exchange_strong(expected, static_cast<uint64_t>(argc));
            word.fetch_add(1);
            pointer.exchange(argv);
            return word.is_lock_free() && counter.is_lock_free() && pointer.is_lock_free() ? 0 : 1;
        }
    ]=])
    check_cxx_source_compiles("${probe}" LINUX_ARM_CXX_ATOMICS_LINK)
    if(NOT LINUX_ARM_CXX_ATOMICS_LINK)
        set(CMAKE_REQUIRED_LIBRARIES atomic)
        check_cxx_source_compiles("${probe}" LINUX_ARM_CXX_ATOMICS_LINK_WITH_LIBATOMIC)
        if(NOT LINUX_ARM_CXX_ATOMICS_LINK_WITH_LIBATOMIC)
            message(FATAL_ERROR "Cannot link target 32-bit, 64-bit and pointer atomics with this Linux ARM toolchain")
        endif()
        target_link_libraries(${target} ${scope} atomic)
    endif()
endfunction()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(NetWork PUBLIC rt)
    string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" net_work_processor)
    if(net_work_processor MATCHES "^(arm|aarch64)" OR BIT MATCHES "^arm(32|64)$")
        network_link_arm_atomics(NetWork PUBLIC)
    else()
        target_link_libraries(NetWork PUBLIC atomic)
    endif()
endif()

if(APPLE)
    find_library(native_security Security)
    if(NOT native_security)
        message(FATAL_ERROR "Target Security framework is required")
    endif()
    target_link_libraries(NetWork PUBLIC "${native_security}")
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
        find_library(native_proc proc)
        if(NOT native_proc)
            message(FATAL_ERROR "Target macOS libproc is required")
        endif()
        target_link_libraries(NetWork PUBLIC "${native_proc}")
    endif()
endif()
# Give consumers of this target a provider-specific header before the shared SDK path.
set(native_sender_include "${CMAKE_CURRENT_BINARY_DIR}/sender-include")
file(MAKE_DIRECTORY "${native_sender_include}/NetSender")
configure_file("${native_source}/NetSenderAPI.h" "${native_sender_include}/NetSender/NetSenderAPI.h" COPYONLY)
target_include_directories(NetWork BEFORE INTERFACE "$<BUILD_INTERFACE:${native_sender_include}>")

# CloudRebuild defers the after hook until its final header/Macro copy; direct CMake runs it here.
option(CLOUD_REBUILD_DEFER_AFTER "Let the outer build driver run after following SDK publication" OFF)
if(NOT CLOUD_REBUILD_DEFER_AFTER AND NOT "$ENV{CLOUD_REBUILD_DEFER_AFTER}" STREQUAL "1")
    find_program(native_after_shell NAMES bash REQUIRED)
    add_custom_command(TARGET NetWork POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E env "CLOUD_REBUILD_SDK_ROOT=${SDK_ROOT}"
            "${native_after_shell}" "${CMAKE_CURRENT_LIST_DIR}/after_NetWork.sh"
        VERBATIM)
endif()