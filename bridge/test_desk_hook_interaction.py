"""Tests for the Claude hook's bounded display requests and native replies."""
import io
import json
import unittest
from unittest.mock import MagicMock, patch

import desk_hook


TEST_KEY = bytes(range(32))
TEST_NONCE = "a" * 32


class ClaudeInteractionTests(unittest.TestCase):
    def setUp(self):
        self.event = {"session_id": "private-session", "prompt_id": "private-turn",
                      "cwd": r"E:\work\agent-demo", "prompt": "private conversation"}

    def approval(self, tool, **arguments):
        return {**self.event, "hook_event_name": "PermissionRequest", "tool_name": tool,
                "tool_input": arguments, "permission_suggestions": ["private suggestion"]}

    def question(self):
        return {**self.event, "hook_event_name": "PreToolUse", "tool_name": "AskUserQuestion",
                "tool_use_id": "private-tool-use", "tool_input": {"questions": [
                    {"header": "Theme", "question": "使用哪个主题？", "multiSelect": False,
                     "options": [{"label": "双子", "description": "现有像素主题"},
                                 {"label": "胖橘", "description": "橘猫主题"}]},
                    {"header": "Checks", "question": "Run which checks?", "multiSelect": True,
                     "options": [{"label": "Firmware"}, {"label": "Bridge"}, {"label": "Simulator"}]},
                ]}}

    def test_shell_permission_contains_the_actual_scope_and_one_time_decisions(self):
        for tool in ("Bash", "PowerShell"):
            with self.subTest(tool=tool):
                event = self.approval(tool, command="git status\ngit diff", description="Check the working tree",
                                      timeout=4000, dangerouslyDisableSandbox=False)
                request = desk_hook.interaction_request(event)
                self.assertEqual(request["kind"], "approval")
                self.assertEqual(request["project"], "agent-demo")
                self.assertEqual(request["tool"], tool)
                self.assertEqual(request["detail"], "CWD E:\\work\\agent-demo\nCommand\ngit status\ngit diff\n"
                                 "End\nTimeout 4000 ms\nDescription  Check the working tree")
                self.assertEqual(request["preview"], "git status\ngit diff")
                self.assertNotIn("private", json.dumps(request))
                self.assertEqual(desk_hook.interaction_output(event, request, {"action": "allow"}),
                                 {"hookSpecificOutput": {"hookEventName": "PermissionRequest",
                                                         "decision": {"behavior": "allow"}}})
                deny = desk_hook.interaction_output(event, request, {"action": "deny"})["hookSpecificOutput"]
                self.assertEqual(deny["decision"]["behavior"], "deny")
                self.assertNotIn("updatedPermissions", deny["decision"])
                for action in ("handoff", "answer", "allowForSession"):
                    self.assertIsNone(desk_hook.interaction_output(event, request, {"action": action}))

    def test_file_permissions_include_paths_contents_and_bounds(self):
        for tool, arguments, expected in (
            ("Read", {"offset": 3, "limit": 5, "pages": "1-2"}, "Line offset 3\nLine limit 5\nPDF pages 1-2"),
            ("Write", {"content": "  value\n"}, "Contents\n  value\n\nEnd"),
            ("Edit", {"old_string": "old", "new_string": "", "replace_all": True},
             "Replace all Yes\nOld\nold\nNew\n\nEnd"),
        ):
            with self.subTest(tool=tool):
                event = self.approval(tool, file_path=r"E:\work\agent-demo\fixture.txt", **arguments)
                request = desk_hook.interaction_request(event)
                self.assertIn(r"File E:\work\agent-demo\fixture.txt", request["detail"])
                self.assertEqual(request["preview"], r"E:\work\agent-demo\fixture.txt")
                self.assertTrue(request["detail"].endswith(expected))

    def test_unrepresentable_approvals_produce_no_stdout_or_request(self):
        events = (
            self.approval("Bash", command="echo " + "界" * 600),
            self.approval("Bash", command="curl -H 'Authorization: Bearer testsecret' example.test"),
            self.approval("Bash", command="git status\x00"),
            self.approval("Bash", command="git status", alternate_cwd="other"),
            self.approval("Write", file_path="a", content="sk-proj-fake-secret"),
            self.approval("Write", file_path="a", content="\r\nnot identical in the display"),
            self.approval("Edit", file_path="a", old_string="old", new_string="new", replace_all="yes"),
            self.approval("mcp__tool", command="git status"),
        )
        for event in events:
            with self.subTest(event=event):
                self.assertEqual(self.run_hook(event, b"", expect_post=False), "")

    def test_question_returns_original_labels_and_full_original_questions(self):
        event = self.question()
        request = desk_hook.interaction_request(event)
        self.assertEqual(request["kind"], "question")
        self.assertEqual(request["tool_use_id"], desk_hook.opaque_id("private-tool-use"))
        self.assertEqual(request["questions"][0]["options"][1], {"label": "胖橘", "description": "橘猫主题"})
        self.assertNotIn("private", json.dumps(request))
        output = desk_hook.interaction_output(event, request, {"action": "answer", "masks": [2, 5]})
        hook = output["hookSpecificOutput"]
        self.assertEqual(hook["hookEventName"], "PreToolUse")
        self.assertEqual(hook["permissionDecision"], "allow")
        self.assertEqual(hook["updatedInput"]["questions"], event["tool_input"]["questions"])
        self.assertEqual(hook["updatedInput"]["answers"], {"使用哪个主题？": "胖橘", "Run which checks?": "Firmware, Simulator"})

    def test_malformed_masks_never_form_an_answer(self):
        event = self.question()
        request = desk_hook.interaction_request(event)
        for masks in ([True, 1], [1], [1, 0], [1, 8], [3, 1], [1, -1], [1, "1"], "1,1"):
            with self.subTest(masks=masks):
                self.assertIsNone(desk_hook.interaction_output(event, request, {"action": "answer", "masks": masks}))
        self.assertIsNone(desk_hook.interaction_output(event, request, {"action": "handoff"}))

    def test_questions_with_ambiguous_or_unrepresentable_choices_stay_native(self):
        for label in ("Bridge", "Break,Merge", "bad\u200blabel", "界" * 43):
            event = self.question()
            option = event["tool_input"]["questions"][1]["options"][0]
            option["label"] = label
            with self.subTest(label=label):
                self.assertEqual(self.run_hook(event, b"", expect_post=False), "")
        event = self.question()
        event["tool_input"]["questions"][0]["options"] = []
        self.assertEqual(self.run_hook(event, b"", expect_post=False), "")
        event = self.question()
        event["tool_input"]["questions"][0]["options"][0]["preview"] = "Visual comparison unavailable on device"
        self.assertEqual(self.run_hook(event, b"", expect_post=False), "")
        event = self.question()
        event["tool_input"]["questions"][0]["required"] = True
        self.assertEqual(self.run_hook(event, b"", expect_post=False), "")

    def test_interaction_route_uses_only_loopback_and_hands_back_on_bad_response(self):
        event = self.question()
        answer = b'{"action":"answer","masks":[2,5]}'
        output = self.run_hook(event, answer)
        self.assertEqual(json.loads(output)["hookSpecificOutput"]["updatedInput"]["answers"]["使用哪个主题？"], "胖橘")
        for reply in (b"", b"{not-json", b" " * 1025, TimeoutError("bridge unavailable")):
            with self.subTest(reply=reply):
                self.assertEqual(self.run_hook(event, reply), "")

    def test_codex_interaction_mode_never_enqueues(self):
        self.assertEqual(self.run_hook(self.question(), b"", expect_post=False, agent="codex"), "")

    def test_python_fallback_does_not_use_user_wait_budget_to_connect(self):
        connection = desk_hook.LoopbackConnection("127.0.0.1", 12345, timeout=desk_hook.INTERACTION_TIMEOUT)
        with patch.object(connection, "_create_connection") as connect:
            connection.connect()
            self.assertEqual(connect.call_args.args[:2], (("127.0.0.1", 12345), desk_hook.CONNECT_TIMEOUT))
            self.assertLessEqual(desk_hook.CONNECT_TIMEOUT, .05)
            connect.return_value.settimeout.assert_called_once_with(desk_hook.INTERACTION_TIMEOUT)

    def test_missing_key_skips_network_and_only_authentic_bridge_replies_apply(self):
        event = self.approval("Bash", command="git status")
        valid = b'{"action":"allow"}'
        for key in (None, b"", bytes(31)):
            with self.subTest(key=key):
                self.assertEqual(self.run_hook(event, valid, expect_post=False, key=key), "")
        for mac in ("", desk_hook.interaction_mac(TEST_KEY, "reply", "b" * 32, valid),
                    desk_hook.interaction_mac(TEST_KEY, "reply", TEST_NONCE, b'{"action":"deny"}')):
            with self.subTest(mac=mac):
                self.assertEqual(self.run_hook(event, valid, response_mac=mac), "")
        self.assertEqual(self.run_hook(event, valid, response_status=204), "")

    def run_hook(self, event, reply, *, expect_post=True, agent="claude", key=TEST_KEY, response_mac=None,
                 response_status=200):
        stream = MagicMock(buffer=io.BytesIO(json.dumps(event).encode("utf-8")))
        output = io.StringIO()
        with patch.object(desk_hook.sys, "stdin", stream), patch.object(desk_hook.sys, "stdout", output), \
                patch.object(desk_hook, "read_interaction_key", return_value=key), \
                patch.object(desk_hook.secrets, "token_hex", return_value=TEST_NONCE), \
                patch.object(desk_hook.urllib.request, "build_opener") as build_opener:
            opener = build_opener.return_value
            if isinstance(reply, Exception):
                opener.open.side_effect = reply
            else:
                response = opener.open.return_value.__enter__.return_value
                response.status = response_status
                response.read.return_value = reply
                if response_mac is None:
                    response_mac = desk_hook.interaction_mac(TEST_KEY, "reply", TEST_NONCE, reply)
                response.headers = {"X-Agent-Desk-MAC": response_mac}
            self.assertEqual(desk_hook.main(["--agent", agent, "--port", "12345", "--interaction"]), 0)
            if expect_post:
                opener.open.assert_called_once()
                post, = opener.open.call_args.args
                self.assertEqual(post.full_url, "http://127.0.0.1:12345/interaction")
                self.assertEqual(post.get_method(), "POST")
                self.assertEqual(opener.open.call_args.kwargs, {"timeout": 28})
                self.assertEqual(json.loads(post.data), desk_hook.interaction_request(event))
                self.assertEqual(build_opener.call_args.args[0].proxies, {})
                headers = {name.lower(): value for name, value in post.header_items()}
                self.assertEqual(headers["x-agent-desk-nonce"], TEST_NONCE)
                self.assertEqual(headers["x-agent-desk-mac"], desk_hook.interaction_mac(key, "request", TEST_NONCE, post.data))
            else:
                opener.open.assert_not_called()
        return output.getvalue()


if __name__ == "__main__":
    unittest.main()
