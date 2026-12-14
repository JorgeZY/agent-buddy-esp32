"""Windows native client integration, with a private profile and no real device."""
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from unittest.mock import Mock, patch

import desk_bridge
import desk_native
from desk_hook import CLAUDE_EVENTS, MAX_INPUT, interaction_output, interaction_request, sanitize_event
from desk_interaction import DeskInteractions


@unittest.skipUnless(os.name == "nt", "Windows package")
class NativeRegistrationTests(unittest.TestCase):
    def test_package_can_move_from_old_exe_to_native_and_back(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(sys, "frozen", True, create=True):
            old = Path(tmp).resolve() / "Old" / "AgentDeskBridge.exe"
            new = old.parent.parent / "Portable's 目录" / old.name
            hook = new.with_name("AgentDeskHook.exe")
            hook.parent.mkdir()
            hook.touch()
            with patch.object(sys, "executable", str(old)):
                original = desk_bridge.settings()
                self.assertNotIn("statusLine", original)
                def companion(port):
                    args = desk_bridge.hook_arguments("claude", port)
                    return {"type": "command", "command": desk_bridge.context_command([*args, "--context"])}
                original["statusLine"] = companion(47824)
                for groups in original["hooks"].values():
                    del groups[0]["hooks"][0]["async"]
            with patch.object(sys, "executable", str(new)):
                updated = desk_bridge.settings(23456)
                self.assertTrue(desk_bridge.merge_hook_groups(original, updated, "test"))
                self.assertEqual(original, dict(updated, statusLine=companion(23456)))
                self.assertFalse(desk_bridge.merge_hook_groups(original, updated, "test"))
                self.assertIn("AgentDeskHook.exe", original["statusLine"]["command"])
                for groups in original["hooks"].values():
                    for group in groups:
                        self.assertEqual(group["hooks"][0]["command"], str(hook))
                self.assertEqual(desk_bridge.hook_arguments("codex", 23456)[0], str(new))
            with patch.object(sys, "executable", str(old)):
                self.assertTrue(desk_bridge.merge_hook_groups(original, desk_bridge.settings(), "test"))
                self.assertEqual(original, dict(desk_bridge.settings(), statusLine=companion(47824)))


@unittest.skipUnless(os.name == "nt" and desk_bridge.native_hook_path().is_file(),
                     "Run tools/build-agent-desk-hook.ps1 to test the native client")
class NativeHookTests(unittest.TestCase):
    def setUp(self):
        directory = self.enterContext(tempfile.TemporaryDirectory())
        self.home = Path(directory).resolve() / "Claude 测试"
        self.enterContext(patch.dict(os.environ, {"CLAUDE_CONFIG_DIR": str(self.home)}))
        self.store = desk_bridge.DeskStore()
        self.server = self.enterContext(desk_bridge.DeskServer(("127.0.0.1", 0), self.store))
        self.args = desk_bridge.hook_arguments("claude", self.server.server_port)
        self.assertEqual(Path(self.args[0]).name, "AgentDeskHook.exe")
        self.event = {"session_id": "private-session", "prompt_id": "private-turn", "cwd": r"E:\demo\项目",
                      "hook_event_name": "PermissionRequest", "tool_name": "Bash",
                      "tool_input": {"command": "git status"}, "prompt": "PRIVATE_PROMPT"}

    def run_client(self, event, *flags, output=b""):
        data = event if isinstance(event, bytes) else json.dumps(event, ensure_ascii=False).encode()
        result = subprocess.run([*self.args, *flags], input=data, capture_output=True, timeout=4)
        self.assertEqual((result.returncode, result.stderr), (0, b""))
        if output is not None:
            self.assertEqual(result.stdout.strip(), output)
        return result.stdout

    def wait_for(self, predicate):
        deadline = time.monotonic() + 3
        while time.monotonic() < deadline:
            if value := predicate():
                return value
            time.sleep(.01)
        self.fail("Timed out waiting for a native hook")

    def test_offline_skips_even_with_stdin_open_and_no_http_fallback(self):
        # The TCP port is listening but no native endpoint is published.
        for flags in ([], ["--interaction"], ["--context-only"]):
            with subprocess.Popen([*self.args, *flags], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE) as process:
                try:
                    self.assertEqual(process.wait(timeout=2), 0)
                    self.assertEqual((process.stdout.read(), process.stderr.read()), (b"", b""))
                finally:
                    if process.poll() is None:
                        process.kill()
        self.server.socket.setblocking(False)
        with self.assertRaises(BlockingIOError):
            self.server.socket.accept()
        self.run_client({**self.event, "context_window": {"used_percentage": 31.5}},
                        "--context", output=b"Context 32%")

    def test_every_status_reaches_the_existing_sanitizer(self):
        self.server.start_native()
        received = []
        self.server.observe_hook = received.append
        # Exercise whitespace and quoting, project, workers, batch IDs, command
        # redaction and a result large enough to span multiple stdin reads.
        call = {"tool_name": "Bash", "tool_use_id": "private-id",
                "tool_input": {"command": 'echo "}"\ncmd --token PRIVATE_KEY'},
                "tool_response": "PRIVATE_OUTPUT" * 10000}
        expected = []
        with patch("desk_native.sanitize_event", wraps=sanitize_event) as sanitizer:
            for name in CLAUDE_EVENTS:
                event = {**self.event, **call, "hook_event_name": name, "duration_ms": 120,
                         "agent_id": "private-worker", "agent_type": "Explore", "tool_calls": [call]}
                expected.append(sanitize_event(event))
                self.run_client(event)
            self.wait_for(lambda: len(received) == len(expected))
            self.assertEqual(received, expected)
            self.assertNotIn("PRIVATE", str(received))
            for args, _ in sanitizer.call_args_list:
                self.assertNotIn("PRIVATE_OUTPUT", str(args))
                self.assertNotIn("PRIVATE_PROMPT", str(args))

    def test_status_client_does_not_wait_for_slow_bridge_processing(self):
        self.server.start_native()
        started, release = threading.Event(), threading.Event()
        def slow(_):
            started.set()
            release.wait(5)
        self.server.observe_hook = slow
        try:
            self.run_client(self.event)
            self.assertTrue(started.wait(2))
        finally:
            release.set()

    def test_burst_with_large_tool_inputs_and_reconnect(self):
        self.server.start_native()
        self.server.observe_hook = Mock()
        def send(i):
            self.run_client({**self.event, "tool_use_id": str(i), "tool_name": "Write",
                             "tool_input": {"file_path": str(i), "content": "x" * (200000 if i % 4 == 0 else 1)}})
        with ThreadPoolExecutor(12) as clients:
            list(clients.map(send, range(32)))
        self.wait_for(lambda: self.server.observe_hook.call_count == 32)
        self.assertCountEqual([args[0]["tool_preview"] for args, _ in self.server.observe_hook.call_args_list],
                              map(str, range(32)))
        path = self.server.native.path
        self.server.server_close()
        self.assertFalse(path.exists())
        self.run_client(self.event, "--interaction")
        with desk_bridge.DeskServer(("127.0.0.1", self.server.server_port), self.store) as again:
            again.start_native()
            self.run_client(self.event)
            self.wait_for(lambda: self.store.snapshot()["sessions"][1]["state"] == "waiting")

    def test_delayed_start_cannot_reset_a_tool_or_reopen_a_finished_turn(self):
        self.server.start_native()
        native = self.server.native
        def status(when, name, use=""):
            native._status(when, sanitize_event({**self.event, "hook_event_name": name, "tool_use_id": use}))
        status(10, "UserPromptSubmit")
        status(20, "PreToolUse", "read")
        status(30, "PreToolUse", "write")
        status(1, "SessionStart")
        status(15, "UserPromptSubmit")
        self.assertEqual(self.store.snapshot()["sessions"][1]["state"], "working")
        status(50, "PostToolUse", "write")
        status(40, "PostToolUse", "read")
        row = self.store.snapshot()["sessions"][1]
        self.assertEqual(row["tool_count"], 2)
        self.assertEqual(row["previous_tools"][0]["outcome"], {"status": "ok"})
        status(60, "SessionEnd")
        status(55, "PermissionRequest")
        self.assertFalse(self.store.snapshot()["sessions"][1]["connected"])

    def test_late_approval_without_prompt_id_and_cli_exit(self):
        self.server.start_native()
        self.server.device = Mock(interactions=DeskInteractions())
        self.server.device.interaction_ready.return_value = True
        interactions = self.server.device.interactions
        event = {**self.event, "prompt_id": None}
        self.run_client({**event, "hook_event_name": "SessionStart"})
        self.wait_for(lambda: self.store.snapshot()["sessions"][1]["connected"])
        for late in (True, False):
            if not late:
                self.run_client({**event, "hook_event_name": "UserPromptSubmit"})
                self.wait_for(lambda: self.store.snapshot()["sessions"][1]["connected"])
            with subprocess.Popen([*self.args, "--interaction"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE) as process:
                try:
                    if late:
                        self.run_client({**event, "hook_event_name": "SessionEnd"})
                        self.wait_for(lambda: not self.store.snapshot()["sessions"][1]["connected"])
                        self.assertEqual(process.communicate(json.dumps(event).encode(), timeout=2), (b"", b""))
                        self.assertFalse(interactions.pending)
                    else:
                        process.stdin.write(json.dumps(event).encode())
                        process.stdin.close()
                        self.wait_for(interactions.display_entries)
                finally:
                    if process.poll() is None:
                        process.terminate()
            self.wait_for(lambda: not interactions.pending)

    def test_context_modes_and_oversized_or_malformed_events(self):
        self.server.start_native()
        self.run_client(b"{malformed")
        self.run_client(json.dumps(self.event).encode().ljust(MAX_INPUT + 1))
        self.run_client({**self.event, "hook_event_name": "SessionStart"})
        for percent, mode, output in ((None, "--context", b""), (True, "--context", b""),
                                      (100.2, "--context", b""), (66.5, "--context", b"Context 67%"),
                                      (42.49, "--context-only", b"")):
            self.run_client({**self.event, "context_window": {"used_percentage": percent,
                            "usage": "PRIVATE_OUTPUT"}}, mode, output=output)
        self.wait_for(lambda: self.store.snapshot()["sessions"][1].get("context", {}).get("samples") == [67, 42])
        record = self.store.snapshot()["sessions"][1]
        self.assertEqual(record["state"], "idle")
        self.assertNotIn("PRIVATE", str(record))

    def test_authenticated_approvals_and_question_roundtrip(self):
        self.server.start_native()
        device = self.server.device = Mock(interactions=DeskInteractions())
        device.interaction_ready.return_value = True
        question = {**self.event, "hook_event_name": "PreToolUse", "tool_name": "AskUserQuestion",
                    "tool_input": {"questions": [{"question": "选择？", "multiSelect": True,
                                                  "options": [{"label": "甲"}, {"label": "乙"}]}]}}
        with ThreadPoolExecutor(1) as clients:
            for event, reply in ((self.event, "allow"), (self.event, "deny"), (question, "answer 3"),
                                 (question, "handoff"), (self.event, "disconnect")):
                future = clients.submit(self.run_client, event, "--interaction", output=None)
                item, = self.wait_for(device.interactions.display_entries)
                self.assertFalse(future.done())
                if reply == "disconnect":
                    device.interactions.disconnect()
                else:
                    device.interactions.resolve_device_line(f"interaction {item['id']} {reply}".encode())
                raw = future.result()
                self.assertFalse(device.interactions.display_entries())
                if reply in ("handoff", "disconnect"):
                    self.assertFalse(raw)
                else:
                    response = {"action": "answer", "masks": [3]} if event is question else {"action": reply}
                    self.assertEqual(json.loads(raw), interaction_output(event, interaction_request(event), response))

    def test_interaction_needs_live_device_displayable_input_and_valid_signature(self):
        self.server.start_native()
        self.run_client(self.event, "--interaction")
        device = self.server.device = Mock()
        device.interaction_ready.return_value = False
        self.run_client(self.event, "--interaction")
        device.interaction_ready.return_value = True
        self.run_client({**self.event, "tool_input": {"command": "echo ok\0hidden"}}, "--interaction")
        self.run_client({**self.event, "tool_input": {"command": "curl --token PRIVATE"}}, "--interaction")
        self.run_client({**self.event, "tool_input": {"command": "demo", "run_in_background": True}},
                        "--interaction")
        with patch.object(self.server.native, "key", bytes(32)):
            self.run_client(self.event, "--interaction")
        device.interactions.wait.assert_not_called()
        device.interactions.wait.return_value = {"action": "allow"}
        original = desk_native.hmac.digest
        def corrupt(key, data, algorithm):
            return bytes(32) if data.startswith(b"R") else original(key, data, algorithm)
        with patch.object(desk_native.hmac, "digest", side_effect=corrupt):
            self.run_client(self.event, "--interaction")
        device.interactions.wait.assert_called_once()


if __name__ == "__main__":
    unittest.main()
