"""Claude hook coverage for the command preview sent to the local bridge."""
import json
import unittest

from desk_hook import sanitize_event


class ClaudeDetailTests(unittest.TestCase):
    def test_approval_batch_exposes_only_matching_ids(self):
        call = {"tool_name": "Bash", "tool_input": {"command": "git status", "description": "PRIVATE_DESCRIPTION"}}
        common = {"session_id": "private-session", "prompt_id": "private-prompt"}
        request = sanitize_event({**common, **call, "hook_event_name": "PermissionRequest"})
        batch = sanitize_event({**common, "hook_event_name": "PostToolBatch",
                                "tool_calls": [{**call, "tool_response": "PRIVATE_TOOL_OUTPUT"}]})
        self.assertEqual(batch["completed_tool_inputs"], [request["tool_input_id"]])
        self.assertEqual(batch["turn_id"], request["turn_id"])
        self.assertNotIn("private", json.dumps(batch).lower())
        self.assertNotIn("git status", json.dumps(batch))

    def test_supported_hook_events_add_a_command_preview(self):
        for name in ("PreToolUse", "PermissionRequest"):
            with self.subTest(name=name):
                payload = sanitize_event({
                    "session_id": "test-session", "hook_event_name": name, "tool_name": "Bash",
                    "tool_input": {"command": "npm test\ngit status --short", "description": "PRIVATE_DESCRIPTION"},
                    "prompt": "PRIVATE_PROMPT", "tool_response": "PRIVATE_OUTPUT",
                })
                self.assertIn("npm test\ngit status --short", payload["tool_preview"])
                self.assertNotIn("tool_input", payload)
                self.assertNotIn("PRIVATE_", json.dumps(payload))

    def test_denied_batch_matches_expanded_path_without_exposing_payload_or_use_id(self):
        for cwd, relative, absolute in (
            (r"E:\work\desk", r"src/../file.txt", r"E:\work\desk\file.txt"),
            ("/home/me/desk", "./file.txt", "/home/me/desk/file.txt"),
        ):
            with self.subTest(cwd=cwd):
                common = {"session_id": "demo", "prompt_id": "prompt", "cwd": cwd}
                call = {"tool_name": "Write", "tool_use_id": "PRIVATE_ID",
                        "tool_input": {"file_path": absolute, "content": "PRIVATE_CONTENT"}}
                before = sanitize_event({**common, **call, "hook_event_name": "PreToolUse"})
                self.assertEqual(before["tool_preview"], absolute)
                call["tool_input"]["file_path"] = relative
                batch = sanitize_event({**common, "hook_event_name": "PostToolBatch", "tool_calls": [call]})
                self.assertEqual(batch["completed_tool_inputs"], [before["tool_input_id"]])
                self.assertEqual(batch["completed_tool_uses"], [before["tool_use_id"]])
                self.assertNotIn("PRIVATE", json.dumps(batch))
                self.assertNotIn("file.txt", json.dumps(batch))
                call["tool_input"]["content"] = "different"
                other = sanitize_event({**common, **call, "hook_event_name": "PermissionRequest"})
                self.assertNotEqual(before["tool_input_id"], other["tool_input_id"])

    def test_edit_preview_uses_the_path_without_file_contents(self):
        payload = sanitize_event({
            "session_id": "test-session", "hook_event_name": "PreToolUse", "tool_name": "Edit",
            "tool_input": {"file_path": r"E:\project\src\main.c", "new_string": "PRIVATE_EDIT"},
        })
        self.assertIn("main.c", payload["tool_preview"])
        self.assertNotIn("PRIVATE_EDIT", json.dumps(payload))

    def test_preview_ignores_unsupported_events_tools_and_argument_shapes(self):
        for name, tool, arguments in (
            ("PostToolUse", "Bash", {"command": "npm test"}),
            ("PreToolUse", "mcp__custom__shell", {"command": "npm test"}),
            ("PreToolUse", "mcp__custom__shell.Bash", {"command": "npm test"}),
            ("PermissionRequest", "Bash", ["npm test"]),
        ):
            with self.subTest(name=name, tool=tool):
                payload = sanitize_event({
                    "session_id": "test-session", "hook_event_name": name, "tool_name": tool,
                    "tool_input": arguments, "tool_preview": "FORGED_PREVIEW",
                })
                self.assertNotIn("tool_preview", payload)


if __name__ == "__main__":
    unittest.main()
