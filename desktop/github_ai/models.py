import os
import re
import urllib.error
import urllib.parse
import urllib.request


DEFAULT_MODEL_URL = (
    "https://huggingface.co/Qwen/Qwen2.5-Coder-3B-Instruct-GGUF/resolve/main/"
    "qwen2.5-coder-3b-instruct-q4_k_m.gguf"
)


def models_directory():
    base = os.environ.get("LOCALAPPDATA") or os.path.join(
        os.path.expanduser("~"), ".local", "share"
    )
    directory = os.path.join(base, "ObsidianGitHubAI", "models")
    os.makedirs(directory, exist_ok=True)
    return directory


def download_model(url, progress=None):
    url = url.strip()
    parsed = urllib.parse.urlparse(url)
    if parsed.scheme != "https" or not parsed.netloc:
        raise ValueError("Enter a direct HTTPS link to a GGUF model")

    name = os.path.basename(urllib.parse.unquote(parsed.path)) or "model.gguf"
    name = re.sub(r"[^A-Za-z0-9._-]", "_", name)
    if not name.lower().endswith(".gguf"):
        name += ".gguf"
    directory = models_directory()
    target = os.path.join(directory, name)
    partial = target + ".part"
    request = urllib.request.Request(
        url, headers={"User-Agent": "Obsidian-GitHub-AI"}
    )
    downloaded = 0
    try:
        with urllib.request.urlopen(request, timeout=30) as response, open(partial, "wb") as out:
            if urllib.parse.urlparse(response.geturl()).scheme != "https":
                raise ValueError("Model download redirected to a non-HTTPS URL")
            total = int(response.headers.get("Content-Length", "0") or "0")
            header = bytearray()
            while True:
                chunk = response.read(1024 * 1024)
                if not chunk:
                    break
                if len(header) < 4:
                    header.extend(chunk[: 4 - len(header)])
                    if len(header) == 4 and bytes(header) != b"GGUF":
                        raise ValueError("Link did not return a GGUF model file")
                out.write(chunk)
                downloaded += len(chunk)
                if progress:
                    progress(downloaded, total)
        if bytes(header) != b"GGUF":
            raise ValueError("Downloaded file is not a GGUF model")
        os.replace(partial, target)
        return target
    except (urllib.error.URLError, TimeoutError) as error:
        try:
            os.remove(partial)
        except FileNotFoundError:
            pass
        raise RuntimeError(f"Model download failed: {error}") from error
    except Exception:
        try:
            os.remove(partial)
        except FileNotFoundError:
            pass
        raise
