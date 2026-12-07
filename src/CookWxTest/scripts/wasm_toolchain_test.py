"""Test tool selection boundaries without replacing the user's environment."""
from pathlib import Path
import os
import sys
import tempfile
import unittest
import types
from unittest import mock

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[3]
if os.name == 'nt':
    sys.path.insert(0, str(ROOT / 'src/DllTest/scripts'))
    import rebuild_DllTest as toolchain
else:
    entry = ROOT / 'src/DllTest/scripts/CMakeLists.txt'
    support = entry.read_text(encoding='utf-8').split('set(wasm_sdk_support [====[\n', 1)[1].split('\n]====])', 1)[0]
    toolchain = types.ModuleType('cmake_wasm_toolchain')
    toolchain.__file__ = str(entry)
    exec(compile(support, str(entry), 'exec'), toolchain.__dict__)


class ToolchainSelectionTest(unittest.TestCase):
    def setUp(self):
        parent = (ROOT / 'src/temp/DllTest').resolve()
        self.assertIn(ROOT.resolve(), parent.parents)
        parent.mkdir(parents=True, exist_ok=True)
        self.directory = tempfile.TemporaryDirectory(prefix='toolchain-test-', dir=str(parent))
        self.assertIn((ROOT / 'src/temp/DllTest').resolve(), Path(self.directory.name).resolve().parents)
        self.addCleanup(self.directory.cleanup)
        self.home = Path(self.directory.name)
        self.env = mock.patch.dict(os.environ, {'CLOUD_WASM_HOME': str(self.home)}, clear=True)
        self.env.start()
        self.addCleanup(self.env.stop)

    def sdk(self):
        path = self.home / 'emsdk-3.1.74/upstream/emscripten/emcc.py'
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text('')
        return path.parents[2]

    def test_default_managed_sdk_needs_no_emsdk_variable(self):
        sdk = self.sdk()
        self.assertEqual(toolchain.locate_sdk(ROOT), sdk)
        self.assertNotIn('EMSDK', os.environ)

    def test_explicit_invalid_sdk_does_not_fall_back(self):
        self.sdk()
        os.environ['EMSDK'] = str(self.home / 'wrong')
        with self.assertRaisesRegex(ValueError, 'Set EMSDK'):
            toolchain.locate_sdk(ROOT)

    def test_emscripten_subdirectory_is_not_a_sdk_root(self):
        sdk = self.sdk()
        os.environ['EMSDK'] = str(sdk / 'upstream/emscripten')
        with self.assertRaisesRegex(ValueError, 'SDK root'):
            toolchain.locate_sdk(ROOT)

    def test_missing_tools_are_reported_together(self):
        with mock.patch.object(toolchain, 'command_path', return_value=None):
            with self.assertRaises(ValueError) as result:
                toolchain.resolve(ROOT, report=False)
        self.assertIn('Set EMSDK', str(result.exception))
        self.assertIn('CMake', str(result.exception))
        self.assertIn('WASM_MAKE_PROGRAM', str(result.exception))

    def test_sdk_needs_an_activation_config(self):
        self.sdk()
        with mock.patch.object(toolchain, 'command_path', return_value=None):
            with self.assertRaisesRegex(ValueError, 'not activated'):
                toolchain.resolve(ROOT, report=False)

    def test_explicit_cmake_does_not_fall_back(self):
        sdk = self.sdk()
        (sdk / '.emscripten').write_text('')
        os.environ['CMAKE_COMMAND'] = str(self.home / 'missing-cmake')
        with mock.patch.object(toolchain, 'command_path', return_value=None):
            with self.assertRaisesRegex(ValueError, 'CMake'):
                toolchain.resolve(ROOT, report=False)

    def test_resolution_does_not_mutate_parent_environment(self):
        sdk = self.sdk()
        (sdk / '.emscripten').write_text('')
        before = dict(os.environ)
        outputs = [b'emcc 3.1.74\n', b'cmake version 3.31.6\n']
        with mock.patch.object(toolchain, 'command_path', return_value=str(self.home / 'cmake')):
            with mock.patch.object(toolchain, 'locate_make', return_value=str(self.home / 'make')):
                with mock.patch.object(toolchain.subprocess, 'check_output', side_effect=outputs):
                    result = toolchain.resolve(ROOT, report=False)
        self.assertEqual(dict(os.environ), before)
        self.assertEqual(result['env']['EMSDK'], str(sdk))
        self.assertEqual(result['env']['EMSDK_PYTHON'], sys.executable)

    def test_wrong_compiler_version_is_rejected(self):
        sdk = self.sdk()
        (sdk / '.emscripten').write_text('')
        with mock.patch.object(toolchain, 'command_path', return_value=str(self.home / 'cmake')):
            with mock.patch.object(toolchain, 'locate_make', return_value=str(self.home / 'make')):
                with mock.patch.object(toolchain.subprocess, 'check_output', return_value=b'emcc 3.1.740\n'):
                    with self.assertRaisesRegex(ValueError, 'requires Emscripten 3.1.74'):
                        toolchain.resolve(ROOT, report=False)

    def test_old_sanity_stamp_cannot_hide_a_wrong_compiler_version(self):
        sdk = self.sdk()
        (sdk / '.emscripten').write_text('')
        output = b'shared:INFO: old sanity: 3.1.74-git|old-location\nemcc 3.1.73\n'
        with mock.patch.object(toolchain, 'command_path', return_value=str(self.home / 'cmake')):
            with mock.patch.object(toolchain, 'locate_make', return_value=str(self.home / 'make')):
                with mock.patch.object(toolchain.subprocess, 'check_output', return_value=output):
                    with self.assertRaisesRegex(ValueError, 'requires Emscripten 3.1.74'):
                        toolchain.resolve(ROOT, report=False)

    def test_relocated_sdk_uses_the_actual_version_header(self):
        sdk = self.sdk()
        (sdk / '.emscripten').write_text('')
        output = b'shared:INFO: old sanity: 3.1.73|old-location\nemcc 3.1.74-git (hash)\n'
        with mock.patch.object(toolchain, 'command_path', return_value=str(self.home / 'cmake')):
            with mock.patch.object(toolchain, 'locate_make', return_value=str(self.home / 'make')):
                with mock.patch.object(toolchain.subprocess, 'check_output', side_effect=[output, b'cmake version 3.31.6\n']):
                    result = toolchain.resolve(ROOT, report=False)
        self.assertEqual(result['compiler'], 'emcc 3.1.74-git (hash)')


if __name__ == '__main__':
    unittest.main()
