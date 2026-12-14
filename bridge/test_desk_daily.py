import json
from datetime import datetime, timedelta, timezone
import os
from pathlib import Path
from tempfile import TemporaryDirectory
import threading
import unittest
from unittest.mock import patch

from codex_desk import CodexStatus
from desk_bridge import DeskStore
from desk_daily import CompletionTail, follow_completions
from desk_hook import opaque_id, sanitize_event


SESSION = "11111111-2222-4333-8444-555555555555"
CHILD = "33333333-2222-4333-8444-555555555555"
ARCHIVED = "44444444-2222-4333-8444-555555555555"
NOW = int(datetime(2026, 11, 26, 12).timestamp() * 1000)
MIDNIGHT = int(datetime(2026, 11, 26).timestamp() * 1000)


def iso(epoch_ms):
    return datetime.fromtimestamp(epoch_ms / 1000, timezone.utc).isoformat()


def codex_completion(name, turn, stamp):
    return {"type": "event_msg", "timestamp": iso(stamp), "payload": {"type": name, "turn_id": turn}}


def claude_prompt(turn):
    return {"type": "user", "sessionId": SESSION, "uuid": "private-user-uuid", "promptId": turn,
            "message": {"content": "private prompt"}}


def claude_response(stamp, reason="end_turn", **fields):
    return {"type": "assistant", "sessionId": SESSION, "timestamp": iso(stamp), **fields,
            "message": {"stop_reason": reason, "content": [{"type": "text", "text": "private reply"}]}}


def hook(name, turn="prompt-a", **fields):
    return sanitize_event({"hook_event_name": name, "session_id": SESSION, "prompt_id": turn,
                           "last_assistant_message": "private final", **fields})


def write_rows(path, rows, modified_ms=NOW):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("".join(json.dumps(item) + "\n" for item in rows), encoding="utf-8")
    os.utime(path, (modified_ms / 1000, modified_ms / 1000))


def codex_usage(stamp, total_input, total_output, *, last_input=0, last_output=0, ordinal=None, total=None):
    def usage(inputs, outputs):
        return {"total_tokens": inputs + outputs, "input_tokens": inputs, "output_tokens": outputs,
                "cached_input_tokens": inputs // 2, "reasoning_output_tokens": outputs // 2}

    accumulated = usage(total_input, total_output)
    info = {"total_token_usage": accumulated, "last_token_usage": usage(last_input, last_output)}
    if total is not None:
        accumulated["total_tokens"] = total
        info["model_context_window"] = total
    return {"type": "event_msg", "timestamp": iso(stamp), "ordinal": ordinal,
            "payload": {"type": "token_count", "info": info}}


def claude_usage(stamp, identifier, usage, model="claude-sonnet-4-6", **fields):
    row = claude_response(stamp, reason="tool_use", **fields)
    row["message"].update(id=identifier, usage=usage, model=model)
    return row


def codex_context(model, turn=None, ordinal=None):
    return {"type": "turn_context", "ordinal": ordinal, "payload": {"model": model, "turn_id": turn}}


class DailyCompletionsTests(unittest.TestCase):
    def test_logged_usage_counts_deltas_cache_and_subagents_once(self):
        with (TemporaryDirectory() as directory,
              patch("desk_bridge.time.time_ns", return_value=NOW * 1000000)):
            base = Path(directory)
            codex = base / "codex" / f"rollout-{SESSION}.jsonl"
            child = base / "codex" / f"rollout-{CHILD}.jsonl"
            archived = base / "archive" / f"rollout-{ARCHIVED}.jsonl"
            claude = base / "claude" / "project" / f"{SESSION}.jsonl"
            subagent = claude.parent / SESSION / "subagents" / "agent-private-worker.jsonl"
            write_rows(codex, [{"type": "session_meta", "payload": {"id": SESSION, "source": "vscode"}},
                               codex_context("gpt-6.2-sol"),
                               codex_usage(MIDNIGHT - 5, 90, 10, last_input=90, last_output=10),
                               codex_usage(MIDNIGHT + 5, 90, 10, last_input=90, last_output=10),
                               codex_usage(MIDNIGHT + 1000, 145, 15, last_input=55, last_output=5),
                               codex_usage(NOW - 1000, 0, 0, total=250000),
                               codex_usage(NOW - 998, 18, 12, last_input=18, last_output=12),
                               codex_usage(NOW - 500, 18, 12, last_input=18, last_output=12)])
            write_rows(child, [{"type": "session_meta", "payload": {"id": CHILD, "source": {"subagent": "worker"},
                                                                   "forked_from_id": SESSION,
                                                                   "subagent_history_start_ordinal": 3}},
                               codex_usage(MIDNIGHT + 1000, 145, 15, ordinal=2),
                               codex_context("gpt-6-astra", ordinal=3),
                               codex_usage(NOW - 400, 18, 7, last_input=18, last_output=7, ordinal=4)])
            write_rows(archived, [{"type": "session_meta", "payload": {"id": ARCHIVED, "source": "cli"}},
                                  codex_context("gpt-6.2-sol"),
                                  codex_usage(NOW - 300, 23, 7, last_input=23, last_output=7)])
            # A second filename for the same thread must not rebill it.
            write_rows(base / "codex" / f"rollout-{ARCHIVED}_{CHILD}.jsonl",
                       [json.loads(line) for line in archived.read_text(encoding="utf-8").splitlines()])
            response = claude_usage(NOW - 1000, "private-msg", {"input_tokens": 12, "output_tokens": 3,
                                                               "cache_creation_input_tokens": 13,
                                                               "cache_read_input_tokens": 50})
            write_rows(claude, [response, response,
                                claude_usage(NOW - 500, "private-msg", {"output_tokens": 9}),
                                claude_usage(NOW - 400, "private-failed", {"input_tokens": 3, "output_tokens": 7},
                                             isApiErrorMessage=True),
                                {**response, "type": "user"}])
            write_rows(subagent, [response, claude_usage(NOW - 200, "private-child",
                                                        {"input_tokens": 20, "output_tokens": 2}, isSidechain=True)])
            ledger = base / "completions.json"
            store = DeskStore(daily_path=ledger, history_ready=False)
            self.assertNotIn("daily_tokens", store.snapshot())
            self.assertNotIn("token_history", store.snapshot())

            def scan(target):
                stopped = threading.Event()

                def ready():
                    target.completion_history_ready()
                    stopped.set()

                follow_completions(base / "codex", base / "claude", target.observe_completions, ready, stopped,
                                   observe_usage=target.observe_token_usage, codex_archive=base / "archive")

            scan(store)
            store.handle(hook("SessionStart"))
            store.handle(sanitize_event({"hook_event_name": "SessionStart", "session_id": CHILD}))
            expected = {"date": "2026-11-26", "total": 60 + 30 + 25 + 30 + 84 + 10 + 22}
            snapshot = store.snapshot()
            self.assertNotIn("last_usage", snapshot["sessions"][1])
            self.assertTrue(all(len(parts) == 1 for _, parts, _ in store.daily.tokens.values()))
            self.assertNotIn("last_usage", snapshot["sessions"][2])
            self.assertNotIn("private", json.dumps(snapshot))
            self.assertEqual(snapshot["daily_tokens"], expected)
            history = snapshot["token_history"]
            self.assertEqual(history["models"], ["gpt-6.2-sol", "claude-sonnet-4-6", "gpt-6-astra"])
            self.assertEqual(history["days"][-2:], [
                {"date": "2026-11-25", "tokens": [100, 0, 0]},
                {"date": "2026-11-26", "tokens": [120, 116, 25]},
            ])
            self.assertEqual(store.snapshot()["daily_completed"], {"date": "2026-11-26", "codex": 0, "claude": 0})
            store.flush_completions()
            self.assertNotIn("private", ledger.read_text(encoding="utf-8"))
            self.assertNotIn(SESSION, ledger.read_text(encoding="utf-8"))
            restart = DeskStore(daily_path=ledger)
            self.assertEqual(restart.snapshot()["daily_tokens"], expected)
            scan(restart)
            self.assertEqual(restart.snapshot()["daily_tokens"], expected)
            self.assertEqual(restart.snapshot()["token_history"], snapshot["token_history"])
            next_day = int(datetime(2026, 11, 27).timestamp() * 1000)
            self.assertEqual(restart.snapshot(next_day)["daily_tokens"], {"date": "2026-11-27", "total": 0})

    def test_history_backfills_old_local_days_without_adding_old_completions(self):
        with (TemporaryDirectory() as directory,
              patch("desk_bridge.time.time_ns", return_value=NOW * 1000000)):
            base = Path(directory)
            archive = base / "archive"
            claude = base / "claude"
            first = datetime(2026, 11, 26) - timedelta(days=29)
            oldest_ms = int(first.timestamp() * 1000)
            old_ms = int((first + timedelta(days=10)).timestamp() * 1000)
            write_rows(archive / f"rollout-{SESSION}.jsonl", [
                {"type": "session_meta", "payload": {"id": SESSION, "source": "cli"}},
                codex_context("gpt-6.2-sol"),
                codex_usage(oldest_ms - 1, 5, 0, last_input=5),
                codex_usage(oldest_ms, 14, 1, last_input=9, last_output=1),
                codex_completion("task_complete", "old-turn", oldest_ms),
            ], oldest_ms + 1000)
            write_rows(claude / "project" / f"{SESSION}.jsonl", [
                claude_usage(old_ms, "old-message", {"input_tokens": 25}),
                claude_usage(old_ms + 1, "old-message", {"output_tokens": 5}),
            ], old_ms + 1000)
            store = DeskStore(history_ready=False)
            stopped = threading.Event()

            def ready():
                store.completion_history_ready()
                stopped.set()

            follow_completions(None, claude, store.observe_completions, ready, stopped,
                               observe_usage=store.observe_token_usage, codex_archive=archive)
            snapshot = store.snapshot()
            history = snapshot["token_history"]
            self.assertEqual(history["models"], ["claude-sonnet-4-6", "gpt-6.2-sol"])
            expected = [{"date": (first.date() + timedelta(days=i)).isoformat(), "tokens": [0, 0]}
                        for i in range(30)]
            expected[0]["tokens"][1] = 10
            expected[10]["tokens"][0] = 30
            self.assertEqual(history["days"], expected)
            self.assertEqual(snapshot["daily_completed"], {"date": "2026-11-26", "codex": 0, "claude": 0})

    def test_model_backfill_uses_exact_turn_and_leaves_missing_metadata_unknown(self):
        with (TemporaryDirectory() as directory,
              patch("desk_bridge.time.time_ns", return_value=NOW * 1000000)):
            base = Path(directory)
            codex = base / "codex"
            claude = base / "claude"
            ledger = base / "completions.json"
            key = opaque_id(f"codex:{SESSION}:0:30")
            ledger.write_text(json.dumps({"tokens": {key: [NOW - 2000, [30]]}}), encoding="utf-8")
            exact = {"type": "token_usage_record", "timestamp": iso(NOW - 2001),
                     "payload": {"turn_id": "turn-a", "usage": {"input_tokens": 25, "output_tokens": 5}}}
            write_rows(codex / f"rollout-{SESSION}.jsonl", [
                {"type": "session_meta", "payload": {"id": SESSION, "source": "cli", "model_provider": "openai"}},
                codex_context("gpt-6.2-sol", "turn-a"),
                codex_context("gpt-6-astra", "turn-b"),
                exact,
                codex_usage(NOW - 2000, 25, 5, last_input=25, last_output=5),
                codex_usage(NOW - 1600, 60, 10, last_input=35, last_output=5),
                codex_completion("task_started", "turn-c", NOW - 1500),
                codex_usage(NOW - 1000, 67, 11, last_input=7, last_output=1),
            ])
            write_rows(claude / "project" / f"{SESSION}.jsonl", [
                claude_usage(NOW - 1000, "claude-id", {"input_tokens": 10}, model=None),
                claude_usage(NOW - 900, "claude-id", {"output_tokens": 5}, model="local/deepseek-v4+fast"),
                claude_usage(NOW - 800, "hidden-id", {"input_tokens": 7}, model="private model value"),
            ])
            store = DeskStore(daily_path=ledger)
            self.assertEqual(store.snapshot()["token_history"]["models"], [""])
            stopped = threading.Event()
            follow_completions(codex, claude, store.observe_completions, stopped.set, stopped,
                               observe_usage=store.observe_token_usage)
            history = store.snapshot()["token_history"]
            self.assertEqual(history["models"], ["gpt-6-astra", "gpt-6.2-sol", "local/deepseek-v4+fast", ""])
            self.assertEqual(history["days"][-1]["tokens"], [40, 30, 15, 15])
            self.assertEqual(store.snapshot()["daily_tokens"]["total"], 100)
            store.flush_completions()
            self.assertEqual(DeskStore(daily_path=ledger).snapshot()["token_history"], history)
            self.assertNotIn("private model value", ledger.read_text(encoding="utf-8"))

    def test_model_history_ranks_usage_and_keeps_unknown_and_overflow(self):
        with patch("desk_bridge.time.time_ns", return_value=NOW * 1000000):
            store = DeskStore()
            for index in range(33):
                model = f"model-{index:02}"
                store.observe_token_usage(opaque_id(model), NOW, (2 if index == 32 else 1,), model)
            store.observe_token_usage(opaque_id("unknown"), NOW, (5,), "")
            history = store.snapshot()["token_history"]
            self.assertEqual(history["models"], ["model-32"] + [f"model-{i:02}" for i in range(29)] + ["", "*"])
            self.assertEqual(history["days"][-2]["tokens"], [0] * 32)
            self.assertEqual(history["days"][-1]["tokens"], [2] + [1] * 29 + [5, 3])
            self.assertEqual(store.snapshot()["daily_tokens"]["total"], 39)

    def test_rollup_merges_history_and_hooks_and_survives_restart(self):
        with (TemporaryDirectory() as directory,
              patch("desk_bridge.time.time_ns", return_value=NOW * 1000000)):
            base = Path(directory)
            ledger = base / "completions.json"
            codex = base / "codex" / "2026" / f"rollout-2026-11-26T08-00-00-{SESSION}.jsonl"
            claude = base / "claude" / "project" / f"{SESSION}.jsonl"
            write_rows(codex, [{"type": "session_meta", "payload": {"id": SESSION, "source": "vscode"}},
                               codex_completion("task_complete", "old-turn", MIDNIGHT - 1),
                               codex_completion("task_complete", "first-turn", MIDNIGHT + 1000),
                               codex_completion("turn_completed", "first-turn", MIDNIGHT + 1000),
                               codex_completion("turn_completed", "second-turn", NOW - 1000),
                               codex_completion("turn_aborted", "aborted", NOW - 500),
                               codex_completion("task_failed", "failed", NOW - 400)])
            write_rows(claude, [claude_prompt("old-prompt"), claude_response(MIDNIGHT - 500),
                                claude_prompt("prompt-a"), claude_response(NOW - 1001),
                                claude_response(NOW - 1000),
                                claude_prompt("child-prompt"), claude_response(NOW - 500, isSidechain=True),
                                claude_prompt("failed-prompt"), claude_response(NOW - 400, isApiErrorMessage=True),
                                claude_response(NOW - 300, reason="tool_use")])
            store = DeskStore(daily_path=ledger, history_ready=False)
            self.assertNotIn("daily_completed", store.snapshot())
            store.handle(hook("Stop"))
            store.handle(hook("Stop"))
            store.handle(hook("StopFailure", "failed-prompt"))
            store.handle(hook("Stop", "child-prompt", agent_id="private-child"))
            stopped = threading.Event()

            def initial_scan_done():
                store.completion_history_ready()
                stopped.set()

            follow_completions(base / "codex", base / "claude", store.observe_completions, initial_scan_done, stopped)
            self.assertEqual(store.snapshot()["daily_completed"], {"date": "2026-11-26", "codex": 2, "claude": 1})
            store.flush_completions()
            self.assertNotIn("private", ledger.read_text(encoding="utf-8"))
            self.assertNotIn(SESSION, ledger.read_text(encoding="utf-8"))

            restart = DeskStore(daily_path=ledger)
            restart.handle(hook("Stop"))
            self.assertEqual(restart.snapshot()["daily_completed"], store.snapshot()["daily_completed"])
            next_day = int(datetime(2026, 11, 27).timestamp() * 1000)
            self.assertEqual(restart.snapshot(next_day)["daily_completed"], {"date": "2026-11-27", "codex": 0, "claude": 0})

    def test_partial_transcript_and_noninteractive_rollout(self):
        with TemporaryDirectory() as directory:
            path = Path(directory) / f"{SESSION}.jsonl"
            stop = threading.Event()
            write_rows(path, [claude_prompt("prompt-a")])
            with path.open("ab") as stream:
                stream.write(json.dumps(claude_response(NOW)).encode())
            tail = CompletionTail("claude", SESSION)
            self.assertEqual(list(tail.poll(path, MIDNIGHT, stop)), [])
            with path.open("ab") as stream:
                stream.write(b"\n")
            self.assertEqual(len(list(tail.poll(path, MIDNIGHT, stop))), 1)
            self.assertEqual(list(tail.poll(path, MIDNIGHT, stop)), [])
            write_rows(path, [{"type": "session_meta", "payload": {"id": SESSION, "source": {"subagent": "review"}}},
                              {"type": "session_meta", "payload": {"id": SESSION, "source": "vscode"}},
                              codex_completion("task_complete", "child-turn", NOW)])
            self.assertEqual(list(CompletionTail("codex", SESSION).poll(path, MIDNIGHT, stop)), [])

    def test_manual_codex_follower_counts_only_success_with_original_timestamp(self):
        with patch("desk_bridge.time.time_ns", return_value=NOW * 1000000):
            store = DeskStore()
            status = CodexStatus(SESSION)
            status.read({"type": "session_meta", "payload": {"id": SESSION, "cwd": "C:/private"}})
            for turn, terminal, stamp in (("old", "task_complete", MIDNIGHT - 1),
                                          ("fresh", "task_complete", MIDNIGHT + 1),
                                          ("cancelled", "turn_aborted", NOW), ("failed", "task_failed", NOW)):
                status.read(codex_completion("task_started", turn, stamp))
                status.read(codex_completion(terminal, turn, stamp))
                event = status.hook(*status.view())
                store.handle(event)
                store.handle(event)
            self.assertEqual(store.snapshot()["daily_completed"]["codex"], 1)


if __name__ == "__main__":
    unittest.main()
