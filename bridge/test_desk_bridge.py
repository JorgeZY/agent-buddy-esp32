"""Offline hook-to-snapshot tests. No Claude account or CLI is invoked."""
import json
import os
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
                         DeskDevice, DeskServer, DeskStore, codex_approval_settings,
                         install_user_hooks, settings, user_hooks_configured, write_atomic, write_codex_hooks)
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

    def test_claude_approval_waits_for_its_own_tool_result(self):
        first = {"tool_name": "Bash", "tool_input": {"command": "curl --token FIRST_SECRET https://example.test"}}
        second = {"tool_name": "Bash", "tool_input": {"command": "curl --token SECOND_SECRET https://example.test"}}
        self.event("PermissionRequest", prompt_id="prompt-a", **first)
        self.event("PermissionRequest", prompt_id="prompt-a", **second)
        self.event("Notification", notification_type="permission_prompt")
        self.event("PreToolUse", tool_name="Read", tool_input={"file_path": "src/main.c"})
        self.event("PostToolUse", prompt_id="prompt-a", **first)
        self.assertEqual((self.record()["state"], self.record()["detail"]),
                         ("waiting", "curl --token [redacted] https://example.test"))
        self.event("PostToolUseFailure", prompt_id="older-prompt", **second)
        self.assertEqual(self.record()["state"], "waiting")
        self.event("PostToolUseFailure", prompt_id="prompt-a", **second)
        self.assertEqual(self.record()["state"], "error")

    def test_claude_denial_leaves_waiting_when_its_batch_resolves(self):
        call = {"tool_name": "Bash", "tool_input": {"command": "git status"}}
        self.event("PermissionRequest", **call)
        self.event("PostToolBatch", tool_calls=[{"tool_name": "Read", "tool_input": {"file_path": "README.md"}}])
        self.assertEqual(self.record()["state"], "waiting")
        self.event("PostToolBatch", tool_calls=[{**call, "tool_response": "PRIVATE_DENIAL"}])
        self.assertEqual((self.record()["state"], self.record()["detail"]), ("thinking", "git status"))

    def test_claude_network_approval_notification_can_create_a_card(self):
        self.event("Notification", notification_type="permission_prompt", message="PRIVATE_NOTIFICATION")
        self.assertEqual((self.record()["state"], self.record()["action"], self.record()["detail"]),
                         ("waiting", "请回到终端确认", ""))
        self.event("PreToolUse", tool_name="Read")
        self.assertEqual(self.record()["state"], "waiting")
        self.event("Notification", notification_type="idle_prompt")
        self.assertEqual(self.record()["state"], "idle")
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
        self.assertIn("PostToolBatch", config["hooks"])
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

    def test_codex_hook_install_preserves_other_hooks_and_is_idempotent(self):
        existing = {"hooks": {"PermissionRequest": [{"hooks": [{"type": "command", "command": "other"}]}]}}
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "hooks.json"
            path.write_text(json.dumps(existing), encoding="utf-8")
            write_codex_hooks(path, 12345)
            original = path.read_bytes()
            write_codex_hooks(path, 12345)
            self.assertEqual(path.read_bytes(), original)
        self.assertEqual(json.loads(original)["hooks"]["PermissionRequest"][0],
                         existing["hooks"]["PermissionRequest"][0])

    def test_user_hook_install_merges_both_profiles_and_updates_port(self):
        unrelated = {"matcher": "Read", "hooks": [{"type": "command", "command": "another-hook"}]}
        with tempfile.TemporaryDirectory() as tmp:
            home = Path(tmp).resolve()
            claude, codex = home / "claude profile/settings.json", home / "codex profile/hooks.json"
            original = {"model": "example", "hooks": {"PreToolUse": [unrelated]}}
            write_atomic(claude, original)
            original_bytes = claude.read_bytes()
            with patch.dict(os.environ, {"CLAUDE_CONFIG_DIR": str(claude.parent), "CODEX_HOME": str(codex.parent)}):
                self.assertFalse(user_hooks_configured(47824))
                self.assertFalse(codex.exists())
                self.assertEqual(set(install_user_hooks(47824)), {claude, codex})
                self.assertTrue(user_hooks_configured(47824))
                self.assertFalse(user_hooks_configured(47825))
                first = claude.read_bytes()
                install_user_hooks(47824)
                self.assertEqual(claude.read_bytes(), first)
                install_user_hooks(47825)
            result = json.loads(claude.read_bytes())
            self.assertEqual(result["model"], "example")
            self.assertEqual(result["hooks"]["PreToolUse"],
                             [unrelated, *settings(47825)["hooks"]["PreToolUse"]])
            self.assertEqual(json.loads(codex.read_bytes()), codex_approval_settings(47825))
            self.assertEqual(claude.with_name("settings.json.agent-desk.bak").read_bytes(), original_bytes)

    def test_packaged_hook_install_replaces_source_and_relocated_package(self):
        unrelated = {"matcher": "Read", "hooks": [{"type": "command", "command": "another-hook"}]}
        with tempfile.TemporaryDirectory() as tmp:
            home = Path(tmp).resolve()
            claude, codex = home / "claude/settings.json", home / "codex/hooks.json"
            with patch.dict(os.environ, {"CLAUDE_CONFIG_DIR": str(claude.parent), "CODEX_HOME": str(codex.parent)}):
                install_user_hooks(47824)
                source_settings = json.loads(claude.read_bytes())
                source_group = source_settings["hooks"]["PreToolUse"][0]
                source_settings["hooks"]["PreToolUse"] += [unrelated, source_group]
                write_atomic(claude, source_settings)
                for directory in ("Portable's first folder", "移动后的 ‘文件夹’"):
                    executable = home / directory / "AgentDeskBridge.exe"
                    with patch.object(sys, "frozen", True, create=True), patch.object(sys, "executable", str(executable)):
                        self.assertFalse(user_hooks_configured(47824))
                        install_user_hooks(47824)
                        self.assertTrue(user_hooks_configured(47824))
                        loaded = json.loads(claude.read_bytes())
                        group = loaded["hooks"]["PreToolUse"][0]
                        self.assertEqual(group["hooks"][0]["command"], str(executable))
                        self.assertEqual(group["hooks"][0]["args"], ["hook", "--agent", "claude", "--port", "47824"])
                        self.assertEqual(loaded["hooks"]["PreToolUse"], [group, unrelated])
                        self.assertEqual(json.loads(codex.read_bytes()), codex_approval_settings())

    def test_user_hook_install_validates_both_files_before_writing(self):
        with tempfile.TemporaryDirectory() as tmp:
            home = Path(tmp)
            claude, codex = home / "claude/settings.json", home / "codex/hooks.json"
            write_atomic(claude, {"model": "example"})
            write_atomic(codex, {"hooks": {"PermissionRequest": False}})
            original = claude.read_bytes()
            with patch.dict(os.environ, {"CLAUDE_CONFIG_DIR": str(claude.parent), "CODEX_HOME": str(codex.parent)}):
                with self.assertRaises(ValueError):
                    user_hooks_configured(47824)
                with self.assertRaises(ValueError):
                    install_user_hooks(47824)
            self.assertEqual(claude.read_bytes(), original)
            self.assertFalse(claude.with_name("settings.json.agent-desk.bak").exists())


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

    def test_configured_codex_hook_delivers_waiting_and_interrupt(self):
        config = codex_approval_settings(self.server.server_port)["hooks"]
        payload = {"hook_event_name": "PermissionRequest", "session_id": "native-session", "turn_id": "private-turn",
                   "cwd": "E:/example/project", "tool_name": "Bash",
                   "tool_input": {"command": "git status --short", "description": "private justification"}}

        def hook_and_fetch():
            command = config[payload["hook_event_name"]][0]["hooks"][0]["command"]
            if sys.platform == "win32":
                command = ["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", command]
            result = subprocess.run(command, shell=sys.platform != "win32", input=json.dumps(payload).encode(),
                                    capture_output=True, timeout=5)
            self.assertEqual((result.returncode, result.stdout, result.stderr), (0, b"", b""))
            with self.opener.open(self.url + "/status", timeout=2) as response:
                return json.load(response)["sessions"][0]

        waiting = hook_and_fetch()
        self.assertEqual((waiting["agent"], waiting["state"], waiting["detail"]),
                         ("codex", "waiting", "git status --short"))
        self.assertNotIn("private", json.dumps(waiting))
        payload["hook_event_name"] = "Interrupt"
        self.assertEqual(hook_and_fetch()["state"], "done")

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
