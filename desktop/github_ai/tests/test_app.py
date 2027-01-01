import pathlib
import subprocess
import sys
import unittest


class AppImportTests(unittest.TestCase):
    def test_app_imports_when_loaded_without_package_context(self):
        repo_root = pathlib.Path(__file__).resolve().parents[3]
        app_path = pathlib.Path(__file__).resolve().parents[1] / "app.py"
        loader = (
            "import pathlib, sys\n"
            "app_path = sys.argv[1]\n"
            "namespace = {'__file__': app_path, '__name__': '_app_import_test', "
            "'__package__': None}\n"
            "exec(compile(pathlib.Path(app_path).read_bytes(), app_path, 'exec'), namespace)\n"
        )
        subprocess.run(
            [sys.executable, "-c", loader, str(app_path)],
            cwd=repo_root,
            check=True,
            capture_output=True,
            text=True,
        )


if __name__ == "__main__":
    unittest.main()
