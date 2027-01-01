import base64
import json
import urllib.error
import urllib.parse
import urllib.request


API_BASE = "https://api.github.com"


class GitHubError(RuntimeError):
    pass


class GitHubClient:
    def __init__(self, token):
        self.token = token.strip()

    def request(self, path, method="GET", body=None):
        data = None if body is None else json.dumps(body).encode("utf-8")
        request = urllib.request.Request(
            API_BASE + path,
            data=data,
            method=method,
            headers={
                "Accept": "application/vnd.github+json",
                "Authorization": "Bearer " + self.token,
                "User-Agent": "Obsidian-GitHub-AI",
                "X-GitHub-Api-Version": "2022-11-28",
                **({"Content-Type": "application/json"} if data is not None else {}),
            },
        )
        try:
            with urllib.request.urlopen(request, timeout=30) as response:
                payload = response.read()
        except urllib.error.HTTPError as error:
            detail = error.read().decode("utf-8", errors="replace")
            try:
                message = json.loads(detail).get("message", detail)
            except (ValueError, AttributeError):
                message = detail
            raise GitHubError(f"GitHub API returned HTTP {error.code}: {message}") from error
        except (urllib.error.URLError, TimeoutError) as error:
            raise GitHubError(f"Could not reach GitHub: {error}") from error

        if not payload:
            return {}
        try:
            return json.loads(payload.decode("utf-8"))
        except (UnicodeDecodeError, ValueError) as error:
            raise GitHubError("GitHub returned an invalid JSON response") from error

    def verify_token(self):
        user = self.request("/user")
        if not user.get("login"):
            raise GitHubError("GitHub did not return an account name")
        return user["login"]

    def list_repositories(self):
        repos = []
        page = 1
        while True:
            chunk = self.request(
                "/user/repos?sort=updated&per_page=100&affiliation=owner,collaborator,organization_member&page="
                + str(page)
            )
            if not isinstance(chunk, list):
                raise GitHubError("GitHub returned an invalid repository list")
            repos.extend(chunk)
            if len(chunk) < 100:
                return repos
            page += 1

    def get_branch_head(self, owner, repo, branch):
        ref = urllib.parse.quote(branch, safe="")
        response = self.request(
            f"/repos/{urllib.parse.quote(owner)}/{urllib.parse.quote(repo)}/git/ref/heads/{ref}"
        )
        return response["object"]["sha"]

    def get_tree(self, owner, repo, branch):
        head = self.get_branch_head(owner, repo, branch)
        commit = self.request(
            f"/repos/{urllib.parse.quote(owner)}/{urllib.parse.quote(repo)}/git/commits/{head}"
        )
        tree_sha = commit["tree"]["sha"]
        tree = self.request(
            f"/repos/{urllib.parse.quote(owner)}/{urllib.parse.quote(repo)}/git/trees/{tree_sha}?recursive=1"
        )
        if tree.get("truncated"):
            raise GitHubError("Repository is too large to load its file list in one request")
        return head, tree["tree"]

    def get_file(self, owner, repo, branch, path):
        encoded_path = urllib.parse.quote(path, safe="/")
        ref = urllib.parse.quote(branch, safe="")
        result = self.request(
            f"/repos/{urllib.parse.quote(owner)}/{urllib.parse.quote(repo)}/contents/{encoded_path}?ref={ref}"
        )
        if result.get("encoding") != "base64":
            raise GitHubError(f"GitHub did not return text content for {path}")
        try:
            return base64.b64decode(result["content"], validate=False).decode("utf-8")
        except (KeyError, UnicodeDecodeError, ValueError) as error:
            raise GitHubError(f"Could not decode {path} as UTF-8 text") from error


def validate_repo_path(path):
    if not isinstance(path, str) or not path.strip():
        raise ValueError("File path must not be empty")
    normalized = path.replace("\\", "/")
    if normalized.startswith("/") or any(part in ("", ".", "..") for part in normalized.split("/")):
        raise ValueError("File path must stay inside the repository")
    if normalized == ".git" or normalized.startswith(".git/"):
        raise ValueError("Git metadata cannot be edited")
    return normalized


class RepoWorkspace:
    def __init__(self, client, owner, repo, branch):
        self.client = client
        self.owner = owner
        self.repo = repo
        self.branch = branch
        self.head_sha, tree = client.get_tree(owner, repo, branch)
        self.files = {
            entry["path"]: entry.get("size", 0)
            for entry in tree
            if entry.get("type") == "blob"
        }
        self.cache = {}
        self.changes = {}

    def list_files(self, query=""):
        if not isinstance(query, str):
            raise ValueError("File name filter must be text")
        needle = query.casefold().strip()
        file_sizes = dict(self.files)
        file_sizes.update(
            {path: len(content.encode("utf-8")) for path, content in self.changes.items()}
        )
        paths = [path for path in file_sizes if needle in path.casefold()]
        if not paths:
            return "No files found."
        lines = [f"{path} ({file_sizes[path]} bytes)" for path in sorted(paths)[:300]]
        if len(paths) > 300:
            lines.append(f"... ({len(paths) - 300} more files)")
        return "\n".join(lines)

    def read_file(self, path):
        path = validate_repo_path(path)
        if path in self.changes:
            return self.changes[path]
        if path not in self.files:
            raise ValueError(f"File does not exist in the selected branch: {path}")
        if self.files[path] > 1_000_000:
            raise ValueError("File is over 1 MB and cannot be read by the assistant")
        if path not in self.cache:
            self.cache[path] = self.client.get_file(
                self.owner, self.repo, self.branch, path
            )
        return self.cache[path]

    def search_files(self, query):
        if not isinstance(query, str):
            raise ValueError("Search query must be text")
        query = query.casefold()
        if not query:
            raise ValueError("Search query must not be empty")
        hits = []
        candidates = list(dict.fromkeys(self.changes)) + [
            path
            for path, size in self.files.items()
            if path not in self.changes and size <= 200_000
        ]
        search_limit = 100
        for path in candidates[:search_limit]:
            text = self.read_file(path)
            for line_number, line in enumerate(text.splitlines(), 1):
                if query in line.casefold():
                    hits.append(f"{path}:{line_number}: {line.strip()[:300]}")
                    if len(hits) >= 80:
                        return "\n".join(hits) + "\n... (truncated at 80 matches)"
        if len(candidates) > search_limit:
            suffix = f"\n... search limited to {search_limit} of {len(candidates)} files"
            return ("\n".join(hits) if hits else f"No matches for: {query}") + suffix
        return "\n".join(hits) if hits else f"No matches for: {query}"

    def edit_file(self, path, old_text, new_text):
        path = validate_repo_path(path)
        if not isinstance(old_text, str) or not isinstance(new_text, str):
            raise ValueError("File edit text must be strings")
        if path not in self.files:
            raise ValueError(f"File does not exist: {path}; use write_new_file for new files")
        if not old_text:
            raise ValueError("old_text must not be empty")
        content = self.read_file(path)
        if content.count(old_text) != 1:
            raise ValueError("old_text must match exactly once; read the current file and retry")
        self.changes[path] = content.replace(old_text, new_text, 1)
        return f"Updated {path}; review the pending change before pushing."

    def write_new_file(self, path, content):
        path = validate_repo_path(path)
        if not isinstance(content, str):
            raise ValueError("File content must be text")
        if path in self.files or path in self.changes:
            raise ValueError(f"File already exists: {path}")
        self.changes[path] = content
        return f"Created {path}; review the pending change before pushing."

    def push_changes(self, message):
        if not self.changes:
            raise ValueError("There are no pending changes")
        message = message.strip()
        if not message:
            raise ValueError("Commit message must not be empty")

        current_head = self.client.get_branch_head(self.owner, self.repo, self.branch)
        if current_head != self.head_sha:
            raise GitHubError("The remote branch changed. Reload it before pushing your edits.")
        commit = self.client.request(
            f"/repos/{self.owner}/{self.repo}/git/commits/{self.head_sha}"
        )
        entries = []
        for path, content in sorted(self.changes.items()):
            blob = self.client.request(
                f"/repos/{self.owner}/{self.repo}/git/blobs",
                "POST",
                {"content": content, "encoding": "utf-8"},
            )
            entries.append(
                {
                    "path": path,
                    "mode": "100644",
                    "type": "blob",
                    "sha": blob["sha"],
                }
            )
        tree = self.client.request(
            f"/repos/{self.owner}/{self.repo}/git/trees",
            "POST",
            {"base_tree": commit["tree"]["sha"], "tree": entries},
        )
        created = self.client.request(
            f"/repos/{self.owner}/{self.repo}/git/commits",
            "POST",
            {
                "message": message,
                "tree": tree["sha"],
                "parents": [self.head_sha],
            },
        )
        self.client.request(
            f"/repos/{self.owner}/{self.repo}/git/refs/heads/{urllib.parse.quote(self.branch, safe='')}",
            "PATCH",
            {"sha": created["sha"], "force": False},
        )
        self.head_sha = created["sha"]
        self.files.update({path: len(content.encode("utf-8")) for path, content in self.changes.items()})
        self.cache.update(self.changes)
        self.changes.clear()
        return created.get("html_url", "")
