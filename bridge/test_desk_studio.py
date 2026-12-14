"""Isolated hook, status-line, lifecycle and USB tests for the optional views."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from unittest.mock import patch
import urllib.error
import urllib.request

from desk_bridge import (DeskServer, DeskStore, MAX_SESSIONS, USB_LINE_BYTES, install_user_hooks,
                         merge_hook_groups, settings, usb_json)
from desk_daily import DailyCompletions
from desk_hook import context_sample, opaque_id, sanitize_event
from desk_studio import SAMPLE_LIMIT, WORKER_LIMIT


class StudioTests(unittest.TestCase):
    def setUp(self):
        self.now = 2.0
        self.store = DeskStore(120, lambda: self.now)

    def send(self, name, sid="main", **fields):
        event = sanitize_event(dict(hook_event_name=name, session_id=sid, cwd="D:/work/desk", **fields))
        self.store.handle(event)
        return event

    def row(self):
        return self.store.snapshot()["sessions"][1]

    def sample(self, value, sid="main"):
        raw = {"session_id": sid, "transcript_path": "secret", "workspace": {"current_dir": "/private"},
               "context_window": {"used_percentage": value, "total_input_tokens": 1234567},
               "rate_limits": {"five_hour": {"used_percentage": 4}}}
        payload = context_sample(raw)
        self.assertEqual(set(payload), {"session_id", "used_percentage"})
        self.store.observe_context(payload)

    def test_team_is_scoped_to_parent_not_project_or_turn_totals(self):
        self.send("SubagentStart", agent_id="background")
        self.assertFalse(self.row()["connected"])
        self.send("UserPromptSubmit", prompt_id="p")
        self.send("PreToolUse", tool_name="Agent", tool_input={"prompt": "private"})
        before = self.row()
        event = self.send("SubagentStart", agent_id="child", agent_type="Explore", agent_transcript_path="secret")
        self.assertNotIn("child", str(event))
        self.assertNotIn("secret", str(event))
        self.send("SubagentStart", agent_id="other", agent_type="/private path")
        self.send("SubagentStop", agent_id="orphan")
        self.send("SubagentStart", agent_id="child", agent_type="duplicate")
        self.send("UserPromptSubmit", "other-session")
        self.send("PreToolUse", "other-session", agent_id="child", tool_name="Read")
        self.assertNotIn("workers", self.store.snapshot()["sessions"][2])
        self.send("PreToolUse", agent_id="child", tool_use_id="read", tool_name="Bash",
                  tool_input={"command": "curl --token SECRET_NEVER_STORE https://example.test"})
        self.now += 7
        row = self.row()
        for field in ("detail", "last_tool", "state", "tool_count"):
            self.assertEqual(row.get(field), before.get(field))
        self.assertNotIn("SECRET", json.dumps(row))
        a, b = row["workers"]
        self.assertEqual((a["role"], a["tool"], a["state"], a["elapsed_seconds"]),
                         ("Explore", "Bash", "working", 7))
        self.assertEqual(b["role"], "Agent")
        self.send("PostToolUseFailure", agent_id="child", tool_use_id="late", tool_name="Bash")
        self.assertEqual(self.row()["workers"][0]["state"], "working")
        self.send("PostToolUseFailure", agent_id="child", tool_use_id="read", tool_name="Bash")
        self.assertEqual(self.row()["workers"][0]["state"], "error")
        self.send("Stop", agent_id="child", prompt_id="p")
        self.assertNotIn("last_completed_ms", self.row())
        self.send("SubagentStop", agent_id="child", last_assistant_message="SECRET")
        self.now += 11
        self.assertEqual(self.row()["workers"][-1]["elapsed_seconds"], 7)
        self.send("UserPromptSubmit", prompt_id="p2")
        self.assertEqual(len(self.row()["workers"]), 1)
        self.send("SessionEnd")
        self.assertNotIn("workers", self.row())
        self.send("SubagentStart", agent_id="late")
        self.assertFalse(self.row()["connected"])

    def test_post_only_worker_does_not_reuse_a_previous_tools_path(self):
        self.send("UserPromptSubmit", prompt_id="p")
        self.send("SubagentStart", agent_id="child", agent_type="Explore")
        self.send("PostToolUse", agent_id="child", tool_use_id="one", tool_name="Read",
                  tool_input={"file_path": "file.txt"})
        self.assertEqual(self.row()["workers"][0]["preview"], "file.txt")
        self.send("PostToolUse", agent_id="child", tool_use_id="two", tool_name="Glob",
                  tool_input={"pattern": "PRIVATE"})
        member = self.row()["workers"][0]
        self.assertEqual((member["tool"], member["preview"]), ("Glob", ""))

    def test_background_return_survives_auto_prompt_and_preserves_completion_stamp(self):
        self.send("UserPromptSubmit", prompt_id="p")
        self.send("SubagentStart", agent_id="explore", agent_type="Explore")
        self.send("Stop", prompt_id="p")
        last = self.row()["last_completed_ms"]
        self.send("SubagentStop", agent_id="explore")
        self.send("UserPromptSubmit", prompt_id="auto")
        self.assertEqual(self.row()["workers"][0]["state"], "done")
        self.now += 20
        self.send("UserPromptSubmit", prompt_id="new")
        self.assertNotIn("workers", self.row())
        self.send("SessionEnd")
        self.assertEqual(last, self.row()["last_completed_ms"])

    def test_team_limit_child_question_and_timeout(self):
        self.send("UserPromptSubmit")
        for i in range(WORKER_LIMIT + 3):
            self.send("SubagentStart", agent_id=f"w{i}")
        self.assertEqual(len(self.row()["workers"]), WORKER_LIMIT)
        self.send("PreToolUse", agent_id="w0", tool_name="AskUserQuestion")
        self.assertEqual(self.row()["state"], "waiting")
        self.send("PostToolUse", agent_id="w0", tool_name="AskUserQuestion")
        self.assertEqual(self.row()["state"], "thinking")
        self.send("SubagentStop", agent_id="w0")
        self.send("SubagentStart", agent_id="new", agent_type="Plan")
        self.assertEqual(self.row()["workers"][-1]["role"], "Plan")
        self.now += 121
        self.assertNotIn("workers", self.row())

    def test_context_cold_start_compaction_and_clear(self):
        self.sample(0)
        self.assertFalse(self.row()["connected"])
        self.send("SessionStart", source="startup")
        self.assertEqual(self.row()["context"]["samples"], [0])
        self.sample(37.5)
        self.sample(38)
        self.sample(82)
        self.send("PreCompact")
        self.assertTrue(self.row()["context"]["compacting"])
        self.sample(19)
        self.send("PostCompact")
        self.send("SessionStart", source="compact")
        self.sample(25)
        self.assertEqual(self.row()["context"], {"samples": [0, 38, 82, 19, 25], "before": 82,
                                                 "after": 19, "compacting": False})
        self.send("PreCompact")
        self.send("PostCompact")
        self.assertNotIn("after", self.row()["context"])
        self.sample(3)
        self.assertEqual(self.row()["context"]["after"], 3)
        for n in range(21):
            self.sample(n)
        self.assertEqual(self.row()["context"]["samples"], list(range(21-SAMPLE_LIMIT, 21)))
        self.send("SessionStart", source="clear")
        self.assertNotIn("context", self.row())

    def test_unavailable_invalid_early_and_expired_context(self):
        for number in (None, False, True, "88", -1, 101, [], {}, float("inf"), float("nan")):
            with self.assertRaises(ValueError):
                self.sample(number)
        self.sample(67)
        self.now += 11
        self.send("UserPromptSubmit")
        self.assertNotIn("context", self.row())
        self.sample(100)
        self.assertEqual(self.row()["context"]["samples"], [100])
        self.now += 121
        self.sample(5)
        self.assertFalse(self.row()["connected"])
        self.assertNotIn("context", self.row())

    def test_existing_custom_line_kept_and_managed_line_updated_with_port(self):
        line = {"type": "command", "command": "my-status --labels --context", "padding": 2}
        for original in (line, None, {}, "custom"):
            current = {"statusLine": original}
            self.assertTrue(merge_hook_groups(current, settings(), "unused"))
            self.assertEqual(current["statusLine"], original)
            self.assertFalse(merge_hook_groups(current, settings(), "unused"))
        with tempfile.TemporaryDirectory() as tmp, patch.dict(os.environ, {"CLAUDE_CONFIG_DIR": tmp}):
            (path,) = install_user_hooks(14568, claude_only=True)
            previous = json.loads(path.read_bytes())
            self.assertEqual(previous, settings(14568))
            self.assertIn("SubagentStart", previous["hooks"])
            self.assertIn("SubagentStop", previous["hooks"])
            install_user_hooks(14569, claude_only=True)
            self.assertEqual(json.loads(path.read_bytes()), settings(14569))

    def test_ledger_migrates_to_totals_without_session_response(self):
        now = time.time_ns() // 1000000
        key = opaque_id("token-key")
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "daily.json"
            path.write_text(json.dumps({"tokens": {key: [now, [10, 20, 30, 40], "claude"]}}))
            daily = DailyCompletions(path)
            self.assertTrue(daily.dirty)
            self.assertEqual(daily.tokens[key][1], (100,))
            daily.add_token_usage(key, now, (0, 0, 0, 20), "claude", now)
            self.assertEqual(daily.tokens[key][1], (100,))
            daily.add_token_usage(key, now, (10, 20, 30, 50), "claude", now)
            self.assertEqual(daily.tokens[key][1], (110,))

    @unittest.skipUnless(shutil.which("node"), "Node.js needed for custom status lines")
    def test_custom_node_statusline_silent_forward_and_offline(self):
        self.send("UserPromptSubmit", sid="测试-main")
        server = DeskServer(("127.0.0.1", 0), self.store)
        t = threading.Thread(target=server.serve_forever, daemon=True)
        t.start()
        script = """
          const send = require('./agent-desk-context.cjs')
          const data = JSON.parse(require('node:fs').readFileSync(0, 'utf8'))
          send(data, Number(process.argv[1])).then(ok => {
            if (ok !== (process.argv[2] === 'yes')) process.exitCode = 1
          })
          process.stdout.write('custom status')
        """

        def run(value, expected, esm=False):
            data = {"session_id": "测试-main", "context_window": {"used_percentage": value},
                    "cwd": "PRIVATE", "transcript_path": "PRIVATE"}
            command = ["node", "-e", script]
            if esm:
                command = ["node", "--input-type=module", "-e", """
                    import send from './agent-desk-context.cjs'
                    import { readFileSync } from 'node:fs'
                    const data = JSON.parse(readFileSync(0, 'utf8'))
                    process.stdout.write('custom status')
                    if (await send(data, Number(process.argv[1])) !== (process.argv[2] === 'yes'))
                      process.exitCode = 1
                """]
            result = subprocess.run([*command, str(server.server_port), "yes" if expected else "no"],
                                    cwd=Path(__file__).parent, input=json.dumps(data).encode(), timeout=5,
                                    capture_output=True)
            self.assertEqual((result.returncode, result.stdout, result.stderr), (0, b"custom status", b""))

        try:
            with patch.object(self.store, "observe_context", wraps=self.store.observe_context) as observe:
                for value in (0, 44.5, 100):
                    run(value, True)
                    observe.assert_called_with({"session_id": "claude-" + opaque_id("测试-main"),
                                                "used_percentage": int(value + .5)})
                for value in (None, "99", True, -1, 101):
                    run(value, False)
                run(67, True, esm=True)
                self.assertEqual(observe.call_count, 4)
            self.assertEqual(self.row()["context"]["samples"], [0, 45, 100, 67])
        finally:
            server.shutdown()
            server.server_close()
            t.join()
        run(70, False)
        run(70, False, esm=True)

    def test_context_helper_process_and_endpoint(self):
        self.send("UserPromptSubmit")
        server = DeskServer(("127.0.0.1", 0), self.store)
        t = threading.Thread(target=server.serve_forever, daemon=True)
        t.start()
        try:
            for mode, percent, result in [("--context", 50.4, b"Context 50%"),
                                          ("--context-only", 77, b""), ("--context", None, b"")]:
                cmd = [sys.executable, str(Path(__file__).with_name("desk_hook.py")),
                       "--port", str(server.server_port), mode]
                body = {"session_id": "main", "context_window": {"used_percentage": percent,
                        "current_usage": {"input_tokens": 123456}}, "secret": "PRIVATE"}
                reply = subprocess.run(cmd, input=json.dumps(body).encode(), capture_output=True, timeout=5)
                self.assertEqual((reply.returncode, reply.stdout.strip(), reply.stderr), (0, result, b""))
            self.assertEqual(self.row()["context"]["samples"], [50, 77])
            self.assertNotIn("PRIVATE", str(self.row()))
            url = f"http://127.0.0.1:{server.server_port}/context"
            opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
            for data in (b'{}', b'x' * 4097, b'{"session_id":"main","used_percentage":65}'):
                with self.assertRaises(urllib.error.HTTPError) as exc:
                    opener.open(url, data, timeout=2)
                self.assertEqual(exc.exception.code, 400)
        finally:
            server.shutdown()
            server.server_close()
            t.join()

    def test_usb_limit_with_busy_teams(self):
        for i in range(MAX_SESSIONS):
            sid = f"session-{i}"
            self.send("UserPromptSubmit", sid)
            self.sample(64, sid)
            for j in range(WORKER_LIMIT):
                self.send("SubagentStart", sid, agent_id=f"w{j}", agent_type="Explore")
                self.send("PreToolUse", sid, agent_id=f"w{j}", tool_name="Read",
                          tool_input={"file_path": "界" * 130})
            self.send("PreToolUse", sid, tool_name="Read", tool_input={"file_path": "a" * 3000})
        snapshot = self.store.snapshot()
        self.assertLessEqual(len(usb_json(snapshot)) + 1, USB_LINE_BYTES)
        rows = snapshot["sessions"] + snapshot["overflow_sessions"]
        self.assertTrue(all("context" in row and row["last_tool"] == "Read" for row in rows))
        self.assertTrue(any("workers" in row for row in rows))
        self.assertTrue(all(len(s["studio"].members) == WORKER_LIMIT for s in self.store.slots))


if __name__ == "__main__":
    unittest.main()
