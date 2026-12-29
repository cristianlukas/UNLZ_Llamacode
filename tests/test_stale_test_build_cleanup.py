import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
CLEANUP_SCRIPT = ROOT / "scripts" / "cleanup_stale_test_build_artifacts.py"


class StaleTestBuildCleanupTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.build = self.root / "build"
        self.debug = self.build / "Debug"
        self.debug.mkdir(parents=True)
        (self.build / "CMakeCache.txt").write_text(
            "BUILD_TESTS:BOOL=OFF\n", encoding="utf-8"
        )
        (self.build / "test_old.dir").mkdir()
        (self.build / "test_old.dir" / "obj.obj").write_bytes(b"object")
        (self.build / "qa_old.dir").mkdir()
        (self.debug / "test_old.exe").write_bytes(b"test exe")
        (self.debug / "test_old.pdb").write_bytes(b"test symbols")
        (self.debug / "LlamaCode.exe").write_bytes(b"active app")
        (self.debug / "LlamaCode.pdb").write_bytes(b"app symbols")
        self.tests_build = self.root / "build_tests"
        self.tests_build.mkdir()
        (self.tests_build / "keep.txt").write_text("test cache", encoding="utf-8")
        self.artifact = self.root / "artifacts" / "result.json"
        self.artifact.parent.mkdir()
        self.artifact.write_text("evidence", encoding="utf-8")

    def tearDown(self):
        self.temp.cleanup()

    def run_cleanup(self, *args):
        return subprocess.run(
            [sys.executable, str(CLEANUP_SCRIPT), "--root", str(self.root), *args],
            capture_output=True,
            text=True,
            check=False,
        )

    def test_default_is_dry_run(self):
        result = self.run_cleanup()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("Simulación", result.stdout)
        self.assertTrue((self.build / "test_old.dir" / "obj.obj").exists())
        self.assertTrue((self.debug / "test_old.exe").exists())

    def test_apply_removes_only_stale_test_targets(self):
        result = self.run_cleanup("--apply")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertFalse((self.build / "test_old.dir").exists())
        self.assertFalse((self.build / "qa_old.dir").exists())
        self.assertFalse((self.debug / "test_old.exe").exists())
        self.assertFalse((self.debug / "test_old.pdb").exists())
        self.assertTrue((self.debug / "LlamaCode.exe").exists())
        self.assertTrue((self.debug / "LlamaCode.pdb").exists())
        self.assertTrue((self.tests_build / "keep.txt").exists())
        self.assertTrue(self.artifact.exists())

    def test_refuses_to_clean_when_tests_are_enabled(self):
        (self.build / "CMakeCache.txt").write_text(
            "BUILD_TESTS:BOOL=ON\n", encoding="utf-8"
        )
        result = self.run_cleanup("--apply")
        self.assertEqual(result.returncode, 2)
        self.assertIn("BUILD_TESTS=OFF", result.stderr)
        self.assertTrue((self.build / "test_old.dir" / "obj.obj").exists())

    def test_windows_test_runner_uses_configurable_external_tree(self):
        script = (ROOT / "tests.bat").read_text(encoding="utf-8").lower()
        self.assertIn("lc_test_build_dir", script)
        self.assertIn("d:\\llamacode-build_tests", script)
        self.assertIn('"%test_build_dir%" --config %cfg%', script)
        self.assertIn('--test-dir "%test_build_dir%"', script)


if __name__ == "__main__":
    unittest.main()
