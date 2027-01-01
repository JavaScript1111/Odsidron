import unittest

from desktop.github_ai.agent import parse_tool_call, run_turn
from desktop.github_ai.core import RepoWorkspace, validate_repo_path


class FakeClient:
    def __init__(self):
        self.head = "head-1"
        self.tree = [
            {"path": "src/app.py", "type": "blob", "size": 12},
            {"path": "README.md", "type": "blob", "size": 8},
        ]
        self.contents = {"src/app.py": "print('old')\n", "README.md": "hello\n"}
        self.requests = []

    def get_tree(self, owner, repo, branch):
        return self.head, self.tree

    def get_file(self, owner, repo, branch, path):
        return self.contents[path]

    def get_branch_head(self, owner, repo, branch):
        return self.head

    def request(self, path, method="GET", body=None):
        self.requests.append((path, method, body))
        if path.endswith("/git/commits/head-1") and method == "GET":
            return {"tree": {"sha": "tree-1"}}
        if path.endswith("/git/blobs"):
            return {"sha": f"blob-{len(self.requests)}"}
        if path.endswith("/git/trees"):
            return {"sha": "tree-2"}
        if path.endswith("/git/commits") and method == "POST":
            return {"sha": "commit-2", "html_url": "https://github.com/o/r/commit/commit-2"}
        return {}


class RepoWorkspaceTests(unittest.TestCase):
    def setUp(self):
        self.client = FakeClient()
        self.workspace = RepoWorkspace(self.client, "o", "r", "main")

    def test_edits_require_one_exact_match_and_stay_pending_until_push(self):
        result = self.workspace.edit_file("src/app.py", "old", "new")
        self.assertIn("review", result)
        self.assertEqual(self.workspace.read_file("src/app.py"), "print('new')\n")
        with self.assertRaisesRegex(ValueError, "exactly once"):
            self.workspace.edit_file("src/app.py", "print('old')", "echo")
        self.assertIn("src/app.py", self.workspace.changes)

    def test_rejects_paths_that_escape_the_repository(self):
        for path in ("../secret", "/absolute", ".git/config", "src/../secret"):
            with self.subTest(path=path), self.assertRaises(ValueError):
                validate_repo_path(path)

    def test_push_creates_reviewed_commit_and_clears_pending_changes(self):
        self.workspace.edit_file("README.md", "hello", "updated")
        url = self.workspace.push_changes("Update readme")
        self.assertIn("/commit/", url)
        self.assertFalse(self.workspace.changes)
        self.assertEqual(self.workspace.head_sha, "commit-2")
        update = self.client.requests[-1]
        self.assertEqual(update[1], "PATCH")
        self.assertFalse(update[2]["force"])

    def test_push_refuses_to_overwrite_a_changed_remote_branch(self):
        self.workspace.edit_file("README.md", "hello", "updated")
        self.client.head = "head-2"
        with self.assertRaisesRegex(RuntimeError, "branch changed"):
            self.workspace.push_changes("Update readme")
        self.assertTrue(self.workspace.changes)
        self.assertEqual(self.client.requests, [])


class AgentParsingTests(unittest.TestCase):
    def test_parses_tool_call_with_nested_json_arguments(self):
        parsed = parse_tool_call(
            '<tool_call>{"name":"edit_file","arguments":'
            '{"path":"src/app.py","old_text":"a","new_text":"{b}"}}</tool_call>'
        )
        self.assertEqual(parsed[0], "edit_file")
        self.assertEqual(parsed[1]["new_text"], "{b}")

    def test_ignores_non_tool_answer(self):
        self.assertIsNone(parse_tool_call("This is a normal answer."))

    def test_agent_edit_stays_local_until_explicit_push(self):
        class FakeModel:
            responses = [
                '<tool_call>{"name":"edit_file","arguments":'
                '{"path":"src/app.py","old_text":"old","new_text":"new"}}</tool_call>',
                "Updated the requested code; review the pending diff.",
            ]

            def complete(self, _messages):
                return self.responses.pop(0)

        client = FakeClient()
        workspace = RepoWorkspace(client, "o", "r", "main")
        history = []
        answer = run_turn(
            FakeModel(), workspace, history, "Update the old value."
        )
        self.assertIn("review the pending diff", answer)
        self.assertIn("src/app.py", workspace.changes)
        self.assertEqual(client.requests, [])
        self.assertEqual(history[-1]["content"], answer)


if __name__ == "__main__":
    unittest.main()
