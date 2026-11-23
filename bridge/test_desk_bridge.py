"""Offline hook-to-snapshot tests. No Claude account or CLI is invoked."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import unittest
from unittest.mock import Mock, patch
import urllib.error
import urllib.request

from desk_bridge import (CARD_COUNT, MAX_SESSIONS, USB_CHUNK_BYTES, USB_LINE_BYTES,
                         DeskDevice, DeskServer, DeskStore, settings, write_atomic)
from desk_detail import PREVIEW_BYTES, display_preview, tool_preview
from desk_hook import sanitize_event


class FakeClock:
    value = 100.0
    def __call__(self): return self.value


class DeskStateTests(unittest.TestCase):
    def setUp(self):
        self.clock = FakeClock()
        self.store = DeskStore(120, self.clock)

    def event(self, name, sid="session-1", agent="claude", **fields):
        self.store.handle(sanitize_event({"hook_event_name": name, "session_id": sid,
                                          "cwd": r"E:\Projects\agent-buddy-esp32", **fields}, agent))

    def record(self):
        return self.store.snapshot(123456789)["sessions"][1]

    def test_lifecycle_and_recoverable_error(self):
        self.event("SessionStart")
        self.assertEqual(self.record()["state"], "idle")
        self.event("UserPromptSubmit", prompt="private prompt")
        self.clock.value += 3
        self.event("PreToolUse", tool_name="Bash", tool_input={"command": "echo secret"})
        self.clock.value += 2
        self.event("PermissionRequest", tool_name="Bash")
        self.clock.value += 5
        self.event("PostToolUseFailure", error="private error")
        self.assertEqual((self.record()["state"], self.record()["elapsed_seconds"]), ("error", 10))
        self.clock.value += 20
        self.event("PreToolUse", tool_name="Edit")
        self.clock.value += 2
        self.event("PostToolUse")
        self.clock.value += 3
        self.event("Stop")
        self.assertEqual((self.record()["state"], self.record()["elapsed_seconds"]), ("done", 15))
        self.clock.value += 15
        self.assertEqual(self.record()["elapsed_seconds"], 15)
        self.event("UserPromptSubmit")
        self.assertEqual(self.record()["elapsed_seconds"], 0)
        self.event("SessionEnd")
        self.assertFalse(self.record()["connected"])

    def test_stale_is_unknown_and_elapsed_freezes(self):
        self.event("UserPromptSubmit")
        self.clock.value += 125
        record = self.record()
        self.assertEqual(record["state"], "offline")
        self.assertEqual(record["elapsed_seconds"], 120)
        self.assertEqual((record["action"], record["detail"]), ("实时状态未知", ""))
        self.clock.value += 125
        self.assertEqual(self.record()["elapsed_seconds"], 120)

    def test_identity_slots_and_overflow_details(self):
        self.event("SessionStart", "same", "claude")
        self.event("SessionStart", "same", "codex")
        self.event("SessionStart", "third", "claude")
        records = self.store.snapshot()["sessions"]
        self.assertEqual([r["agent"] for r in records], ["codex", "claude", "claude"])
        self.assertEqual(len({r["session_id"] for r in records}), 3)
        self.clock.value += 1
        self.event("SessionStart", "fourth", "claude")
        self.event("UserPromptSubmit", "fourth", "claude")
        self.event("PreToolUse", "fourth", "claude", tool_name="Bash", tool_input={"command": "rg --files"})
        self.clock.value += 4
        snapshot = self.store.snapshot()
        self.assertEqual(snapshot["sessions"], records)
        self.assertEqual(len(snapshot["overflow_sessions"]), 1)
        fourth = snapshot["overflow_sessions"][0]
        self.assertEqual((fourth["state"], fourth["elapsed_seconds"], fourth["detail"]),
                         ("working", 4, "rg --files"))
        self.event("SessionEnd", "fourth", "claude")
        self.assertEqual(self.store.snapshot()["overflow_sessions"][0]["state"], "offline")

    def test_retains_sessions_until_capacity_and_evicts_offline_first(self):
        for i in range(MAX_SESSIONS):
            self.event("SessionStart", f"s-{i}", "codex")
            self.clock.value += 1
        self.event("SessionEnd", f"s-{MAX_SESSIONS - 1}", "codex")
        snapshot = self.store.snapshot()
        self.assertEqual(len(snapshot["sessions"]), CARD_COUNT)
        before = snapshot["sessions"] + snapshot["overflow_sessions"]
        self.assertEqual(len(before), MAX_SESSIONS)
        self.clock.value += 1
        self.event("SessionStart", "new-session", "claude")
        snapshot = self.store.snapshot()
        after = snapshot["sessions"] + snapshot["overflow_sessions"]
        self.assertEqual(after[:-1], before[:-1])
        self.assertEqual(after[-1]["agent"], "claude")

    def test_capacity_evicts_oldest_if_all_sessions_online(self):
        for i in range(MAX_SESSIONS):
            self.event("SessionStart", f"s-{i}", "codex")
            self.clock.value += 1
        snapshot = self.store.snapshot()
        before = snapshot["sessions"] + snapshot["overflow_sessions"]
        self.event("SessionStart", "new-session", "claude")
        snapshot = self.store.snapshot()
        after = snapshot["sessions"] + snapshot["overflow_sessions"]
        self.assertEqual(after[:-1], before[1:])
        self.assertEqual(after[-1]["agent"], "claude")

    def test_raw_sensitive_fields_never_survive(self):
        event = sanitize_event({"session_id": "private-session", "cwd": "C:/secret-parent/project-name",
                                "hook_event_name": "PreToolUse", "tool_name": "Bash",
                                "prompt": "PRIVATE_PROMPT", "transcript_path": "PRIVATE_PATH",
                                "tool_input": {"command": "git status --short", "extra": "PRIVATE_ARGUMENT"},
                                "tool_response": "PRIVATE_RESPONSE"})
        # Also inject malicious/raw extra fields directly into the receiver.
        event.update(prompt="PRIVATE_PROMPT", detail="PRIVATE_DETAIL", tool_input={"command": "PRIVATE_COMMAND"})
        self.store.handle(event)
        text = json.dumps(self.store.snapshot())
        for private in ("PRIVATE", "secret-parent", "private-session"):
            self.assertNotIn(private, text)
        self.assertEqual(self.record()["project"], "project-name")
        self.assertEqual(self.record()["detail"], "git status --short")

    def test_recent_preview_survives_completion_and_resets_per_turn(self):
        self.event("UserPromptSubmit")
        self.assertEqual(self.record()["detail"], "")
        command = "git diff\n\nrg --files"
        self.event("PreToolUse", tool_name="Bash", tool_input={"command": command})
        for event in ("PermissionRequest", "PostToolUseFailure", "PostToolUse", "Stop", "SessionEnd"):
            with self.subTest(event=event):
                self.event(event, tool_name="Bash", tool_response="PRIVATE_OUTPUT")
                self.assertEqual(self.record()["detail"], command)
        self.event("UserPromptSubmit")
        self.assertEqual(self.record()["detail"], "")

    def test_preview_is_bounded_utf8_and_common_credentials_are_hidden(self):
        command = r'''curl -H "Authorization: Bearer pretend-credential" -u "name:long password" --token secret-flag'''
        command += "\n$env:OPENAI_API_KEY = 'another value'\ngit status"
        preview = tool_preview("exec_command", {"cmd": command})
        for hidden in ("pretend-credential", "long password", "secret-flag", "another value"):
            self.assertNotIn(hidden, preview)
        self.assertTrue(preview.endswith("\ngit status"))
        self.assertEqual(display_preview(preview), preview)
        bounded = display_preview("命令" * 2000)
        self.assertLessEqual(len(bounded.encode("utf-8")), PREVIEW_BYTES)
        self.assertTrue(bounded.endswith("\n..."))

    def test_missing_event_does_not_look_connected(self):
        initial = self.store.snapshot()
        self.assertEqual(len(initial["sessions"]), 3)
        self.assertTrue(all(not r["connected"] and r["state"] == "offline" for r in initial["sessions"]))
        self.assertTrue(all(not r["demo"] for r in initial["sessions"]))

    def test_late_attachment_has_unknown_elapsed_until_new_prompt(self):
        self.event("PreToolUse", tool_name="Read")
        self.clock.value += 8
        self.assertEqual(self.record()["state"], "working")
        self.assertEqual(self.record()["detail"], "Tool: Read")
        self.assertIsNone(self.record()["elapsed_seconds"])
        self.event("UserPromptSubmit")
        self.clock.value += 2
        self.assertEqual(self.record()["elapsed_seconds"], 2)

    def test_settings_uses_exec_arguments_and_has_no_permission_decisions(self):
        config = settings()
        self.assertIn("PermissionRequest", config["hooks"])
        handler = config["hooks"]["PreToolUse"][0]["hooks"][0]
        self.assertEqual(handler["command"], str(Path(sys.executable).resolve()))
        self.assertIn("desk_hook.py", handler["args"][0])
        self.assertNotIn("permissions", config)
        self.assertNotIn("async", handler)  # preserve CLI event ordering

    def test_atomic_file_contract_and_invalid_inputs(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "live.json"
            write_atomic(path, self.store.snapshot(123456789))
            self.assertEqual(json.loads(path.read_text(encoding="utf-8"))["generated_at_ms"], 123456789)
            self.assertEqual(list(Path(tmp).glob("*.tmp")), [])
        with self.assertRaises(ValueError): sanitize_event({"hook_event_name": "Stop"})
        with self.assertRaises(ValueError): self.store.handle({"agent": "other"})


class DeskHTTPTests(unittest.TestCase):
    def setUp(self):
        self.store = DeskStore()
        self.server = DeskServer(("127.0.0.1", 0), self.store)
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()
        self.url = f"http://127.0.0.1:{self.server.server_port}"
        self.opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))

    def tearDown(self):
        self.server.shutdown(); self.server.server_close(); self.thread.join()

    def test_real_hook_process_to_snapshot(self):
        payload = {"hook_event_name": "PermissionRequest", "session_id": "integration-session",
                   "cwd": "E:/example/project", "tool_name": "Bash",
                   "tool_input": {"command": "curl --token SECRET_NEVER_STORE https://example.test\nrg --files"}}
        result = subprocess.run([sys.executable, str(Path(__file__).with_name("desk_hook.py")),
                                 "--port", str(self.server.server_port)],
                                input=json.dumps(payload).encode(), capture_output=True, timeout=5)
        self.assertEqual(result.returncode, 0)
        self.assertEqual(result.stdout, b"")
        self.assertEqual(result.stderr, b"")
        with self.opener.open(self.url + "/status", timeout=2) as response:
            snapshot = json.load(response)
        record = snapshot["sessions"][1]
        self.assertEqual((record["state"], record["agent"]), ("waiting", "claude"))
        self.assertEqual(record["detail"], "curl --token [redacted] https://example.test\nrg --files")
        self.assertNotIn("SECRET", json.dumps(snapshot))

    def test_reject_browser_requests_and_invalid_body(self):
        for headers, data, code in [({"Origin": "https://example.com"}, b"{}", 403),
                                     ({}, b"not-json", 400), ({}, b"x" * 4097, 400)]:
            req = urllib.request.Request(self.url + "/hook", data=data, headers=headers)
            with self.assertRaises(urllib.error.HTTPError) as caught:
                self.opener.open(req, timeout=2)
            self.assertEqual(caught.exception.code, code)

    def test_hook_failure_is_silent_success(self):
        result = subprocess.run([sys.executable, str(Path(__file__).with_name("desk_hook.py")),
                                 "--port", "1"], input=b"{\"hook_event_name\":\"Stop\",\"session_id\":\"s\"}",
                                capture_output=True, timeout=5)
        self.assertEqual((result.returncode, result.stdout, result.stderr), (0, b"", b""))


class DeskUSBTests(unittest.TestCase):
    def device(self, status):
        device = DeskDevice("mock port")
        device.link = Mock()
        device.link.is_open = True
        device.link.read_all.return_value = status
        device.link.write.side_effect = len
        return device

    def test_large_snapshot_fits_and_keeps_full_detail_on_capable_device(self):
        store = DeskStore()
        for i in range(MAX_SESSIONS):
            store.handle({"agent": "codex", "session_id": f"codex-{i:024x}",
                          "hook_event_name": "PermissionRequest", "tool_name": "X" * 120,
                          "project": '"' * 127, "tool_preview": "\\" * PREVIEW_BYTES})
        snapshot = store.snapshot()
        device = self.device(b"DESK/1 PSRAM=1 CAPACITY=30\n")
        with patch("desk_bridge.time.sleep") as sleep:
            device.publish(snapshot)
        chunks = [call.args[0] for call in device.link.write.call_args_list[:-1]]
        self.assertGreater(len(chunks), 1)
        self.assertEqual(sleep.call_count, len(chunks) - 1)
        self.assertTrue(all(len(chunk) <= USB_CHUNK_BYTES for chunk in chunks))
        frame = b"".join(chunks)
        self.assertLessEqual(len(frame), USB_LINE_BYTES)
        self.assertEqual(json.loads(frame), snapshot)

    def test_legacy_device_receives_only_first_three(self):
        store = DeskStore()
        for i in range(CARD_COUNT + 1):
            store.handle({"agent": "codex", "session_id": f"codex-{i:024x}", "hook_event_name": "SessionStart"})
        snapshot = store.snapshot()
        device = self.device(b"DESK/1 PSRAM=1 LIVE=1\n")
        device.publish(snapshot)
        transmitted = json.loads(device.link.write.call_args_list[0].args[0])
        self.assertNotIn("overflow_sessions", transmitted)
        self.assertEqual(transmitted["sessions"], snapshot["sessions"])
        self.assertEqual(len(snapshot["overflow_sessions"]), 1)


if __name__ == "__main__":
    unittest.main()
