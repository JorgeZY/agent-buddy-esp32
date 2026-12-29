"""The local plugin channel and lightweight Session state need no TeamHub or serial port."""
from concurrent.futures import ThreadPoolExecutor
import http.client
import json
import os
from pathlib import Path
import secrets
import tempfile
import threading
import time
import unittest
from unittest.mock import Mock, patch

from desk_bridge import DeskServer, DeskStore, main
from desk_hook import sanitize_event
from desk_interaction import DeskInteractions, interaction_mac
from desk_session import SESSION_PATH, owner_alive


class SessionTest(unittest.TestCase):
    def setUp(self):
        self.now = 20.0
        self.store = DeskStore(120, clock=lambda: self.now, history_ready=False)
        self.device = Mock(interactions=DeskInteractions())
        self.device.interaction_ready.return_value = True
        self.server = self.enterContext(DeskServer(("127.0.0.1", 0), self.store, self.device))
        self.server.interaction_key = secrets.token_bytes(32)
        self.server.plugin_ready = True
        self.base = {"session_id": "claude-" + "a" * 24, "pid": os.getpid(), "turn_id": "b" * 24}
        self.tool = {"tool_name": "Bash", "tool_input_id": "c" * 24}
        self.open = True

    def event(self, name, **kwargs):
        event = {**self.base, "project": "sample", "hook_event_name": name,
                 "created": time.time_ns() // 1000, **kwargs}
        return self.send(event)

    def send(self, event):
        return self.server.sessions.exchange(secrets.token_hex(16), {"at": int(time.time()), **event},
                                             lambda: self.open)

    def state(self):
        return next(row["state"] for row in self.store.snapshot()["sessions"]
                    if row["session_id"] == self.base["session_id"])

    def test_no_user_text_or_transcript_fields_and_only_local_lifecycle(self):
        self.event("SessionStart")
        self.assertEqual(self.state(), "idle")
        self.event("UserPromptSubmit")
        for unknown in ({"prompt": "private"}, {"transcript_path": "private"},
                        {"last_assistant_message": "private"}, {"tool_response": "private"},
                        {"project": "c:/private"}, {"session_id": "real sid"}):
            with self.assertRaises(ValueError):
                self.event("UserPromptSubmit", **unknown)
        for disabled in ("SubagentStart", "Notification", "PreCompact", "PostCompact", "SubagentStop"):
            with self.assertRaises(ValueError):
                self.event(disabled)
        self.event("PreToolUse", **self.tool)
        self.assertEqual(self.state(), "working")
        self.event("PostToolUseFailure", **self.tool)
        self.assertEqual(self.state(), "thinking")
        self.event("StopFailure")
        self.assertEqual(self.state(), "error")
        self.assertNotIn("private", json.dumps(self.store.snapshot()))
        self.assertNotIn("daily_tokens", self.store.snapshot())

    def test_quiet_owner_liveness_and_explicit_end(self):
        self.assertTrue(owner_alive(os.getpid(), time.time_ns() // 1000))
        self.assertFalse(owner_alive(0, 1))
        if os.name == "nt":
            self.assertFalse(owner_alive(os.getpid(), 1))
        self.event("UserPromptSubmit")
        self.now += 121
        self.assertEqual(self.state(), "thinking")
        self.now += 121
        with patch("desk_bridge.owner_alive", return_value=False):
            self.assertEqual(self.state(), "offline")
        self.event("SessionStart", source="resume")
        self.event("SessionEnd")
        self.now += 121
        self.assertEqual(self.state(), "offline")

    def test_event_after_closed_session_and_delay_across_turns(self):
        self.event("SessionStart")
        started = time.time_ns() // 1000 - 200000
        self.event("UserPromptSubmit")
        self.event("Stop", created=started)
        self.assertEqual(self.state(), "thinking")
        self.event("Stop")
        self.assertFalse(self.event("PermissionRequest", created=started, **self.tool))
        self.assertEqual(self.state(), "done")
        self.event("SessionEnd")
        self.assertFalse(self.event("PermissionRequest", **self.tool))
        self.assertEqual(self.state(), "offline")
        self.event("SessionStart", source="resume")
        self.assertEqual(self.state(), "idle")

    def test_old_end_in_new_process_cannot_invalidate_current_decision(self):
        self.event("UserPromptSubmit")
        self.event("Stop")
        second = "d" * 24
        self.event("UserPromptSubmit", turn_id=second)
        self.event("SessionEnd")
        self.assertEqual(self.state(), "thinking")
        self.assertIn("ticket", self.event("PermissionRequest", turn_id=second, **self.tool))

    def test_no_legacy_status_after_takeover_and_no_codex_changes(self):
        self.event("SessionStart")
        self.server.observe_hook(sanitize_event({"session_id": "other", "hook_event_name": "SessionStart"}))
        self.assertEqual(self.store.session_ids("claude"), {self.base["session_id"]})
        self.server.observe_hook(sanitize_event({"session_id": "codex", "hook_event_name": "SessionStart"}, "codex"))
        self.assertEqual(len(self.store.session_ids("codex")), 1)

    def test_missing_device_handoff_stale_ticket_or_stale_request_never_decide(self):
        self.device.interaction_ready.return_value = False
        self.assertEqual(self.event("PermissionRequest", **self.tool), {})
        self.device.interaction_ready.return_value = True
        offer = self.event("PermissionRequest", **self.tool)
        self.assertIn("ticket", offer)
        self.event("Stop")
        data = {**offer, "cwd": "C:/test", "tool_input": {"command": "echo safe"}}
        self.assertEqual(self.send(data), {})
        self.assertEqual(self.send(data), {})
        self.assertFalse(self.device.interactions.display_entries())
        with self.assertRaises(ValueError):
            self.send({"at": int(time.time()) - 25})

    def test_disconnected_terminal_cannot_approve_and_ticket_cannot_be_replayed(self):
        self.event("UserPromptSubmit")
        offer = self.event("PermissionRequest", **self.tool)
        data = {**offer, "cwd": "C:/test", "tool_input": {"command": "echo safe"}}
        with ThreadPoolExecutor(1) as pool:
            result = pool.submit(self.send, data)
            deadline = time.monotonic() + 2
            while not (rows := self.device.interactions.display_entries()) and time.monotonic() < deadline:
                time.sleep(.01)
            self.assertTrue(rows)
            self.assertEqual(self.send(data), {})
            self.open = False
            self.device.interactions.resolve_device_line(f"interaction {rows[0]['id']} allow".encode())
            self.assertEqual(result.result(1), {})
        self.assertFalse(self.device.interactions.display_entries())

    def test_disconnect_before_detail_invalidates_device_challenge(self):
        self.event("UserPromptSubmit")
        offer = self.event("PermissionRequest", **self.tool)
        self.assertIn("ticket", offer)
        self.device.interactions.disconnect()
        response = self.send({**offer, "cwd": "C:/test", "tool_input": {"command": "echo safe"}})
        self.assertEqual(response, {})
        self.assertFalse(self.device.interactions.display_entries())

    def test_signed_origin_scope_nonce_and_response(self):
        thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        thread.start()
        self.addCleanup(thread.join, 3)
        self.addCleanup(self.server.shutdown)
        nonce = secrets.token_hex(16)
        raw = json.dumps({**self.base, "hook_event_name": "SessionStart", "at": int(time.time()),
                          "created": time.time_ns() // 1000}).encode()
        def post(scope, extra=None):
            conn = http.client.HTTPConnection("127.0.0.1", self.server.server_port, timeout=3)
            headers = {"X-Agent-Desk-Nonce": nonce, "X-Agent-Desk-MAC": interaction_mac(
                self.server.interaction_key, scope, nonce, raw), **(extra or {})}
            conn.request("POST", SESSION_PATH, raw, headers=headers)
            res = conn.getresponse()
            reply = res.read()
            conn.close()
            if res.status == 200:
                self.assertEqual(res.headers["X-Agent-Desk-MAC"], interaction_mac(
                    self.server.interaction_key, "claude-result", nonce, reply))
            return res.status
        self.assertEqual(post("team-request"), 403)
        self.assertEqual(post("request"), 403)
        self.assertEqual(post("claude-request", {"Origin": "http://example.org"}), 403)
        self.assertEqual(post("claude-request"), 200)
        self.assertEqual(post("claude-request"), 400)


class RuntimeTests(unittest.TestCase):
    def test_start_never_installs_and_only_opt_in_reads_history(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            config = root / "private"
            env = {"CLAUDE_CONFIG_DIR": str(config), "TEAM_HUB_HOME": str(root / "team")}
            for history in (False, True):
                with (patch.dict(os.environ, env), patch("desk_bridge.follow_completions") as scan,
                      patch("desk_bridge.follow_session_names") as names, patch("desk_bridge.DeskServer") as server,
                      patch("desk_bridge.PersonalDesk.follow"), patch("desk_bridge.time.sleep")):
                    proc = Mock(returncode=0)
                    proc.poll.return_value = 0
                    args = ["--snapshot", str(root / "live.json"), "--simulator", __file__]
                    if history:
                        args.append("--claude-history")
                    with patch("desk_bridge.subprocess.Popen", return_value=proc):
                        self.assertEqual(main(args), 0)
                    self.assertEqual(scan.called, history)
                    self.assertEqual(names.called, history)
                    self.assertEqual(server.return_value.claude_history, history)
                    self.assertFalse((config / "settings.json").exists())
                    self.assertFalse((config / "projects").exists())
                    self.assertFalse(list(config.glob(".agent-desk-*.key")))
