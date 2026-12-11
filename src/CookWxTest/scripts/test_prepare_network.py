"""Filesystem failure tests only; real SDK validation is exercised separately."""
import importlib.util
from pathlib import Path
import shutil
import tempfile
import unittest
from unittest.mock import patch

REPOSITORY = Path(__file__).resolve().parents[3]


class SdkRollbackTest(unittest.TestCase):
    def exercise(self, rollback_fails, install_fails=True, cold=False):
        temporary = REPOSITORY / 'src/temp/CookWxTest'
        temporary.mkdir(parents=True, exist_ok=True)
        root = Path(tempfile.mkdtemp(prefix='prepare-rollback-', dir=str(temporary)))
        spec = importlib.util.spec_from_file_location('cook_prepare', REPOSITORY / 'src/CookWx/scripts/rebuild_CookWx.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        module.ROOT, module.SOURCE = root, root / 'src/CookWx'
        source = module.SOURCE / 'network'
        common = root / 'common/CookWx'
        source.mkdir(parents=True)
        (source / 'NetWxClient.js').write_bytes(b'handwritten adapter')
        cache = module.SOURCE / 'cache'
        if not cold:
            cache.mkdir()
            (cache / 'NetPeerAPI.js').write_bytes(b'previous sdk')
            (cache / 'NetPeerd.wasm').write_bytes(b'stale debug binary')
        for library in ('Account', 'NetPeer'):
            headers = root / 'include' / library
            headers.mkdir(parents=True)
            (headers / (library + 'API.js')).write_bytes(b'new sdk')
            (root / 'lib').mkdir(exist_ok=True)
            (root / 'lib' / (library + '.wasm')).write_bytes(b'fixture wasm')
        (root / 'include/Account/AccountProtocol.js').write_bytes(b'protocol')
        class Driver:
            def validate(self, name, *args, **kwargs):
                return {'entryAlias': 'NetSender', 'wasm': name + '.wasm'}
        original_replace = module.replace_directory
        def replace(source_path, destination):
            if install_fails and destination == cache and (source_path.name == 'staged-0' or rollback_fails and source_path.name == 'previous-0'):
                raise PermissionError('controlled directory sharing failure')
            original_replace(source_path, destination)
        try:
            with patch.object(module, 'build_wire'), patch.object(module, 'pack_modules'), patch.object(module, 'sdk_driver', return_value=Driver()), patch.object(module, 'replace_directory', side_effect=replace):
                if install_fails:
                    with self.assertRaises(OSError):
                        module.prepare_sdk(sdk_root=root)
                else:
                    module.prepare_sdk(sdk_root=root)
            self.assertFalse(common.exists(), 'SDK preparation must never recreate common/CookWx')
            self.assertEqual((source / 'NetWxClient.js').read_bytes(), b'handwritten adapter')
            if cold and install_fails:
                self.assertFalse(cache.exists())
                return
            if rollback_fails:
                backups = list((root / 'src/temp/CookWx').glob('cache-*/previous-0/NetPeerAPI.js'))
                self.assertEqual(len(backups), 1)
                self.assertEqual(backups[0].read_bytes(), b'previous sdk')
            else:
                self.assertEqual((cache / 'NetPeerd.wasm').exists(), install_fails)
                self.assertEqual((cache / 'NetPeerAPI.js').read_bytes(), b'previous sdk' if install_fails else b'new sdk')
                self.assertEqual(list((root / 'src/temp/CookWx').iterdir()), [])
        finally:
            self.assertTrue(root.resolve().is_relative_to(temporary.resolve()))
            shutil.rmtree(root)

    def test_failed_install_restores_source(self):
        self.exercise(False)

    def test_failed_rollback_preserves_original_backup(self):
        self.exercise(True)

    def test_create_missing_cache(self):
        self.exercise(False, False, cold=True)

    def test_cold_failure_leaves_no_cache(self):
        self.exercise(False, cold=True)

    def test_success_does_not_publish_to_common(self):
        self.exercise(False, False)


if __name__ == '__main__':
    unittest.main()
