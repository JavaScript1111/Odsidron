import difflib
import json
import os
import queue
import sys
import threading
import tkinter as tk
from tkinter import filedialog, messagebox, ttk

if __package__:
    from .agent import LocalModel, run_turn
    from .core import GitHubClient, RepoWorkspace
    from .models import DEFAULT_MODEL_URL, download_model
    from .token_store import protect_token, unprotect_token
else:
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from agent import LocalModel, run_turn
    from core import GitHubClient, RepoWorkspace
    from models import DEFAULT_MODEL_URL, download_model
    from token_store import protect_token, unprotect_token


APP_DIR = os.path.join(
    os.environ.get("LOCALAPPDATA") or os.path.expanduser("~"),
    "ObsidianGitHubAI",
)
SETTINGS_PATH = os.path.join(APP_DIR, "settings.json")


class GitHubAIApp:
    def __init__(self, root):
        self.root = root
        self.root.title("Obsidian GitHub AI")
        self.root.geometry("1024x760")
        self.root.minsize(820, 620)
        self.events = queue.Queue()
        self.busy = False
        self.client = None
        self.workspace = None
        self.model = None
        self.history = []
        self.repositories = {}
        self.last_diff_snapshot = None
        self.settings = self._load_settings()
        self._build_ui()
        self.root.after(100, self._poll_events)
        self.root.protocol("WM_DELETE_WINDOW", self._close)

    def _load_settings(self):
        try:
            with open(SETTINGS_PATH, "r", encoding="utf-8") as stream:
                settings = json.load(stream)
        except (OSError, ValueError):
            settings = {}
        try:
            settings["token"] = unprotect_token(settings.get("token", ""))
        except (ValueError, OSError):
            settings["token"] = ""
        return settings

    def _save_settings(self):
        os.makedirs(APP_DIR, exist_ok=True)
        values = {
            "token": protect_token(self.token_entry.get().strip()),
            "model_path": self.model_path.get(),
            "model_url": self.model_url.get(),
        }
        with open(SETTINGS_PATH, "w", encoding="utf-8") as stream:
            json.dump(values, stream)

    def _build_ui(self):
        root = ttk.Frame(self.root, padding=10)
        root.pack(fill="both", expand=True)
        root.columnconfigure(0, weight=1)
        root.rowconfigure(3, weight=1)

        github = ttk.LabelFrame(root, text="GitHub", padding=8)
        github.grid(row=0, column=0, sticky="ew", pady=(0, 8))
        github.columnconfigure(1, weight=1)
        ttk.Label(github, text="Personal access token").grid(row=0, column=0, sticky="w")
        self.token_entry = ttk.Entry(github, show="*", width=48)
        self.token_entry.grid(row=0, column=1, sticky="ew", padx=8)
        self.token_entry.insert(0, self.settings.get("token", ""))
        self.connect_button = ttk.Button(github, text="Connect", command=self._connect)
        self.connect_button.grid(row=0, column=2)
        self.account_label = ttk.Label(github, text="Token is kept encrypted on this PC")
        self.account_label.grid(row=1, column=0, columnspan=3, sticky="w", pady=(4, 0))
        ttk.Label(github, text="Repository").grid(row=2, column=0, sticky="w", pady=(6, 0))
        self.repo_combo = ttk.Combobox(github, state="readonly")
        self.repo_combo.grid(row=2, column=1, sticky="ew", padx=8, pady=(6, 0))
        self.repo_combo.bind("<<ComboboxSelected>>", self._repo_selected)
        self.branch_entry = ttk.Entry(github, width=20)
        self.branch_entry.insert(0, "main")
        self.branch_entry.grid(row=2, column=2, sticky="ew", pady=(6, 0))
        self.load_repo_button = ttk.Button(
            github, text="Load repository", command=self._load_repository
        )
        self.load_repo_button.grid(row=3, column=1, sticky="w", padx=8, pady=(6, 0))

        model_box = ttk.LabelFrame(root, text="Local coding model (GGUF)", padding=8)
        model_box.grid(row=1, column=0, sticky="ew", pady=(0, 8))
        model_box.columnconfigure(1, weight=1)
        ttk.Label(model_box, text="Direct GGUF download link").grid(row=0, column=0, sticky="w")
        self.model_url = ttk.Entry(model_box)
        self.model_url.grid(row=0, column=1, sticky="ew", padx=8)
        self.model_url.insert(0, self.settings.get("model_url", DEFAULT_MODEL_URL))
        self.download_button = ttk.Button(
            model_box, text="Download from link", command=self._download_model
        )
        self.download_button.grid(row=0, column=2)
        ttk.Label(model_box, text="Downloaded/selected file").grid(
            row=1, column=0, sticky="w", pady=(6, 0)
        )
        self.model_path = tk.StringVar(value=self.settings.get("model_path", ""))
        ttk.Entry(model_box, textvariable=self.model_path).grid(
            row=1, column=1, sticky="ew", padx=8, pady=(6, 0)
        )
        model_actions = ttk.Frame(model_box)
        model_actions.grid(row=1, column=2, sticky="e", pady=(6, 0))
        ttk.Button(model_actions, text="Choose file", command=self._choose_model).pack(
            side="left", padx=(0, 6)
        )
        self.load_model_button = ttk.Button(
            model_actions, text="Load model", command=self._load_model
        )
        self.load_model_button.pack(side="left")
        self.progress = ttk.Progressbar(model_box, mode="determinate", maximum=100)
        self.progress.grid(row=2, column=0, columnspan=3, sticky="ew", pady=(6, 0))

        self.status = tk.StringVar(
            value="Connect GitHub, choose a repository, then load a local model."
        )
        ttk.Label(root, textvariable=self.status, anchor="w").grid(
            row=2, column=0, sticky="ew", pady=(0, 6)
        )

        chat = ttk.LabelFrame(root, text="Local AI assistant", padding=8)
        chat.grid(row=3, column=0, sticky="nsew")
        chat.columnconfigure(0, weight=1)
        chat.rowconfigure(0, weight=1)
        self.output = tk.Text(chat, wrap="word", state="disabled", height=20)
        self.output.grid(row=0, column=0, sticky="nsew")
        scrollbar = ttk.Scrollbar(chat, command=self.output.yview)
        scrollbar.grid(row=0, column=1, sticky="ns")
        self.output.configure(yscrollcommand=scrollbar.set)
        self.prompt = tk.Text(chat, height=4, wrap="word")
        self.prompt.grid(row=1, column=0, sticky="ew", pady=(8, 0))
        self.send_button = ttk.Button(chat, text="Ask local AI", command=self._send)
        self.send_button.grid(row=1, column=1, sticky="se", padx=(8, 0), pady=(8, 0))
        self.pending_label = ttk.Label(chat, text="No pending changes")
        self.pending_label.grid(row=2, column=0, sticky="w", pady=(8, 0))
        push_row = ttk.Frame(chat)
        push_row.grid(row=2, column=1, sticky="e", pady=(8, 0))
        self.commit_entry = ttk.Entry(push_row, width=28)
        self.commit_entry.insert(0, "AI-assisted changes")
        self.commit_entry.pack(side="left", padx=(0, 6))
        self.push_button = ttk.Button(
            push_row, text="Review & push", command=self._push_changes, state="disabled"
        )
        self.push_button.pack(side="left")

    def _append(self, text):
        self.output.configure(state="normal")
        self.output.insert("end", text + "\n\n")
        self.output.see("end")
        self.output.configure(state="disabled")

    def _start_worker(self, work, done=None):
        if self.busy:
            return
        self.busy = True
        self._set_busy(True)

        def run():
            try:
                result = work()
                self.events.put(("done", result, done))
            except Exception as error:
                self.events.put(("error", str(error)))

        threading.Thread(target=run, daemon=True).start()

    def _set_busy(self, busy):
        self.busy = busy
        state = "disabled" if busy else "normal"
        for button in (
            self.connect_button,
            self.download_button,
            self.load_model_button,
            self.load_repo_button,
            self.send_button,
            self.push_button,
        ):
            if button is self.push_button and (
                not self.workspace or not self.workspace.changes
            ):
                button.configure(state="disabled")
            else:
                button.configure(state=state)

    def _poll_events(self):
        try:
            while True:
                event = self.events.get_nowait()
                if event[0] == "status":
                    self.status.set(event[1])
                elif event[0] == "progress":
                    downloaded, total = event[1], event[2]
                    self.progress.configure(
                        value=(100 * downloaded / total) if total else 0
                    )
                    self.status.set(
                        f"Downloading model: {downloaded // (1024 * 1024)} MB"
                        + (f" / {total // (1024 * 1024)} MB" if total else "")
                    )
                elif event[0] == "done":
                    _, result, callback = event
                    self._set_busy(False)
                    self.status.set("Ready")
                    if callback:
                        try:
                            callback(result)
                        except Exception as error:
                            self.status.set("Action failed")
                            messagebox.showerror("Obsidian GitHub AI", str(error))
                elif event[0] == "error":
                    self._set_busy(False)
                    self.status.set("Action failed")
                    messagebox.showerror("Obsidian GitHub AI", event[1])
        except queue.Empty:
            pass
        self.root.after(100, self._poll_events)

    def _connect(self):
        token = self.token_entry.get().strip()
        if not token:
            messagebox.showwarning("GitHub token required", "Enter a GitHub personal access token.")
            return
        if self.workspace and self.workspace.changes and not messagebox.askyesno(
            "Unpushed changes",
            "Discard the pending local edits before connecting with this token?",
        ):
            return

        def work():
            client = GitHubClient(token)
            login = client.verify_token()
            repositories = client.list_repositories()
            return client, login, repositories

        def done(result):
            self.client, login, repos = result
            self.workspace = None
            self.history.clear()
            self.repositories = {repo["full_name"]: repo for repo in repos}
            self.repo_combo["values"] = list(self.repositories)
            self.repo_combo.set("")
            self.account_label.configure(text=f"Connected as {login}")
            self._update_pending()
            self._save_settings()

        self.status.set("Connecting to GitHub...")
        self._start_worker(work, done)

    def _repo_selected(self, _event=None):
        repo = self.repositories.get(self.repo_combo.get())
        if repo:
            self.branch_entry.delete(0, "end")
            self.branch_entry.insert(0, repo.get("default_branch") or "main")

    def _load_repository(self):
        full_name = self.repo_combo.get()
        if not self.client:
            messagebox.showwarning("Not connected", "Connect to GitHub first.")
            return
        if "/" not in full_name:
            messagebox.showwarning("Repository required", "Choose a GitHub repository.")
            return
        if self.workspace and self.workspace.changes and not messagebox.askyesno(
            "Unpushed changes",
            "Discard the pending local edits before loading another repository?",
        ):
            return
        owner, repo = full_name.split("/", 1)
        branch = self.branch_entry.get().strip() or "main"

        def work():
            return RepoWorkspace(self.client, owner, repo, branch)

        def done(workspace):
            self.workspace = workspace
            self.history.clear()
            self._append(f"Loaded {owner}/{repo} on branch {branch}.")
            self._update_pending()

        self.status.set(f"Loading {full_name}...")
        self._start_worker(work, done)

    def _download_model(self):
        url = self.model_url.get().strip()
        if not url:
            messagebox.showwarning("Model link required", "Enter a direct GGUF download link.")
            return

        def work():
            return download_model(
                url, lambda downloaded, total: self.events.put(("progress", downloaded, total))
            )

        def done(path):
            self.model_path.set(path)
            self.progress.configure(value=100)
            self._save_settings()
            self._append(f"Model downloaded to {path}")

        self.progress.configure(value=0)
        self.status.set("Downloading model...")
        self._start_worker(work, done)

    def _choose_model(self):
        path = filedialog.askopenfilename(
            title="Choose a GGUF model",
            filetypes=[("GGUF model", "*.gguf"), ("All files", "*.*")],
        )
        if not path:
            return
        try:
            with open(path, "rb") as stream:
                if stream.read(4) != b"GGUF":
                    raise ValueError("Selected file is not a GGUF model")
        except OSError as error:
            messagebox.showerror("Could not open model", str(error))
            return
        self.model_path.set(path)
        try:
            self._save_settings()
        except (OSError, ValueError) as error:
            messagebox.showerror("Could not save settings", str(error))

    def _load_model(self):
        path = self.model_path.get().strip()
        if not path or not os.path.isfile(path):
            messagebox.showwarning("Model required", "Download or choose a GGUF model first.")
            return
        if self.model:
            self.model.close()
            self.model = None

        def work():
            return LocalModel(path)

        def done(model):
            self.model = model
            self._save_settings()
            self._append("Local model loaded. Prompts and inference stay on this computer.")

        self.status.set("Loading local model into memory...")
        self._start_worker(work, done)

    def _send(self):
        prompt = self.prompt.get("1.0", "end").strip()
        if not prompt:
            return
        if not self.model or not self.workspace:
            messagebox.showwarning(
                "Setup required", "Load a local model and a GitHub repository first."
            )
            return
        self.prompt.delete("1.0", "end")
        self._append("You: " + prompt)

        def work():
            return run_turn(
                self.model,
                self.workspace,
                self.history,
                prompt,
                lambda status: self.events.put(("status", status)),
            )

        def done(answer):
            self._append("AI: " + answer)
            self._update_pending()

        self._start_worker(work, done)

    def _update_pending(self):
        if not self.workspace or not self.workspace.changes:
            self.last_diff_snapshot = None
            self.pending_label.configure(text="No pending changes")
            self.push_button.configure(state="disabled")
            return
        changes = self.workspace.changes
        previews = []
        snapshot = tuple(sorted(changes.items()))
        if snapshot == self.last_diff_snapshot:
            self.pending_label.configure(
                text=f"{len(changes)} pending file change(s): " + ", ".join(changes)
            )
            self.push_button.configure(state="normal")
            return
        self.last_diff_snapshot = snapshot
        for path, updated in changes.items():
            original = self.workspace.cache.get(path, "")
            if path not in self.workspace.files:
                original = ""
            diff = difflib.unified_diff(
                original.splitlines(), updated.splitlines(),
                fromfile="a/" + path, tofile="b/" + path, lineterm=""
            )
            for line in diff:
                if len(previews) >= 400:
                    previews.append("... (diff preview truncated)")
                    break
                previews.append(line)
            if len(previews) > 400:
                break
        self.pending_label.configure(
            text=f"{len(changes)} pending file change(s): " + ", ".join(changes)
        )
        self.push_button.configure(state="normal")
        if previews:
            self._append("Pending diff (review before pushing):\n" + "\n".join(previews))

    def _push_changes(self):
        if not self.workspace or not self.workspace.changes:
            return
        paths = "\n".join(self.workspace.changes)
        if not messagebox.askyesno(
            "Review and push",
            f"Commit these files to {self.workspace.owner}/{self.workspace.repo} "
            f"({self.workspace.branch})?\n\n{paths}\n\nThis publishes changes to GitHub.",
        ):
            return
        workspace = self.workspace
        message = self.commit_entry.get()

        def work():
            return workspace.push_changes(message)

        def done(url):
            self._append("Changes pushed to GitHub." + (f"\n{url}" if url else ""))
            self._update_pending()

        self.status.set("Creating and pushing GitHub commit...")
        self._start_worker(work, done)

    def _close(self):
        if self.busy:
            messagebox.showinfo(
                "Action in progress", "Wait for the current operation to finish before closing."
            )
            return
        if self.workspace and self.workspace.changes:
            paths = "\n".join(self.workspace.changes)
            if not messagebox.askyesno(
                "Unpushed changes",
                f"Discard these local, unpushed edits?\n\n{paths}",
            ):
                return
        try:
            self._save_settings()
        except (OSError, ValueError) as error:
            messagebox.showerror("Could not save settings", str(error))
            return
        if self.model:
            self.model.close()
        self.root.destroy()


def main():
    root = tk.Tk()
    GitHubAIApp(root)
    root.mainloop()


if __name__ == "__main__":
    main()
