# Obsidian GitHub AI for Windows

A small Windows desktop app for editing GitHub repositories with a local GGUF
coding model. The model runs on the computer; repository access and commits use
the GitHub API. The app does not send source code to an AI service and never
pushes AI edits without the user clicking **Review & push**.

This Windows app ports the Android project's local-AI/GitHub workflow only; it
does not include the Android 3D studio or image-generation screens.

## Use

1. Download and run `ObsidianGitHubAI.exe` from the `Obsidian-GitHub-AI-Windows`
   GitHub Actions artifact. It is a portable, self-contained executable.
2. Create a fine-grained GitHub personal access token for only the repositories
   you want to edit. Grant **Contents: Read and write** and **Metadata: Read**.
   Paste the token into the app and connect. Windows encrypts the saved token
   for the current user with DPAPI.
3. Select a repository and branch.
4. Paste a direct HTTPS link to a GGUF model, or use the default Qwen2.5-Coder
   3B Q4_K_M link, then download and load it. The model is downloaded from the
   link you choose and stored under `%LOCALAPPDATA%\ObsidianGitHubAI\models`.
5. Ask the assistant to inspect or edit the selected repository. Review the
   diff shown in the app, then explicitly confirm **Review & push** to publish
   one GitHub commit.

The default 3B Q4 model is a practical CPU choice for a laptop with 16 GB RAM;
generation speed depends on the processor. Model weights are not bundled with
the executable. Check the model host's license and terms before downloading or
using a model.

The app only supports text files up to 1 MB for AI reads. Its assistant has no
shell or delete-file tool. Repository code is treated as untrusted input, and
pending edits remain local to the app until the user confirms the push.

## Build and test

```powershell
py -3.11 -m venv .venv
.\.venv\Scripts\Activate.ps1
pip install --extra-index-url https://abetlen.github.io/llama-cpp-python/whl/cpu `
  -r desktop\github_ai\requirements.txt pyinstaller
python -m unittest discover -s desktop\github_ai\tests
pyinstaller --noconfirm --clean --onefile --windowed --collect-all llama_cpp `
  --workpath desktop\github_ai\build --name ObsidianGitHubAI desktop\github_ai\app.py
```

The packaged executable contains the Python UI and llama.cpp runtime; it does
not contain model weights. A compatible GGUF model is downloaded separately
from its model-host link when the user requests it.
