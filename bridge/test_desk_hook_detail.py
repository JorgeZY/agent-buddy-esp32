"""Claude hook coverage for the command preview sent to the local bridge."""
import json
import unittest

from desk_hook import sanitize_event


class ClaudeDetailTests(unittest.TestCase):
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
