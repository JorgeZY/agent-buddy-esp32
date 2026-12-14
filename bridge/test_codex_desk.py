import json
from io import StringIO
import os
from pathlib import Path
from tempfile import TemporaryDirectory
import time
import unittest
from unittest.mock import patch

from codex_desk import (ACTIVE_STALE_AFTER, CodexFollower, CodexSessionNames, CodexStatus, DISCOVERY_MAX_AGE,
                        PUBLISH_INTERVAL, RolloutTail, discover_rollouts, follow)
from desk_bridge import DeskStore
from desk_hook import opaque_id, sanitize_event


CHAT = "11111111-2222-4333-8444-555555555555"
SECOND_CHAT = "22222222-2222-4333-8444-555555555555"
META = {"type": "session_meta", "payload": {"id": CHAT, "cwd": r"E:\private\agent-buddy-esp32"}}


def record(kind, subtype, **fields):
    return {"type": kind, "payload": {"type": subtype, **fields}}


def metadata(chat, source):
    return {"type": "session_meta", "payload": {**META["payload"], "id": chat, "source": source}}


def write_records(path, records, mode="w"):
    with path.open(mode, encoding="utf-8") as stream:
        for item in records:
            stream.write(json.dumps(item) + "\n")


class CodexDeskTests(unittest.TestCase):
    def test_context_samples_compaction_and_invalid_rollout_fields(self):
        status = CodexStatus(CHAT)
        status.read(META)
        store = DeskStore()

        def usage(used, window=1000):
            status.read(record("event_msg", "token_count", info={
                "total_token_usage": {"total_tokens": 9999999},
                "last_token_usage": {"total_tokens": used, "private": "secret"},
                "model_context_window": window}))

        for bad in (True, -1, 2.1, None, "80"):
            usage(bad)
            usage(0, bad)
        usage(1, 0)
        self.assertIsNone(status.context.snapshot())
        for percent in range(40):
            usage(percent * 10)
        usage(955)
        usage(956)
        status.read({"type": "compacted", "payload": {"message": "private summary"}})
        usage(145)
        event = status.hook(*status.view())
        self.assertNotIn("private", json.dumps(event))
        self.assertNotIn("9999999", json.dumps(event))
        store.handle(event)
        expected = {"samples": [*range(30, 40), 96, 15], "compacting": False, "before": 96, "after": 15}
        self.assertEqual(store.snapshot()["sessions"][0]["context"], expected)
        for invalid in (None, {"samples": [True]}, {"samples": [-1]}, {"samples": [101]},
                        {"samples": [1] * 13}, {"samples": [1], "before": {"secret": 1}}):
            store.handle({**event, "context": invalid})
            self.assertEqual(store.snapshot()["sessions"][0]["context"], expected)
        usage(1500)
        usage(0)
        self.assertEqual(status.context.snapshot()["samples"][-2:], [100, 0])

    def test_context_only_update_preserves_timer_approval_and_session(self):
        with TemporaryDirectory() as temp, patch("sys.stdout", new=StringIO()):
            path = Path(temp) / "rollout.jsonl"
            write_records(path, [META, record("event_msg", "task_started", turn_id="turn-a")])
            tick = 100.0
            store = DeskStore(clock=lambda: tick)
            follower = CodexFollower(path, CHAT)

            def publish(event):
                store.handle(event)
                return True

            follower.poll(publish)
            for value in (0, 91):
                tick += 3
                write_records(path, [record("event_msg", "token_count", info={
                    "last_token_usage": {"total_tokens": value}, "model_context_window": 100})], "a")
                follower.poll(publish)
                card = store.snapshot()["sessions"][0]
                self.assertEqual(card["context"]["samples"][-1], value)
                self.assertEqual(card["elapsed_seconds"], tick - 100)
                if not value:
                    publish(sanitize_event({"hook_event_name": "PermissionRequest", "session_id": CHAT,
                                            "turn_id": "turn-a", "cwd": META["payload"]["cwd"],
                                            "tool_name": "Bash"}, "codex", native_codex=True))
            self.assertEqual(card["state"], "waiting")
            self.assertEqual(card["context"]["samples"], [0, 91])
            follower.disconnect(publish)
            self.assertNotIn("context", store.snapshot()["sessions"][0])

    def test_session_names_follow_latest_complete_index_record(self):
        with TemporaryDirectory() as temp:
            root = Path(temp)
            names = CodexSessionNames(root / "sessions")
            index = root / "session_index.jsonl"
            key = "codex-" + opaque_id(CHAT)
            self.assertEqual(names.poll(), {})

            write_records(index, [{"id": CHAT, "thread_name": "  优化 A/B  "},
                                  {"id": CHAT, "thread_name": " \t "},
                                  {"id": CHAT, "thread_name": "\ud800"},
                                  {"id": SECOND_CHAT, "thread_name": False, "prompt": "private"}])
            with index.open("a", encoding="utf-8") as stream:
                stream.write(json.dumps({"id": CHAT, "thread_name": "Renamed"}))
            snapshot = names.poll()
            self.assertEqual(snapshot, {key: "优化 A/B"})
            self.assertIs(names.poll(), snapshot)

            with index.open("a", encoding="utf-8") as stream:
                stream.write("\n")
            with patch.object(Path, "open", side_effect=PermissionError):
                self.assertEqual(names.poll(), snapshot)
            self.assertEqual(names.poll(), {key: "Renamed"})

            replacement = root / "replacement.jsonl"
            write_records(replacement, [{"id": SECOND_CHAT.upper(), "thread_name": "字" * 100}])
            replacement.replace(index)
            self.assertEqual(names.poll(), {"codex-" + opaque_id(SECOND_CHAT): "字" * 42})
            index.unlink()
            self.assertEqual(names.poll(), {})

    def test_native_approval_survives_rollout_refresh_and_other_tool_results(self):
        with TemporaryDirectory() as temp:
            path = Path(temp) / "rollout.jsonl"
            write_records(path, [META, record("event_msg", "task_started", turn_id="turn-a"),
                                 record("response_item", "function_call", name="exec_command",
                                        call_id="command", arguments='{"cmd":"Get-Location"}')])
            tick = 100.0
            store = DeskStore(clock=lambda: tick)
            follower = CodexFollower(path, CHAT)

            def publish(event):
                store.handle(event)
                return True

            def notice(name, command):
                return sanitize_event({"hook_event_name": name, "session_id": CHAT, "turn_id": "turn-a",
                                       "cwd": META["payload"]["cwd"], "tool_name": "Bash",
                                       "tool_input": {"command": command}}, "codex", native_codex=True)

            def active_card():
                return store.snapshot()["sessions"][0]

            publish(notice("PermissionRequest", "Get-Location"))
            with (patch("codex_desk.time.monotonic", side_effect=lambda: tick),
                  patch("sys.stdout", new=StringIO())):
                follower.poll(publish)
                tick += PUBLISH_INTERVAL + 1
                follower.poll(publish)
            self.assertEqual((active_card()["state"], active_card()["detail"], active_card()["elapsed_seconds"]),
                             ("waiting", "Get-Location", PUBLISH_INTERVAL + 1))

            publish(notice("PermissionRequest", "Get-Date"))
            publish(notice("PostToolUse", "Get-ChildItem"))
            self.assertEqual((active_card()["state"], active_card()["detail"]), ("waiting", "Get-Date"))
            publish(notice("PostToolUse", "Get-Date"))
            self.assertEqual((active_card()["state"], active_card()["detail"]), ("waiting", "Get-Location"))
            write_records(path, [record("response_item", "function_call_output", call_id="command")], "a")
            with patch("sys.stdout", new=StringIO()):
                follower.poll(publish)
            self.assertEqual((active_card()["state"], active_card()["detail"]), ("thinking", "Get-Location"))

    def test_discovery_selects_recent_interactive_rollouts_and_sees_new_sessions(self):
        with TemporaryDirectory() as temp:
            sessions = Path(temp) / "sessions"
            now = time.time()

            def create(day, chat, source, age):
                path = sessions / "2026" / "11" / day / f"rollout-2026-11-{day}T12-00-00-{chat}.jsonl"
                path.parent.mkdir(parents=True, exist_ok=True)
                write_records(path, [metadata(chat, source)])
                os.utime(path, (now - age, now - age))
                return path

            create("21", CHAT, "vscode", 120)
            first = create("22", CHAT, "vscode", 60)
            create("22", "33333333-2222-4333-8444-555555555555", "cli", DISCOVERY_MAX_AGE + 1)
            create("22", "44444444-2222-4333-8444-555555555555", {"subagent": "review"}, 1)
            create("22", "55555555-2222-4333-8444-555555555555", "exec", 1)
            self.assertEqual(discover_rollouts(sessions, now), {CHAT: first})

            second = create("22", SECOND_CHAT, "cli", 1)
            self.assertEqual(discover_rollouts(sessions, now), {CHAT: first, SECOND_CHAT: second})

    def test_followers_keep_same_project_turns_and_timers_separate(self):
        with TemporaryDirectory() as temp:
            first = Path(temp) / "first.jsonl"
            second = Path(temp) / "second.jsonl"
            shared_turn = record("event_msg", "task_started", turn_id="turn-a")
            write_records(first, [metadata(CHAT, "vscode"), shared_turn])
            write_records(second, [metadata(SECOND_CHAT, "cli"), shared_turn,
                                   record("response_item", "function_call", name="exec_command",
                                          call_id="command", arguments='{"cmd":"Get-Location"}')])
            followers = CodexFollower(first, CHAT), CodexFollower(second, SECOND_CHAT)
            tick = 100.0
            bank = DeskStore(clock=lambda: tick)

            def publish(event):
                bank.handle(event)
                return True

            with (patch("codex_desk.time.monotonic", side_effect=lambda: tick),
                  patch("sys.stdout", new=StringIO())):
                followers[0].poll(publish)
                tick = 103.0
                followers[1].poll(publish)
                tick = 107.0
                write_records(first, [record("event_msg", "task_complete", turn_id="turn-a")], "a")
                followers[0].poll(publish)
                followers[1].poll(publish)
                tick = 112.0
                finished, running = bank.snapshot()["sessions"][:2]

            self.assertNotEqual(finished["session_id"], running["session_id"])
            self.assertEqual(finished["project"], running["project"])
            self.assertEqual((finished["state"], finished["elapsed_seconds"]), ("done", 7))
            self.assertEqual((running["state"], running["elapsed_seconds"]), ("working", 9))
            self.assertIn("Get-Location", running["detail"])

    def test_projects_real_turn_lifecycle_into_bridge(self):
        status = CodexStatus(CHAT)
        bank = DeskStore()
        status.read(META)
        status.read(record("event_msg", "task_started", turn_id="turn-a"))
        status.read(record("response_item", "function_call", call_id="tool-1",
                           name="exec_command", arguments="private shell arguments"))
        status.read(record("response_item", "custom_tool_call", call_id="tool-2",
                           name="private tool schema name", input="private input"))
        event = status.hook(*status.view())
        data = json.dumps(event)
        self.assertNotIn("private", data)
        self.assertNotIn(CHAT, data)
        self.assertEqual(event["project"], "agent-buddy-esp32")
        bank.handle(event)
        self.assertEqual(bank.snapshot()["sessions"][0]["state"], "working")
        self.assertEqual(status.view(stale=True), ("SessionStale", "Tool"))
        status.read(record("response_item", "custom_tool_call_output", call_id="tool-2",
                           output="private command output"))
        self.assertEqual(status.view(), ("PreToolUse", "PowerShell"))
        status.read(record("response_item", "function_call_output", call_id="tool-1"))
        bank.handle(status.hook(*status.view()))
        self.assertEqual(bank.snapshot()["sessions"][0]["state"], "thinking")
        status.read(record("event_msg", "task_complete", turn_id="different-turn"))
        self.assertTrue(status.active)
        status.read(record("event_msg", "task_complete", turn_id="turn-a",
                           last_agent_message="private reply text"))
        bank.handle(status.hook(*status.view()))
        self.assertFalse(status.active)
        self.assertEqual(bank.snapshot()["sessions"][0]["state"], "done")
        self.assertEqual(status.view(stale=True), ("Stop", "Tool"))

    def test_stale_active_rollout_still_gets_a_card(self):
        with TemporaryDirectory() as temp:
            path = Path(temp) / "rollout.jsonl"
            write_records(path, [META, record("event_msg", "task_started", turn_id="turn-a")])
            old = time.time() - ACTIVE_STALE_AFTER - 1
            os.utime(path, (old, old))
            follower = CodexFollower(path, CHAT)
            store = DeskStore()

            def publish(event):
                store.handle(event)
                return True

            with patch("sys.stdout", new=StringIO()):
                follower.poll(publish)
                stale = store.snapshot()["sessions"][0]
                self.assertEqual((stale["project"], stale["state"], stale["action"]),
                                 ("agent-buddy-esp32", "offline", "实时状态未知"))
                self.assertIsNone(stale["elapsed_seconds"])
                write_records(path, [record("event_msg", "task_started", turn_id="turn-b")], "a")
                follower.poll(publish)
                resumed = store.snapshot()["sessions"][0]
                self.assertEqual(resumed["session_id"], stale["session_id"])
                self.assertEqual((resumed["state"], resumed["elapsed_seconds"]), ("thinking", 0))

    def test_tail_retains_partial_line_and_reopens_replaced_file(self):
        with TemporaryDirectory() as temp:
            source = Path(temp) / "rollout.jsonl"
            start = record("event_msg", "task_started", turn_id="turn-a")
            source.write_bytes(json.dumps(META).encode() + b"\n" + json.dumps(start).encode())
            tail = RolloutTail(source, CHAT)
            self.assertTrue(tail.poll())
            self.assertEqual(tail.status.view()[0], "SessionStart")
            self.assertFalse(tail.poll())
            with source.open("ab") as stream:
                stream.write(b"\n")
            self.assertTrue(tail.poll())
            self.assertEqual(tail.status.view()[0], "UserPromptSubmit")
            replacement = Path(temp) / "replacement.jsonl"
            replacement.write_bytes(json.dumps(META).encode() + b"\n")
            replacement.replace(source)
            self.assertTrue(tail.poll())
            self.assertEqual(tail.status.view()[0], "SessionStart")

    def test_refuses_to_publish_other_threads(self):
        status = CodexStatus(CHAT)
        wrong = {"type": "session_meta", "payload": {"id": "another-chat", "cwd": "private"}}
        with self.assertRaises(ValueError):
            status.read(wrong)

    def test_projects_literal_commands_and_ignores_other_tool_input(self):
        status = CodexStatus(CHAT)
        status.read(META)
        status.read(record("event_msg", "task_started", turn_id="turn-a"))
        status.read(record("response_item", "function_call", call_id="direct",
                           name="exec_command", arguments=json.dumps({
                               "cmd": "Get-ChildItem -Name",
                               "env": {"PRIVATE_VALUE": "private environment"},
                           })))
        direct = status.hook(*status.view())
        self.assertIn("Get-ChildItem -Name", direct["tool_preview"])
        self.assertNotIn("private environment", json.dumps(direct))

        script = ('''const quoted = "tools.exec_command({cmd:'private string'})";\n'''
                  '''// tools.exec_command({cmd:'private comment'})\n'''
                  '''await tools.exec_command({cmd:\x60Get-Location\\nWrite-Output "中文"\x60});''')
        status.read(record("response_item", "custom_tool_call", name="exec",
                           call_id="wrapper", input=script))
        self.assertEqual(status.view(), ("PreToolUse", "PowerShell"))
        wrapper = status.hook(*status.view())
        self.assertIn('Get-Location\nWrite-Output "中文"', wrapper["tool_preview"])
        self.assertNotIn("private", json.dumps(wrapper))
        self.assertEqual(status.detail("PreToolUse")[0], "wrapper")

        status.read(record("response_item", "custom_tool_call", name="exec",
                           call_id="dynamic", input='await tools.exec_command({cmd:\x60echo $\u007bsecret}\x60})'))
        self.assertNotIn("tool_preview", status.hook(*status.view()))
        status.read(record("event_msg", "task_complete", turn_id="turn-a"))
        self.assertIn("Get-Location", status.hook(*status.view())["tool_preview"])
        status.read(record("event_msg", "task_started", turn_id="turn-b"))
        self.assertNotIn("tool_preview", status.hook(*status.view()))

    def test_completion_is_republished_when_bridge_restarts(self):
        with TemporaryDirectory() as temp:
            source = Path(temp) / "rollout.jsonl"
            complete = [META, record("event_msg", "task_started", turn_id="turn-a"),
                        record("response_item", "function_call", name="exec_command",
                               call_id="rapid-command", arguments='{"cmd":"Get-Location"}'),
                        record("response_item", "function_call_output", call_id="rapid-command"),
                        record("event_msg", "task_complete", turn_id="turn-a")]
            source.write_text("".join(json.dumps(item) + "\n" for item in complete), encoding="utf-8")
            bridges = [DeskStore(), DeskStore()]
            recipients = iter(bridges)

            def deliver(_opener, _port, event):
                # Ctrl-C shutdown is out of scope for the restart projection.
                if event["hook_event_name"] != "SessionEnd":
                    next(recipients).handle(event)
                return True

            with (patch("codex_desk.send", side_effect=deliver),
                  patch("codex_desk.time.monotonic", side_effect=(100, 101 + PUBLISH_INTERVAL)),
                  patch("codex_desk.time.sleep", side_effect=(None, KeyboardInterrupt())),
                  patch("sys.stdout", new=StringIO())):
                follow(source, CHAT, 47824)
            for bridge in bridges:
                session = bridge.snapshot()["sessions"][0]
                self.assertEqual(session["state"], "done")
                self.assertEqual(session["detail"], "Get-Location")


if __name__ == "__main__":
    unittest.main()
