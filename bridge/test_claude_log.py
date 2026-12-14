"""Only synthetic logs. Verify the background reader cannot drive session or approval state."""
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import tempfile
import threading
import unittest
from unittest.mock import patch

from claude_log import ClaudeLogUpdate, open_transcript
from desk_bridge import DeskStore, usb_json
from desk_daily import CompletionTail, HISTORY_INTERVAL, follow_completions
from desk_hook import opaque_id, sanitize_event
from desk_studio import SAMPLE_LIMIT

SESSION = "11111111-2222-4333-8444-555555555555"
SID = "claude-" + opaque_id(SESSION)


def row(kind, **fields):
    return {"type": kind, "sessionId": SESSION, "timestamp": datetime.now(timezone.utc).isoformat(), **fields}


def prompt(turn="turn"):
    return row("user", promptId=turn, message={"content": "PRIVATE request"})


def answer(msg="msg-a", count=1200, blocks=None, **fields):
    return row("assistant", message={"id": msg, "model": "claude-test", "stop_reason": "end_turn",
               "content": blocks or [{"type": "text", "text": "PRIVATE reply"}],
               "usage": {"input_tokens": count, "cache_creation_input_tokens": 9000,
                         "cache_read_input_tokens": 60000, "output_tokens": 20000}}, **fields)


def use(identifier="use", name="Read"):
    return {"type": "tool_use", "id": identifier, "name": name, "input": {"file_path": "report.md",
            "command": "PRIVATE command", "content": "PRIVATE file", "pattern": "PRIVATE query"}}


def result(identifier="use", failed=False):
    return row("user", promptId="turn", message={"content": [{"type": "tool_result",
               "tool_use_id": identifier, "is_error": failed, "content": "PRIVATE result"}]})


def lines(*records):
    return b"".join(json.dumps(r).encode() + b"\n" for r in records)


class LogTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.path = self.root / "project" / (SESSION + ".jsonl")
        self.path.parent.mkdir()
        self.tail = CompletionTail("claude", SESSION)
        self.now = 0
        self.store = DeskStore(clock=lambda: self.now)
        self.stop = threading.Event()
        self.send("UserPromptSubmit")

    def send(self, event, **fields):
        self.store.handle(sanitize_event({"hook_event_name": event, "session_id": SESSION,
                                         "prompt_id": "turn", "cwd": "/project", **fields}))

    def card(self):
        return self.store.snapshot()["sessions"][1]

    def append(self, *records):
        with self.path.open("ab") as f:
            f.write(lines(*records))

    def poll(self, *, apply=True):
        live = ClaudeLogUpdate(self.store.claude_targets().get(SID, ""))
        self.store.observe_completions(self.tail.poll(self.path, 0, self.stop,
                                       observe_usage=self.store.observe_token_usage, live=live))
        if apply:
            self.store.observe_claude_log(SID, live)
        return live

    def test_one_parse_per_line_non_cumulative_and_shared_with_ledger(self):
        self.append(prompt(), answer(), answer(), answer("msg-b", 9000))
        before = self.path.read_bytes()
        with patch("desk_daily.json.loads", wraps=json.loads) as parse:
            self.poll()
            self.poll()
            self.assertEqual(parse.call_count, 4)
        self.assertFalse(self.tail.changed(self.path.stat()))
        self.assertEqual(self.path.read_bytes(), before)
        self.assertEqual(self.tail.offset, len(before))
        self.assertEqual(self.card()["context"], {"tokens": 78000, "peak": 78000,
                                                 "trend_hex": "5a64", "compacting": False})
        self.assertEqual(self.store.snapshot()["daily_tokens"]["total"], 90200 + 98000)
        self.assertEqual(self.card()["state"], "thinking")
        self.assertNotIn("PRIVATE", json.dumps(self.store.snapshot()))

    def test_statusline_wins_in_either_order_including_zero_and_clear(self):
        self.append(prompt(), answer())
        self.poll()
        self.assertEqual(self.card()["context"]["tokens"], 70200)
        self.store.observe_context({"session_id": SID, "used_percentage": 0})
        self.append(answer("msg-b", 50000))
        self.poll()
        self.assertEqual(self.card()["context"], {"samples": [0], "compacting": False})
        self.send("SessionStart", source="clear")
        self.assertNotIn("context", self.card())
        self.store.observe_context({"session_id": SID, "used_percentage": 61})
        self.append(answer("msg-c"))
        self.poll()
        self.assertEqual(self.card()["context"], {"samples": [61], "compacting": False})

    def test_no_cross_turn_or_subagent_samples_or_output_only(self):
        output_only = answer("out")
        output_only["message"]["usage"] = {"output_tokens": 999}
        synthetic = answer("fake")
        synthetic["message"]["model"] = "<synthetic>"
        self.append(prompt("previous"), answer("prev", 90000, [use()]), prompt(), output_only, synthetic,
                    answer("fork", 10, sessionId="elsewhere"), answer("side", 20, isSidechain=True),
                    answer("err", 30, isApiErrorMessage=True), answer("worker", 40, agentId="id"),
                    answer("nested", 45, parent_tool_use_id="id"), answer("negative", -5),
                    answer("overflow", 1 << 33), answer("bool", True))
        self.poll()
        self.assertNotIn("context", self.card())
        self.assertNotIn("tool_count", self.card())
        self.append(answer("good"))
        delayed = self.poll(apply=False)
        self.send("UserPromptSubmit", prompt_id="next")
        self.store.observe_claude_log(SID, delayed)
        self.assertNotIn("context", self.card())

    def test_no_approval_lifecycle_or_heartbeat_effects(self):
        self.send("PermissionRequest", tool_name="Edit", tool_input={"file_path": "pending"})
        self.now += 115
        self.append(prompt(), answer(blocks=[use()]), result())
        delayed = self.poll()
        self.assertEqual(self.card()["state"], "waiting")
        self.assertEqual(self.card()["detail"], "pending")
        self.now += 6
        self.assertFalse(self.card()["connected"])
        self.store.observe_claude_log(SID, delayed)
        self.assertFalse(self.card()["connected"])
        self.assertNotIn("context", self.card())
        fresh = DeskStore()
        fresh.observe_claude_log(SID, delayed)
        self.assertFalse(any(s["connected"] for s in fresh.snapshot()["sessions"]))

    def test_read_before_after_hooks_deduplicated_and_duration_preserved(self):
        event = {"tool_name": "Read", "tool_input": {"file_path": "report.md"}, "tool_use_id": "use"}
        self.append(prompt(), answer(blocks=[use(), use("bash", "Bash"), use("mcp", "mcp__any")]))
        self.poll()
        self.assertEqual(self.card()["last_tool"], "Read")
        self.send("PreToolUse", **event)  # old installations
        self.append(result())
        self.poll()
        self.assertEqual(self.card()["last_outcome"], {"status": "ok"})
        self.send("PostToolUse", **event, duration_ms=82)
        self.assertEqual(self.card()["last_outcome"], {"status": "ok", "duration_ms": 82})
        self.send("PostToolUseFailure", **dict(event, tool_use_id="two"), duration_ms=44)
        self.append(answer("second", blocks=[use("two")]), result("two"))
        self.poll()
        card = self.card()
        self.assertEqual(card["tool_count"], 2)
        self.assertEqual(card["detail"], "report.md")
        self.assertEqual(card["last_outcome"], {"status": "failed", "duration_ms": 44})
        self.assertEqual(card["previous_tools"][0]["outcome"]["duration_ms"], 82)
        self.assertNotIn("PRIVATE", json.dumps(card))

    def test_late_preview_fills_empty_post_hook_without_overwriting_result(self):
        self.send("PostToolUse", tool_name="Read", tool_use_id="use", duration_ms=72)
        self.append(prompt(), answer(blocks=[use()]), result(failed=True))
        self.poll()
        card = self.card()
        self.assertEqual(card["tool_count"], 1)
        self.assertEqual(card["detail"], "report.md")
        self.assertEqual(card["last_outcome"], {"status": "ok", "duration_ms": 72})

    def test_late_log_after_stop_and_session_end(self):
        self.send("Stop")
        self.append(prompt(), answer(blocks=[use()]), result(failed=True))
        live = self.poll()
        self.assertEqual(self.card()["state"], "done")
        self.assertEqual(self.card()["last_outcome"]["status"], "failed")
        self.send("SessionEnd")
        self.store.observe_claude_log(SID, live)
        self.assertFalse(self.card()["connected"])

    def test_compaction_and_partial_append_truncation_and_rotation(self):
        self.append(prompt(), answer())
        self.poll()
        self.send("PreCompact")
        self.assertTrue(self.card()["context"]["compacting"])
        self.send("PostCompact")
        self.append(row("system", subtype="compact_boundary"))
        self.poll()
        self.assertNotIn("context", self.card())
        buf = lines(answer("msg-b", 8))
        with self.path.open("ab") as stream:
            stream.write(buf[:50])
            stream.flush()
            offset = self.tail.offset
            self.poll()
            self.assertFalse(self.tail.changed(self.path.stat()))
            self.assertEqual(self.tail.offset, offset)
            self.assertNotIn("context", self.card())
            stream.write(buf[50:])
        self.poll()
        self.assertEqual(self.card()["context"]["peak"], 69008)
        with open_transcript(self.path) as reader:
            with self.path.open("ab") as writer:
                writer.write(lines(answer("msg-c", 400)))
            moved = self.path.with_suffix(".old")
            self.path.rename(moved)
            self.path.write_bytes(lines(prompt(), answer("msg-d", 1)))
            self.assertIn(b"msg-c", reader.read())
        self.poll()
        self.assertEqual(self.card()["context"]["peak"], 69001)
        self.path.write_bytes(b"")
        self.poll()
        self.assertNotIn("context", self.card())

    def test_history_capacity_and_wire_budget(self):
        self.append(prompt(), *(answer(f"m{i}", i) for i in range(40)))
        self.poll()
        context = self.card()["context"]
        self.assertEqual(len(bytes.fromhex(context["trend_hex"])), SAMPLE_LIMIT)
        self.assertEqual(context["tokens"], 69039)
        self.assertLessEqual(len(usb_json({"context": context})), 104)
        self.assertNotIn("samples", context)

    def test_real_history_watcher_uses_main_file_only(self):
        self.append(prompt(), answer())
        child = self.path.with_suffix("") / "subagents" / "agent-7.jsonl"
        child.parent.mkdir(parents=True)
        child.write_bytes(lines(prompt(), answer("child", 600000)))
        def ready():
            self.assertEqual(self.card()["context"]["tokens"], 70200)
            self.stop.set()
        follow_completions(None, self.root, self.store.observe_completions, ready, self.stop,
                           observe_usage=self.store.observe_token_usage, claude_targets=self.store.claude_targets,
                           publish_claude=self.store.observe_claude_log)
        self.assertTrue(self.stop.is_set())

    def test_context_does_not_add_scans_opens_or_parses(self):
        def watch(enabled):
            self.path.write_bytes(lines(prompt(), answer()))
            stopped = threading.Event()
            waits = []
            partial = lines(answer("next", 4000))

            def next_poll(delay):
                waits.append(delay)
                if len(waits) == 1:
                    os.utime(self.path, None)  # mtime alone is not new data
                elif len(waits) == 2:
                    with self.path.open("ab") as stream:
                        stream.write(partial[:30])
                elif len(waits) == 4:
                    with self.path.open("ab") as stream:
                        stream.write(partial[30:])
                elif len(waits) == 5:
                    stopped.set()

            args = dict(claude_targets=self.store.claude_targets,
                        publish_claude=self.store.observe_claude_log) if enabled else {}
            with patch.object(stopped, "wait", side_effect=next_poll), \
                    patch("desk_daily.open_transcript", wraps=open_transcript) as opened, \
                    patch("desk_daily.json.loads", wraps=json.loads) as parse:
                follow_completions(None, self.root, self.store.observe_completions, lambda: None, stopped,
                                   observe_usage=self.store.observe_token_usage, **args)
            return waits, opened.call_count, parse.call_count

        control = watch(False)
        self.assertNotIn("context", self.card())
        self.assertEqual(watch(True), control)
        self.assertEqual(control, ([HISTORY_INTERVAL] * 5, 3, 3))
        self.assertEqual(self.card()["context"]["tokens"], 73000)

    def test_tool_fallback_without_any_log_or_pre_hook(self):
        for index, tool in enumerate(("Read", "Grep", "Glob")):
            self.send("PostToolUse", tool_name=tool, tool_use_id=f"u{index}", duration_ms=index,
                      tool_input={"file_path": "r.md", "path": "src/", "pattern": "PRIVATE query"},
                      tool_response={"content": "PRIVATE response"})
            self.assertEqual(self.card()["last_tool"], tool)
            self.assertEqual(self.card()["tool_count"], index + 1)
            self.assertEqual(self.card()["last_outcome"], {"status": "ok", "duration_ms": index})
        self.assertEqual(self.card()["previous_tools"][-1]["preview"], "r.md")
        self.assertNotIn("PRIVATE", json.dumps(self.card()))

    def test_log_cannot_mix_with_another_terminal_in_same_project(self):
        other = "ffffffff-2222-4333-8444-555555555555"
        self.send("UserPromptSubmit", session_id=other)
        self.append(prompt(), answer(), answer("second", 500000, sessionId=other))
        self.poll()
        self.assertEqual(self.card()["context"]["tokens"], 70200)
        self.assertNotIn("context", self.store.snapshot()["sessions"][2])


if __name__ == "__main__":
    unittest.main()
