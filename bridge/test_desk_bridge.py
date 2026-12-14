"""Offline hook-to-snapshot tests. No Claude account or CLI is invoked."""
from datetime import datetime, timedelta, timezone
from io import StringIO
import json
import os
from pathlib import Path
import secrets
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from unittest.mock import Mock, patch
import urllib.error
import urllib.request

from desk_bridge import (CARD_COUNT, MAX_SESSIONS, USB_CHUNK_BYTES, USB_LINE_BYTES,
                         DeskDevice, DeskServer, DeskStore, codex_approval_settings,
                         hook_arguments, install_user_hooks, main, merge_hook_groups, settings, user_hooks_configured,
                         write_atomic, write_codex_hooks, usb_json)
from desk_daily import MAX_TOKEN_COUNT
from desk_detail import PREVIEW_BYTES, display_preview, tool_preview
from desk_hook import CLAUDE_EVENTS, interaction_request, sanitize_event
from desk_interaction import interaction_mac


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

    def test_silent_tool_keeps_timing_without_permanently_pinning_a_lost_session(self):
        self.event("UserPromptSubmit")
        self.event("PreToolUse", tool_name="Bash", tool_use_id="long", tool_input={"command": "build"})
        self.clock.value += 121
        self.assertEqual((self.record()["state"], self.record()["elapsed_seconds"]), ("working", 121))
        self.clock.value += 240
        self.assertEqual(self.record()["elapsed_seconds"], 361)
        self.clock.value += 600
        self.assertEqual((self.record()["connected"], self.record()["elapsed_seconds"]), (False, 900))
        self.assertEqual(self.store.diagnostics()["events"][-1]["reason"], "event_timeout")

    def test_tool_timeout_configuration_never_shortens_normal_freshness(self):
        for grace, limit in ((0, 120), (30, 120), (180, 180)):
            with self.subTest(grace=grace):
                self.store = DeskStore(120, self.clock, tool_timeout=grace)
                self.event("UserPromptSubmit")
                self.event("PreToolUse", tool_name="Bash", tool_use_id="one")
                self.clock.value += limit
                self.assertTrue(self.record()["connected"])
                self.clock.value += 1
                self.assertFalse(self.record()["connected"])
                self.assertEqual(self.record()["elapsed_seconds"], limit)

    def test_tool_grace_does_not_outlive_completion_or_wait_for_approval(self):
        for name in ("PostToolUse", "PostToolUseFailure", "PostToolBatch", "Stop", "StopFailure",
                     "PermissionRequest", "SessionEnd"):
            with self.subTest(name=name):
                self.event("UserPromptSubmit")
                call = {"tool_name": "Bash", "tool_use_id": name, "tool_input": {"command": "build"}}
                self.event("PreToolUse", **call)
                self.clock.value += 220
                self.event(name, **({"tool_calls": [call]} if name == "PostToolBatch" else call))
                self.assertEqual(self.record()["elapsed_seconds"], 220)
                if name == "SessionEnd":
                    self.assertFalse(self.record()["connected"])
                self.clock.value += 121
                self.assertFalse(self.record()["connected"])
        self.event("UserPromptSubmit")
        self.event("PreToolUse", tool_name="AskUserQuestion", tool_use_id="q")
        self.clock.value += 121
        self.assertFalse(self.record()["connected"])

    def test_grace_is_per_call_and_does_not_extend_codex_or_another_session(self):
        self.event("UserPromptSubmit")
        self.event("PreToolUse", tool_name="Agent", tool_use_id="slow")
        self.event("PreToolUse", "other", agent="codex", tool_name="Bash")
        self.event("UserPromptSubmit", "third")
        for n in range(8):
            call = {"tool_name": "Read", "tool_use_id": str(n)}
            self.event("PreToolUse", **call)
            self.event("PostToolUse", **call)
        self.clock.value += 150
        self.assertEqual([s["connected"] for s in self.store.snapshot()["sessions"]], [False, True, False])
        self.event("PostToolUse", tool_name="Agent", tool_use_id="slow")
        self.assertEqual(self.record()["elapsed_seconds"], 150)
        self.clock.value += 121
        self.assertFalse(self.record()["connected"])

    def test_previous_prompt_end_cannot_disconnect_current_tool(self):
        self.event("UserPromptSubmit", prompt_id="old")
        self.event("UserPromptSubmit", prompt_id="current")
        self.event("PreToolUse", prompt_id="current", tool_name="Bash", tool_use_id="one")
        for name in ("Stop", "StopFailure", "SessionEnd"):
            self.event(name, prompt_id="old")
            self.assertEqual(self.record()["state"], "working")
        self.assertEqual(self.store.diagnostics()["events"][-1]["reason"], "old_turn_ignored")
        self.event("SessionEnd", prompt_id="current")
        self.assertFalse(self.record()["connected"])
        self.assertEqual(self.store.diagnostics()["events"][-1]["reason"], "session_end")

    def test_unrenderable_command_uses_only_tool_name_and_cannot_be_approved(self):
        data = {"tool_name": "Bash", "tool_input": {"command": "cat PRIVATE\ufffd.txt"}}
        self.event("UserPromptSubmit")
        self.event("PreToolUse", tool_use_id="replacement", **data)
        row = self.record()
        self.assertEqual((row["state"], row["detail"]), ("working", "Tool: Bash"))
        self.assertNotIn("\ufffd", usb_json(self.store.snapshot()).decode())
        self.assertNotIn("PRIVATE", json.dumps(self.store.diagnostics()))
        self.assertEqual(self.store.diagnostics()["events"][-1]["reason"], "preview_omitted")
        self.assertRaises(ValueError, interaction_request, {**data, "session_id": "test",
                          "hook_event_name": "PermissionRequest", "cwd": "E:/example"})
        self.store.handle({"agent": "claude", "session_id": row["session_id"], "tool_name": "Read",
                           "hook_event_name": "PreToolUse", "project": "demo\ufffd", "tool_preview": "\ufffd"})
        self.assertEqual(self.record()["project"], "demo")
        self.assertEqual(self.record()["detail"], "Tool: Read")
        self.assertTrue(self.record()["connected"])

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

    def test_session_name_updates_preserve_provider_project_and_identity(self):
        self.event("SessionStart", "same", "claude")
        self.event("SessionStart", "same", "codex")
        codex, claude, _ = self.store.snapshot()["sessions"]
        self.assertNotIn("session_name", codex)
        self.assertEqual(self.store.session_ids("claude"), {claude["session_id"]})

        self.store.update_session_names({codex["session_id"]: "整理构建设置", claude["session_id"]: "Release checklist"})
        named = self.store.snapshot()["sessions"]
        self.assertEqual(named[0], {**codex, "session_name": "整理构建设置"})
        self.assertEqual(named[1], {**claude, "session_name": "Release checklist"})

        self.store.update_session_names({codex["session_id"]: "更新构建设置"})
        updated = self.store.snapshot()["sessions"]
        self.assertEqual(updated[0], {**codex, "session_name": "更新构建设置"})
        self.assertEqual(updated[1], claude)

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
        self.event("PreToolUse", tool_name="Read", tool_input={"file_path": "app.py"}, tool_use_id="read")
        self.event("PreToolUse", tool_name="Edit", tool_input={"file_path": "app.py", "new_string": "PRIVATE"})
        command = {"tool_name": "Bash", "tool_input": {"command": "pytest --token PRIVATE"}}
        self.event("PreToolUse", tool_use_id="test", **command)
        self.event("PreToolUse", tool_use_id="test", **command)
        self.event("PermissionRequest", **command)
        self.event("PostToolUse", tool_response="PRIVATE", **command)
        self.event("PostToolUse", tool_name="Read", tool_use_id="read")
        self.event("Stop")
        row = self.record()
        self.assertEqual((row["tool_count"], row["last_tool"], row["detail"]), (3, "Bash", "pytest --token [redacted]"))
        self.assertEqual(row["previous_tools"], [{"name": "Edit", "preview": "app.py"},
                                                 {"name": "Read", "preview": "app.py", "outcome": {"status": "ok"}}])
        self.assertNotIn("PRIVATE", json.dumps(row))
        self.event("UserPromptSubmit")
        self.assertEqual(self.record()["detail"], "")
        self.assertNotIn("tool_count", self.record())
        self.assertNotIn("previous_tools", self.record())

    def test_parallel_results_match_only_the_original_call_and_do_not_leak_output(self):
        self.event("UserPromptSubmit")
        for key in ("a", "b", "c"):
            self.event("PreToolUse", tool_use_id=key, tool_name="Edit",
                       tool_input={"file_path": f"src/{key}.c", "new_string": "PRIVATE"})
        self.event("PostToolUseFailure", tool_use_id="b", tool_name="Edit", duration_ms=1409,
                   error="PRIVATE_ERROR")
        self.event("PostToolUse", tool_use_id="a", tool_name="Edit", duration_ms=0,
                   tool_response={"data": "PRIVATE_RESPONSE"})
        self.event("PostToolUse", tool_use_id="c", tool_name="Read", duration_ms=200)
        self.event("PostToolUse", tool_name="Edit")
        self.event("PostToolUse", tool_use_id="b", tool_name="Edit")
        row = self.record()
        self.assertNotIn("last_outcome", row)
        self.assertEqual(row["previous_tools"][0]["outcome"], {"status": "failed", "duration_ms": 1409})
        self.assertEqual(row["previous_tools"][1]["outcome"], {"status": "ok", "duration_ms": 0})
        self.assertEqual(row["changed_files"], ["src/a.c"])
        self.assertNotIn("PRIVATE", json.dumps(row))
        self.event("PostToolUse", tool_use_id="c", tool_name="Edit", duration_ms=True)
        self.assertEqual(self.record()["last_outcome"], {"status": "ok"})
        self.assertEqual(self.record()["changed_files"], ["src/c.c", "src/a.c"])

    def test_write_list_is_bounded_and_tracks_successful_files_per_turn(self):
        self.event("UserPromptSubmit", prompt_id="one")
        self.event("PreToolUse", tool_use_id="slow", tool_name="Edit", tool_input={"file_path": "first.c"})
        for i in range(8):
            self.event("PreToolUse", tool_use_id=str(i), tool_name="Write",
                       tool_input={"file_path": f"src/{i}.c", "content": "PRIVATE"})
            self.event("PostToolUse", tool_use_id=str(i), tool_name="Write", duration_ms=23)
        self.event("PostToolUse", tool_use_id="slow", tool_name="Edit")
        self.event("PreToolUse", tool_use_id="repeat", tool_name="Edit", tool_input={"file_path": "src/5.c"})
        self.event("PostToolUse", tool_use_id="repeat", tool_name="Edit", duration_ms=100)
        self.event("PostToolUse", tool_use_id="slow", tool_name="Edit")
        self.event("SessionStart", source="compact")
        self.event("Stop")
        row = self.record()
        self.assertEqual(row["changed_files"], ["src/5.c", "first.c", "src/7.c", "src/6.c", "src/4.c"])
        self.assertEqual(row["last_outcome"], {"status": "ok", "duration_ms": 100})
        self.assertNotIn("PRIVATE", json.dumps(row))
        self.event("UserPromptSubmit", prompt_id="two")
        self.event("PostToolUse", tool_use_id="slow", tool_name="Edit", prompt_id="one")
        self.assertNotIn("changed_files", self.record())
        self.assertNotIn("last_outcome", self.record())

    def test_unconfirmed_calls_are_not_changes_and_utf8_paths_keep_the_filename(self):
        for tool in ("Read", "Bash", "mcp__foo__Edit"):
            self.event("PreToolUse", tool_use_id=tool, tool_name=tool, tool_input={"file_path": "test.txt"})
            self.event("PostToolUse", tool_use_id=tool, tool_name=tool)
        denied = dict(tool_use_id="denied", tool_name="Write", tool_input={"file_path": "denied.txt"})
        self.event("PreToolUse", **denied)
        self.event("PermissionRequest", **denied)
        self.event("PostToolBatch", tool_calls=[denied])
        self.assertNotIn("changed_files", self.record())
        self.assertNotIn("last_outcome", self.record())
        path = "目录/" * 150 + "中文.c"
        self.event("PreToolUse", tool_use_id="long", tool_name="Write", tool_input={"file_path": path})
        self.event("PostToolUse", tool_use_id="long", tool_name="Write", duration_ms=-1)
        actual = self.record()["changed_files"][0]
        self.assertTrue(actual.startswith("...") and actual.endswith("中文.c"))
        self.assertLessEqual(len(actual.encode()), 255)
        self.assertEqual(self.record()["last_outcome"], {"status": "ok"})
        self.event("SessionStart", source="clear")
        self.assertNotIn("changed_files", self.record())

    def test_tool_trail_is_bounded_per_claude_turn_and_never_shows_previous_arguments_for_another_tool(self):
        self.event("UserPromptSubmit")
        for i in range(9):
            self.event("PreToolUse", tool_name="Read", tool_input={"file_path": f"{i}/" + "汉" * 400})
        self.event("PreToolUse", tool_name="mcp__custom__lookup", tool_input={"path": "PRIVATE"})
        self.event("PreToolUse", "other", tool_name="Read", tool_input={"file_path": "other"})
        self.event("PreToolUse", agent="codex", tool_name="Bash", tool_input={"command": "ls"})
        row = self.record()
        self.assertEqual(row["tool_count"], 10)
        self.assertEqual(row["detail"], "Tool: mcp__custom__lookup")
        self.assertNotIn("PRIVATE", json.dumps(row))
        self.assertNotIn("tool_count", self.store.snapshot()["sessions"][0])
        self.assertEqual([x["preview"][0] for x in row["previous_tools"]], list("8765"))
        for call in row["previous_tools"]:
            self.assertLessEqual(len(call["preview"].encode("utf-8")), 512)
            self.assertTrue(call["preview"].endswith("..."))
        self.event("SessionStart", source="compact")
        self.assertEqual(self.record()["tool_count"], 10)
        self.event("SessionStart", source="clear")
        self.assertNotIn("previous_tools", self.record())

    def test_late_approval_is_suppressed_but_new_invocation_can_repeat_the_same_input(self):
        self.event("UserPromptSubmit", prompt_id="one")
        request = {"prompt_id": "one", "tool_name": "Write",
                   "tool_input": {"file_path": r"E:\Projects\agent-buddy-esp32\check.txt", "content": "PRIVATE"}}
        self.event("PreToolUse", tool_use_id="a", **request)
        self.event("PostToolBatch", prompt_id="one", tool_calls=[
            {"tool_use_id": "a", "tool_name": "Write", "tool_input": {"file_path": "check.txt", "content": "PRIVATE"}}])
        self.event("PermissionRequest", **request)
        self.assertEqual(self.record()["state"], "thinking")
        self.event("PreToolUse", tool_use_id="b", **request)
        self.event("PermissionRequest", **request)
        self.assertEqual((self.record()["state"], self.record()["tool_count"]), ("waiting", 2))
        self.event("UserPromptSubmit", prompt_id="two")
        self.event("PreToolUse", tool_use_id="c", **request)
        self.event("PostToolUseFailure", tool_use_id="b", **request)
        self.assertNotIn("tool_count", self.record())
        self.assertEqual(self.record()["state"], "thinking")
        self.event("Stop", prompt_id="two")
        self.event("PreToolUse", prompt_id="two", tool_name="AskUserQuestion", tool_use_id="d")
        self.assertEqual(self.record()["state"], "done")

    def test_duplicate_tool_hook_is_not_counted_after_it_scrolls_out_of_view(self):
        for i in [*range(9), 1]:
            self.event("PreToolUse", prompt_id="one", tool_name="Read", tool_use_id=str(i),
                       tool_input={"file_path": f"src/{i}.py"})
        self.assertEqual((self.record()["tool_count"], self.record()["detail"]), (9, "src/8.py"))

    def test_question_survives_parallel_tool_and_subagent_stop(self):
        self.event("UserPromptSubmit", prompt_id="turn")
        self.event("PreToolUse", prompt_id="turn", tool_name="AskUserQuestion",
                   tool_use_id="question", tool_input={"questions": ["PRIVATE"]})
        self.event("PreToolUse", prompt_id="turn", tool_name="Read", tool_input={"file_path": "app.py"})
        self.event("PostToolUse", prompt_id="turn", tool_name="Read", tool_input={"file_path": "app.py"})
        self.event("Stop", prompt_id="turn", agent_id="worker")
        self.event("StopFailure", prompt_id="turn", agent_id="worker")
        self.event("Notification", notification_type="permission_prompt")
        self.assertEqual(self.record()["state"], "waiting")
        self.assertEqual(self.record()["action"], "请回到终端回答")
        self.assertEqual(self.record()["detail"], "Tool: AskUserQuestion")
        self.assertNotIn("PRIVATE", json.dumps(self.store.snapshot()))
        self.event("PostToolUse", prompt_id="turn", tool_name="AskUserQuestion", tool_use_id="question",
                   tool_input={"answers": {"PRIVATE": "PRIVATE"}})
        self.assertEqual((self.record()["state"], self.record()["detail"]), ("thinking", "app.py"))
        self.assertNotIn("PRIVATE", json.dumps(self.store.snapshot()))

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

    def test_preview_survives_unknown_result_and_clears_on_prompt(self):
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

    def test_only_interactions_wait_for_a_reply_and_native_exit_notices_finish(self):
        config = settings()
        self.assertNotIn("permissions", config)
        self.assertNotIn("statusLine", config)
        self.assertEqual(set(config["hooks"]), set(CLAUDE_EVENTS))
        executable, *args = hook_arguments("claude", 47824)
        sync_end = os.name != "nt" or Path(executable).name.casefold() == "agentdeskhook.exe"
        sync = []
        for event, groups in config["hooks"].items():
            status = {"hooks": [{"type": "command", "command": executable, "args": args,
                                 "timeout": 2, "async": not (sync_end and event in ("Stop", "SessionEnd"))}]}
            if event == "PreToolUse":
                status["matcher"] = "^(?!(?:Read|Grep|Glob)$).+"
            self.assertEqual(groups[0], status)
            for group in groups[1:]:
                sync.append((event, group["matcher"]))
                self.assertEqual(group["hooks"], [{"type": "command", "command": executable,
                                                   "args": [*args, "--interaction"], "timeout": 30}])
        self.assertCountEqual(sync, [("PermissionRequest", "Bash|PowerShell|Read|Write|Edit"),
                                     ("PreToolUse", "AskUserQuestion")])

    def test_legacy_python_status_hooks_migrate_without_duplicates(self):
        with tempfile.TemporaryDirectory() as tmp:
            old = Path(tmp) / "no-native-client.exe"
            with patch("desk_bridge.native_hook_path", return_value=old):
                previous = settings(12345)
            previous["hooks"]["PreToolUse"][0].pop("matcher")
            for groups in previous["hooks"].values():
                handler = groups[0]["hooks"][0]
                self.assertEqual(handler["command"], str(Path(sys.executable).resolve()))
                self.assertIn("desk_hook.py", handler["args"][0])
                del handler["async"]
                groups.append(groups[0])
            previous["hooks"]["Stop"][0]["hooks"][0]["async"] = False
            previous["hooks"]["PermissionRequest"][1]["hooks"][0]["async"] = True
            custom = {"hooks": [{**previous["hooks"]["Stop"][0]["hooks"][0], "statusMessage": "mine"}]}
            previous["hooks"]["Stop"].append(custom)
            expected = settings(12346)
            self.assertTrue(merge_hook_groups(previous, expected, "fixture"))
            self.assertFalse(merge_hook_groups(previous, expected, "fixture"))
            expected["hooks"]["Stop"].append(custom)
            self.assertEqual(previous, expected)

    def test_atomic_file_contract_and_invalid_inputs(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "live.json"
            write_atomic(path, self.store.snapshot(123456789))
            self.assertEqual(json.loads(path.read_text(encoding="utf-8"))["generated_at_ms"], 123456789)
            self.assertEqual(list(Path(tmp).glob("*.tmp")), [])
        with self.assertRaises(ValueError): sanitize_event({"hook_event_name": "Stop"})
        with self.assertRaises(ValueError): self.store.handle({"agent": "other"})

    def test_live_snapshot_skips_locked_frames_and_recovers_with_latest_state(self):
        with tempfile.TemporaryDirectory() as tmp, patch("sys.stderr", new_callable=StringIO) as log:
            path = Path(tmp) / "desk-live.json"
            self.store.write_live_snapshot(path)
            original = path.read_bytes()
            with patch("desk_bridge.os.replace", side_effect=PermissionError("locked")), \
                 patch("desk_bridge.time.sleep") as sleep:
                self.event("UserPromptSubmit")
                frame = self.store.write_live_snapshot(path)
                self.assertEqual(frame["sessions"][1]["state"], "thinking")
                self.assertTrue(sleep.called)
                sleep.reset_mock()
                self.event("PreToolUse", tool_name="Read")
                frame = self.store.write_live_snapshot(path)
                self.assertEqual(frame["sessions"][1]["state"], "working")
                sleep.assert_not_called()
                self.assertEqual(self.store.diagnostics()["snapshot"], {"write_failed": True, "write_errors": 2})
                self.assertEqual(path.read_bytes(), original)
                self.assertEqual(list(path.parent.glob("*.tmp")), [])
                self.assertEqual(len(log.getvalue().splitlines()), 1)
                # Configuration writes must still report failures to the caller.
                with self.assertRaises(PermissionError):
                    write_codex_hooks(path.with_name("hooks.json"), 12345)
            self.event("Stop")
            current = self.store.write_live_snapshot(path)
            self.assertEqual(current["sessions"][1]["state"], "done")
            self.assertEqual(json.loads(path.read_bytes()), current)
            self.assertEqual(self.store.diagnostics()["snapshot"], {"write_failed": False, "write_errors": 2})
            self.assertIn("resumed", log.getvalue())
            self.assertEqual(list(path.parent.glob("*.tmp")), [])

    def test_locked_temp_is_cleaned_after_release_without_touching_other_writers(self):
        with tempfile.TemporaryDirectory() as tmp, patch("sys.stderr", new_callable=StringIO):
            path = Path(tmp) / "desk-live.json"
            other = Path(tmp) / "desk-live.json.other.tmp"
            other.write_bytes(b"untouched")
            path.write_bytes(b"{}")
            with patch("desk_bridge.os.replace", side_effect=PermissionError("locked")), \
                 patch.object(Path, "unlink", side_effect=PermissionError("locked")), \
                 patch("desk_bridge.time.sleep"):
                for _ in range(3):
                    self.store.write_live_snapshot(path)
                self.assertEqual(path.read_bytes(), b"{}")
                self.assertEqual(len(list(path.parent.glob("*.tmp"))), 2)
            self.event("UserPromptSubmit")
            current = self.store.write_live_snapshot(path)
            self.assertEqual(json.loads(path.read_bytes()), current)
            self.assertEqual(list(path.parent.glob("*.tmp")), [other])
            self.assertEqual(other.read_bytes(), b"untouched")

    @unittest.skipUnless(os.name == "nt", "Windows file sharing")
    def test_windows_reader_denies_replace_until_closed(self):
        with tempfile.TemporaryDirectory() as tmp, patch("sys.stderr", new_callable=StringIO) as log:
            path = Path(tmp) / "desk-live.json"
            path.write_bytes(b"{}")
            with path.open("rb") as reader:
                self.store.write_live_snapshot(path)
                self.assertEqual(reader.read(), b"{}")
                self.assertIn("WinError", log.getvalue())
                self.assertEqual(list(path.parent.glob("*.tmp")), [])
            current = self.store.write_live_snapshot(path)
            self.assertEqual(json.loads(path.read_bytes()), current)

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
                        interaction = loaded["hooks"]["PreToolUse"][1]
                        self.assertEqual(interaction["matcher"], "AskUserQuestion")
                        self.assertEqual(interaction["hooks"][0]["args"],
                                         ["hook", "--agent", "claude", "--port", "47824", "--interaction"])
                        self.assertEqual(loaded["hooks"]["PreToolUse"], [group, interaction, unrelated])
                        self.assertEqual(json.loads(codex.read_bytes()), codex_approval_settings())

    def test_claude_only_setup_does_not_touch_codex_profile(self):
        with tempfile.TemporaryDirectory() as tmp:
            home = Path(tmp).resolve()
            claude, codex = home / "claude/settings.json", home / "codex/hooks.json"
            write_atomic(codex, {"hooks": {}})
            previous = codex.read_bytes()
            with patch.dict(os.environ, {"CLAUDE_CONFIG_DIR": str(claude.parent), "CODEX_HOME": str(codex.parent)}):
                self.assertEqual(install_user_hooks(47824, claude_only=True), (claude,))
                self.assertEqual(json.loads(claude.read_bytes()), settings())
            self.assertEqual(codex.read_bytes(), previous)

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

    def test_diagnostics_is_bounded_and_contains_no_user_fields(self):
        event = {"session_id": "PRIVATE", "cwd": "E:/PRIVATE", "tool_name": "Bash",
                 "tool_input": {"command": "echo PRIVATE"}}
        for i in range(30):
            for name in ("PreToolUse", "SessionEnd"):
                self.store.handle(sanitize_event({**event, "hook_event_name": name}))
        with self.opener.open(self.url + "/diagnostics", timeout=2) as response:
            summary = json.load(response)
        self.assertIsNone(summary["usb"])
        self.assertFalse(summary["native_hooks"])
        self.assertEqual(summary["online"], 0)
        self.assertEqual(len(summary["events"]), 24)
        self.assertNotIn("PRIVATE", json.dumps(summary))
        self.assertNotIn("session_id", json.dumps(summary))
        self.assertNotIn("events", self.store.snapshot())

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

    def attach_interactive_device(self):
        device = DeskDevice("mock port")
        device.link = Mock(is_open=True)
        device.link.read_all.return_value = b"DESK/1 PSRAM=1 GT911=1 INTERACTION=1\n"
        device.link.write.side_effect = len
        device.publish(self.store.snapshot())
        self.server.device = device
        self.server.interaction_key = secrets.token_bytes(32)
        return device

    def interaction_post(self, value, *, authenticate=True):
        body = json.dumps(value).encode("utf-8")
        nonce = secrets.token_hex(16)
        headers = {"Content-Type": "application/json", "X-Agent-Desk-Nonce": nonce}
        if authenticate:
            headers["X-Agent-Desk-MAC"] = interaction_mac(self.server.interaction_key, "request", nonce, body)
        return urllib.request.Request(self.url + "/interaction", data=body, headers=headers), nonce

    def start_interaction(self, value):
        post, nonce = self.interaction_post(value)
        result = []

        def wait_for_device():
            try:
                with self.opener.open(post, timeout=4) as response:
                    result.append((response.status, response.headers.get("X-Agent-Desk-MAC"), response.read()))
            except OSError as error:
                result.append(error)

        request = threading.Thread(target=wait_for_device, daemon=True)
        request.start()
        return request, result, nonce

    def wait_for_interaction(self, device):
        deadline = time.monotonic() + 2
        while time.monotonic() < deadline:
            entries = device.interactions.display_entries()
            if entries:
                return entries[0]["id"]
            time.sleep(.01)
        self.fail("Claude hook did not reach the USB queue")

    def test_only_authenticated_usb_submissions_resolve_pending_questions(self):
        device = self.attach_interactive_device()
        sid = "claude-" + "1" * 24
        payload = {"session_id": sid, "project": "test project", "kind": "question", "questions": [{
            "text": "Pick one color", "multi_select": False,
            "options": [{"label": "Blue", "description": ""}, {"label": "Green", "description": ""}]}]}
        unsigned, _ = self.interaction_post(payload, authenticate=False)
        with self.assertRaises(urllib.error.HTTPError) as failure:
            self.opener.open(unsigned, timeout=2)
        self.assertEqual(failure.exception.code, 403)

        request, result, nonce = self.start_interaction(payload)
        request_id = self.wait_for_interaction(device)
        device.link.write.reset_mock()
        device.link.read_all.return_value = b""
        device.publish(self.store.snapshot())
        frame = json.loads(device.link.write.call_args_list[0].args[0])
        self.assertEqual(frame["interactions"][0]["questions"], payload["questions"])
        self.assertNotIn("interactions", self.store.snapshot())
        with self.opener.open(self.url + "/status", timeout=2) as response:
            self.assertNotIn("Pick one color", response.read().decode())

        device.link.read_all.return_value = f"interaction {request_id} allow\ninteraction {request_id} answer 3\n".encode()
        device.publish(self.store.snapshot())
        self.assertTrue(request.is_alive())
        device.link.read_all.return_value = (f"interaction {request_id} answer 2\n"
                                             f"interaction {request_id} answer 1\n").encode()
        device.publish(self.store.snapshot())
        request.join(2)
        self.assertFalse(request.is_alive())
        status, mac, body = result[0]
        self.assertEqual(status, 200)
        self.assertEqual(json.loads(body), {"action": "answer", "masks": [2]})
        self.assertEqual(mac, interaction_mac(self.server.interaction_key, "reply", nonce, body))
        self.assertFalse(device.interactions.display_entries())

    def test_usb_deadline_does_not_restart_or_accept_late_replies(self):
        device = self.attach_interactive_device()
        clock = FakeClock()
        device.interactions.clock = clock
        value = {"session_id": "claude-" + "3" * 24, "project": "test project", "kind": "approval",
                 "tool": "Bash", "detail": "CWD /tmp\nCommand\ngit status\nEnd", "preview": "git status"}
        request, result, _ = self.start_interaction(value)
        rid = self.wait_for_interaction(device)
        self.assertEqual(device.interactions.display_entries()[0]["remaining_ms"], 25000)
        clock.value += 18.5
        entry = device.interactions.display_entries()[0]
        self.assertEqual((entry["remaining_ms"], entry["preview"]), (6500, "git status"))
        clock.value += 6.5
        device.interactions.resolve_device_line(f"interaction {rid} allow".encode())
        self.assertEqual(device.interactions.display_entries(), [])
        request.join(2)
        self.assertEqual(result, [(204, None, b"")])

    def test_parallel_batch_cancels_only_its_own_pending_question(self):
        device = self.attach_interactive_device()
        sid, turn = "claude-" + "4" * 24, "1" * 24
        payload = {"session_id": sid, "project": "demo", "kind": "question", "turn_id": turn,
                   "tool_use_id": "2" * 24, "tool_input_id": "3" * 24, "questions": [{
                       "text": "Color?", "multi_select": False,
                       "options": [{"label": "Red"}, {"label": "Blue"}]}]}
        request, result, _ = self.start_interaction(payload)
        rid = self.wait_for_interaction(device)
        event = {"agent": "claude", "session_id": sid, "turn_id": turn}
        device.interactions.observe({**event, "hook_event_name": "Stop", "subagent": True})
        device.interactions.observe({**event, "hook_event_name": "PostToolBatch",
                                     "completed_tool_inputs": ["3" * 24], "completed_tool_uses": ["4" * 24]})
        self.assertEqual(device.interactions.display_entries()[0]["id"], rid)
        device.interactions.observe({**event, "hook_event_name": "PostToolBatch",
                                     "completed_tool_inputs": [], "completed_tool_uses": ["2" * 24]})
        request.join(2)
        self.assertEqual(result, [(204, None, b"")])
        self.assertFalse(device.interactions.display_entries())

    def test_late_signed_hook_does_not_reopen_a_completed_approval(self):
        device = self.attach_interactive_device()
        value = {"session_id": "claude-" + "3" * 24, "turn_id": "4" * 24, "tool_input_id": "5" * 24,
                 "project": "test project", "kind": "approval", "tool": "Bash", "detail": "git status"}
        event = {**value, "agent": "claude"}
        device.interactions.observe({**event, "hook_event_name": "PostToolBatch",
                                     "completed_tool_inputs": [value["tool_input_id"]]})
        request, result, _ = self.start_interaction(value)
        request.join(2)
        self.assertEqual(result, [(204, None, b"")])
        self.assertFalse(device.interactions.display_entries())
        device.interactions.observe({**event, "hook_event_name": "PreToolUse", "tool_use_id": "6" * 24})
        request, result, _ = self.start_interaction(value)
        self.wait_for_interaction(device)
        device.interactions.observe({**event, "hook_event_name": "Stop"})
        request.join(2)
        self.assertEqual(result, [(204, None, b"")])
        self.assertFalse(device.interactions.display_entries())

    def test_usb_disconnect_releases_a_waiting_hook(self):
        device = self.attach_interactive_device()
        request, result, _ = self.start_interaction({"session_id": "claude-" + "1" * 24, "project": "test project",
            "kind": "approval", "tool": "Bash", "detail": "CWD /tmp/project\n\necho example"})
        self.wait_for_interaction(device)
        device.close()
        request.join(2)
        self.assertEqual(result, [(204, None, b"")])
        self.assertFalse(device.interactions.display_entries())


class DeskUSBTests(unittest.TestCase):
    def test_snapshot_io_failure_does_not_prevent_startup_usb_or_shutdown(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "desk-live.json"
            env = {"CLAUDE_CONFIG_DIR": str(Path(tmp) / "claude"), "CODEX_HOME": str(Path(tmp) / "codex")}
            device = Mock(ready=True)
            # Ctrl+C on the first USB frame. Shutdown must send one last frame and close.
            device.publish.side_effect = [KeyboardInterrupt, None]
            with patch.dict(os.environ, env), patch("desk_bridge.DeskServer"), \
                 patch("desk_bridge.DeskDevice", return_value=device), \
                 patch("desk_bridge.AtomicJsonWriter.write", side_effect=OSError("disk full")) as write, \
                 patch("sys.stderr", new_callable=StringIO) as log, patch("sys.stdout", new_callable=StringIO):
                result = main(["--serial-port", "mock", "--snapshot", str(path), "--duration", "5"])
            self.assertEqual(result, 0)
            self.assertEqual([c.args[0] for c in write.call_args_list], [path, path, path])
            self.assertEqual([c.args[0] for c in device.publish.call_args_list],
                             [c.args[1] for c in write.call_args_list[1:]])
            self.assertEqual(len(log.getvalue().splitlines()), 1)
            device.close.assert_called_once()

    def device(self, status):
        device = DeskDevice("mock port")
        device.link = Mock()
        device.link.is_open = True
        device.link.read_all.return_value = status
        device.link.write.side_effect = len
        return device

    def test_boot_reports_are_not_counted_as_dropped_connections(self):
        device = self.device(b"DESK/1 PSRAM=1 LIVE=0 FILTER=online INTERACTION=1\n")
        snapshot = DeskStore().snapshot()
        with patch("desk_bridge.time.monotonic", return_value=10) as clock, patch("desk_bridge.time.sleep"):
            device.publish(snapshot)
            clock.return_value = 11
            device.publish(snapshot)
            self.assertEqual(device.diagnostics()["recoveries"], 0)
            self.assertEqual(device.diagnostics()["filter"], "online")
            self.assertFalse(device.interaction_ready())
            clock.return_value = 14
            device.publish(snapshot)
            self.assertEqual(device.diagnostics()["recoveries"], 1)
            device.link.read_all.return_value = b"DESK/1 PSRAM=1 INTERACTION=1\n"
            device.publish(snapshot)
            self.assertFalse(device.interaction_ready())
            device.close()
            self.assertFalse(device.recovering)

    def test_stale_panel_gets_small_frame_without_approvals_then_full_updates_resume(self):
        store = DeskStore()
        store.handle(sanitize_event({"session_id": "s", "hook_event_name": "PreToolUse", "tool_name": "Read",
                                     "tool_input": {"file_path": "long-name"*120}}))
        header = b"DESK/1 PSRAM=1 LIVE=%d INTERACTION=1 CAPACITY=30 MODEL_TOKEN_HISTORY=1\n"
        device = self.device(header % 1)
        def publish(live, tick):
            device.link.write.reset_mock()
            device.link.read_all.return_value = header % live
            with patch("desk_bridge.time.sleep"):
                device.publish(store.snapshot(tick))
            raw = b"".join(call.args[0] for call in device.link.write.call_args_list)
            return json.loads(raw.split(b"\n")[0])
        normal = publish(1, 100)
        self.assertIn("long-name", normal["sessions"][1]["detail"])
        self.assertTrue(device.interaction_ready())
        small = publish(0, 101)
        self.assertNotIn("interactions", small)
        self.assertFalse(device.interaction_ready())
        self.assertNotIn("token_history", small)
        self.assertLess(len(usb_json(small)), len(usb_json(normal)))
        self.assertEqual(small["sessions"][1]["detail"], "Tool: Read")
        for a, b in zip(normal["sessions"], small["sessions"]):
            for field in ("agent", "session_id", "state", "connected"):
                self.assertEqual(a[field], b[field])
        publish(0, 102)
        self.assertEqual(device.diagnostics()["recoveries"], 1)
        self.assertTrue(device.diagnostics()["recovering"])
        recovered = publish(1, 103)
        self.assertFalse(device.diagnostics()["recovering"])
        self.assertEqual(recovered["sessions"], normal["sessions"])
        self.assertTrue(device.interaction_ready())

    def test_large_snapshot_fits_and_keeps_full_detail_on_capable_device(self):
        store = DeskStore()
        for i in range(MAX_SESSIONS):
            store.handle({"agent": "codex", "session_id": f"codex-{i:024x}",
                          "hook_event_name": "PermissionRequest", "tool_name": "X" * 120,
                          "project": '"' * 127, "tool_preview": "\\" * PREVIEW_BYTES})
        snapshot = store.snapshot()
        history = snapshot["token_history"]
        history["models"] = [f"{i:02}" + "x" * 61 for i in range(32)]
        for day in history["days"]:
            day["tokens"] = [MAX_TOKEN_COUNT] * 32
        device = self.device(b"DESK/1 PSRAM=1 CAPACITY=30 MODEL_TOKEN_HISTORY=1\n")
        with patch("desk_bridge.time.sleep") as sleep:
            device.publish(snapshot)
        chunks = [call.args[0] for call in device.link.write.call_args_list[:-1]]
        self.assertGreater(len(chunks), 1)
        self.assertEqual(sleep.call_count, len(chunks) - 1)
        self.assertTrue(all(len(chunk) <= USB_CHUNK_BYTES for chunk in chunks))
        frame = b"".join(chunks)
        self.assertLessEqual(len(frame), USB_LINE_BYTES)
        self.assertEqual(json.loads(frame), snapshot)

    def test_30_claude_trails_reserve_space_for_complete_usb_approvals(self):
        store = DeskStore()
        for i in range(MAX_SESSIONS):
            for j in range(5):
                sid = f"claude-{i:024x}"
                store.handle({"agent": "claude", "session_id": sid,
                              "hook_event_name": "PreToolUse", "tool_name": "X" * 120,
                              "project": '"' * 127, "tool_preview": "\\" * PREVIEW_BYTES})
                store.session_names[sid] = '"' * 127
        snapshot = store.snapshot()
        self.assertLessEqual(len(usb_json(snapshot)) + 1, USB_LINE_BYTES)
        self.assertEqual(len(snapshot["sessions"][0]["detail"]), PREVIEW_BYTES)
        self.assertTrue(any(item.get("previous_tools") for item in snapshot["sessions"]))
        for session in snapshot["sessions"] + snapshot["overflow_sessions"]:
            session["changed_files"] = [f"{j}" + "\\" * 250 for j in range(5)]
            session["last_outcome"] = {"status": "failed", "duration_ms": 3823}
        history = snapshot["token_history"]
        history["models"] = [f"{i:02}" + "x" * 61 for i in range(32)]
        for day in history["days"]:
            day["tokens"] = [MAX_TOKEN_COUNT] * 32
        original = usb_json(snapshot)
        entries = [{"id": f"{i:032x}", "session_id": f"claude-{i:024x}", "project": "demo",
                    "kind": "approval", "tool": "Write", "detail": "\\" * PREVIEW_BYTES,
                    "remaining_ms": 22500} for i in range(8)]
        device = self.device(b"DESK/1 PSRAM=1 CAPACITY=30 MODEL_TOKEN_HISTORY=1 INTERACTION=1\n")
        with patch("desk_bridge.time.sleep"), patch.object(device.interactions, "display_entries", return_value=entries):
            device.publish(snapshot)
        frame = b"".join(call.args[0] for call in device.link.write.call_args_list).splitlines()[0]
        self.assertLessEqual(len(frame) + 1, USB_LINE_BYTES)
        sent = json.loads(frame)
        self.assertEqual(sent["interactions"], entries)
        self.assertEqual(len(sent["overflow_sessions"]), MAX_SESSIONS - CARD_COUNT)
        self.assertEqual(len(sent["sessions"][0]["detail"]), PREVIEW_BYTES)
        self.assertEqual(usb_json(snapshot), original)

    def test_legacy_device_receives_only_first_three(self):
        store = DeskStore()
        for i in range(CARD_COUNT + 1):
            store.handle({"agent": "codex", "session_id": f"codex-{i:024x}", "hook_event_name": "SessionStart"})
        snapshot = store.snapshot()
        device = self.device(b"DESK/1 PSRAM=1 LIVE=1 TOKEN_HISTORY=1\n")
        device.publish(snapshot)
        transmitted = json.loads(device.link.write.call_args_list[0].args[0])
        self.assertNotIn("overflow_sessions", transmitted)
        self.assertNotIn("token_history", transmitted)
        self.assertEqual(len(snapshot["token_history"]["days"]), 30)
        self.assertEqual(transmitted["sessions"], snapshot["sessions"])
        self.assertEqual(len(snapshot["overflow_sessions"]), 1)
        self.assertEqual(device.link.write.call_args.args[0], b"ping\n")

    def test_clock_probe_sends_host_time_and_local_offset(self):
        epoch_ms = 1767213000123
        snapshot = DeskStore().snapshot(epoch_ms - 1000)
        for offset_seconds in (20700, -12600):
            with self.subTest(offset_seconds=offset_seconds):
                utc = datetime.fromtimestamp(epoch_ms / 1000, timezone.utc)
                local = utc.astimezone(timezone(timedelta(seconds=offset_seconds)))
                device = self.device(b"DESK/1 PSRAM=1 CLOCK=1 CLOCK_SYNC=0\n")
                with patch("desk_bridge.time.time_ns", return_value=epoch_ms * 1000 * 1000), \
                     patch("desk_bridge.datetime") as bridge_datetime:
                    bridge_datetime.fromtimestamp.return_value.astimezone.return_value = local
                    device.publish(snapshot)
                bridge_datetime.fromtimestamp.assert_called_once_with(epoch_ms / 1000, timezone.utc)
                self.assertEqual(device.link.write.call_args.args[0],
                                 f"clock {epoch_ms} {offset_seconds}\nping\n".encode("ascii"))


if __name__ == "__main__":
    unittest.main()
