import os
import tempfile
import unittest
from unittest.mock import patch

from desktop.github_ai.models import download_model


class FakeResponse:
    def __init__(self, payload):
        self.payload = payload
        self.headers = {"Content-Length": str(len(payload))}

    def __enter__(self):
        return self

    def __exit__(self, *_args):
        return None

    def geturl(self):
        return "https://models.example/model.gguf"

    def read(self, _size):
        payload, self.payload = self.payload, b""
        return payload


class ModelDownloadTests(unittest.TestCase):
    def test_downloads_and_checks_gguf_magic(self):
        with tempfile.TemporaryDirectory() as directory:
            with (
                patch.dict(os.environ, {"LOCALAPPDATA": directory}),
                patch(
                    "desktop.github_ai.models.urllib.request.urlopen",
                    return_value=FakeResponse(b"GGUFweights"),
                ),
            ):
                path = download_model("https://models.example/model.gguf")
            with open(path, "rb") as model:
                self.assertEqual(model.read(), b"GGUFweights")

    def test_rejects_non_model_response_and_removes_partial_file(self):
        with tempfile.TemporaryDirectory() as directory:
            with (
                patch.dict(os.environ, {"LOCALAPPDATA": directory}),
                patch(
                    "desktop.github_ai.models.urllib.request.urlopen",
                    return_value=FakeResponse(b"<html>not a model</html>"),
                ),
            ):
                with self.assertRaisesRegex(ValueError, "GGUF"):
                    download_model("https://models.example/model.gguf")
            model_dir = os.path.join(directory, "ObsidianGitHubAI", "models")
            self.assertEqual(os.listdir(model_dir), [])

    def test_rejects_non_https_links(self):
        with self.assertRaisesRegex(ValueError, "HTTPS"):
            download_model("http://models.example/model.gguf")


if __name__ == "__main__":
    unittest.main()
