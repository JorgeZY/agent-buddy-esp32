#!/usr/bin/env python3
"""Small local metadata bridge for the 480x272 LVGL Agent Desk.

The optional USB connection uses an explicitly selected serial port.
"""
import argparse
from collections import OrderedDict, deque
from dataclasses import dataclass
from datetime import datetime, timezone
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import hmac
import json
import os
from pathlib import Path
import re
import secrets
import select
import shlex
import socket
import subprocess
import sys
import tempfile
import threading
import time

from claude_names import ClaudeSessionNames
from codex_desk import CodexSessionNames, codex_sessions_dir, follow_recent
from desk_daily import DailyCompletions, follow_completions
from desk_detail import display_preview
from desk_relay import DeskRelay, RELAY_BYTES, RELAY_PATH
from desk_personal import PersonalDesk, summary_only, titles_only, without_visitors
from desk_studio import ClaudeStudio, WORKER_EVENTS, WORKER_LIMIT, percentage
from desk_migration import migrate
from desk_session import SESSION_BYTES, SESSION_PATH, SessionHooks, owner_alive
from desk_hook import CODEX_STALE_EVENT, LOG_TOOLS, accepts_event, limited
from desk_interaction import (INTERACTION_BODY_BYTES, MAC, REQUEST_ID, ClaudeCompletions, DeskInteractions,
                              clear_interaction_key, interaction_mac, opaque_field, publish_interaction_key)

VERSION = "0.8.0"
HERE = Path(__file__).resolve().parent
DEFAULT_SNAPSHOT = HERE / "state" / "desk-live.json"
CARD_COUNT = 3
MAX_SESSIONS = 30
RECENT_TOOL_LIMIT = 5
PAST_PREVIEW_BYTES = 512
USB_LINE_BYTES = 128 * 1024
USB_CHUNK_BYTES = 2048
USB_CHUNK_PAUSE = .004
ACTIVE = {"thinking", "working", "waiting"}
TOOL_EVENTS = {"PreToolUse", "PermissionRequest", "PostToolUse", "PostToolUseFailure"}
DETAIL_EVENTS = TOOL_EVENTS | {"Stop", "StopFailure", "SessionEnd", CODEX_STALE_EVENT}
CODEX_APPROVAL_HOOKS = ("PermissionRequest", "PostToolUse", "Stop", "Interrupt")
OPAQUE_ID = re.compile(r"[a-f0-9]{24}")
TOOL_ACTIONS = {"Bash": "运行命令", "PowerShell": "运行命令", "Read": "阅读文件",
                "Edit": "修改文件", "Write": "编写文件", "Grep": "搜索代码",
                "Glob": "搜索文件", "WebFetch": "读取网页", "WebSearch": "搜索资料"}


FILE_WRITES = {"Edit", "Write", "MultiEdit", "NotebookEdit"}
FILE_PREVIEW_BYTES = 255
RECENT_USE_LIMIT = 128
TOOL_TIMEOUT = 900


@dataclass
class ToolCall:
    name: str
    preview: str
    use_id: str
    outcome: dict | None = None
    logged_result: bool = False


class ToolTrail:
    """One Claude turn. A permission decision or a batch is not an execution result."""
    def __init__(self):
        self.calls = deque(maxlen=RECENT_TOOL_LIMIT)
        self.changes = deque(maxlen=RECENT_TOOL_LIMIT)
        self.recent = OrderedDict()
        # In-flight tools can outlive the five visible rows. Keep only opaque
        # call IDs and start times, never extra commands or file contents.
        self.running = OrderedDict()
        self.count = 0

    def start(self, event, tool, preview, now, *, running=True):
        use = opaque_field(event, "tool_use_id")
        if use and use in self.recent:
            # Either the post hook or the log can arrive first. A late path
            # can fill a missing preview without replacing the actual result.
            if preview and tool in LOG_TOOLS:
                call = next((c for c in self.calls if c.use_id == use), None)
                if call and call.name == tool and not call.preview:
                    call.preview = preview
            return False
        call = ToolCall(tool, preview, use)
        self.calls.appendleft(call)
        self.count += 1
        if running and tool != "AskUserQuestion":
            self.running[use] = now
            self.running.move_to_end(use)
            if len(self.running) > RECENT_USE_LIMIT:
                self.running.popitem(last=False)
        if use:
            # Remember IDs beyond the five visible rows. A slow edit may finish later.
            # Retain only file previews, never old shell arguments, outside the trail.
            self.recent[use] = call if tool in FILE_WRITES and preview else None
            if len(self.recent) > RECENT_USE_LIMIT:
                self.recent.popitem(last=False)
        return True

    def finish(self, event, tool):
        use = opaque_field(event, "tool_use_id")
        self.running.pop(use, None)
        if not use:
            return
        call = self.recent.get(use) or next((c for c in self.calls if c.use_id == use), None)
        if not call or (call.outcome and not call.logged_result) or call.name != tool:
            return
        success = event["hook_event_name"] == "PostToolUse"
        call.outcome = {"status": "ok" if success else "failed"}
        call.logged_result = False
        duration = event.get("duration_ms")
        if type(duration) is int and 0 <= duration <= 86400000:
            call.outcome["duration_ms"] = duration
        if use in self.recent:
            self.recent[use] = None
        if not success or tool not in FILE_WRITES or not call.preview or "\n" in call.preview:
            return
        path = call.preview
        if path in self.changes:
            self.changes.remove(path)
        self.changes.appendleft(path)

    def display(self, record, approval_tool):
        if not self.calls:
            return
        latest = self.calls[0]
        record["tool_count"] = self.count
        if self.changes:
            # Preserve the file name for long paths, including a valid UTF-8 boundary.
            paths = []
            for path in self.changes:
                raw = path.encode("utf-8")
                if len(raw) > FILE_PREVIEW_BYTES:
                    path = "..." + raw[3 - FILE_PREVIEW_BYTES:].decode("utf-8", "ignore")
                paths.append(path)
            record["changed_files"] = paths
        # A permission prompt may have overridden the preview. Never use another
        # invocation's name or outcome for a pending request.
        if approval_tool and (approval_tool != latest.name or latest.outcome):
            return
        if record["detail"] != (latest.preview or "Tool: " + latest.name):
            return
        record["last_tool"] = latest.name
        if latest.outcome:
            record["last_outcome"] = dict(latest.outcome)
        if len(self.calls) > 1:
            older = []
            for call in list(self.calls)[1:]:
                item = {"name": call.name, "preview": past_preview(call.preview)}
                if call.outcome:
                    item["outcome"] = dict(call.outcome)
                older.append(item)
            record["previous_tools"] = older


def past_preview(preview):
    data = preview.encode("utf-8")
    if len(data) <= PAST_PREVIEW_BYTES:
        return preview
    return data[:PAST_PREVIEW_BYTES - 3].decode("utf-8", "ignore").rstrip() + "..."


def limit_tool_history(snapshot, maximum):
    """Keep the display frame within budget without modifying shared records."""
    size = len(usb_json(snapshot)) + 1
    if size <= maximum:
        return snapshot
    records = [dict(record) for record in snapshot["sessions"] + snapshot.get("overflow_sessions", [])]
    result = dict(snapshot, sessions=records[:CARD_COUNT])
    if len(records) > CARD_COUNT:
        result["overflow_sessions"] = records[CARD_COUNT:]
    # Shed older optional rows first. Preserve approvals and the current tool.
    for depth in range(max(RECENT_TOOL_LIMIT, WORKER_LIMIT) - 1, -1, -1):
        for field in ("changed_files", "previous_tools", "workers"):
            for record in reversed(records):
                rows = record.get(field)
                if not rows or len(rows) <= depth:
                    continue
                before = len(usb_json({field: rows}))
                if depth:
                    record[field] = rows[:depth]
                    size -= before - len(usb_json({field: record[field]}))
                else:
                    del record[field]
                    size -= before - 1
                if size <= maximum:
                    return result
    # The live source caches the last complete chart. Full approval details are
    # separately signed and must never be shortened to make room for a chart.
    if "token_history" in result:
        size -= len(usb_json({"token_history": result.pop("token_history")})) - 1
    if size > maximum:
        for record in reversed(records):
            full = record.get("detail", "")
            shorter = past_preview(full)
            if full != shorter:
                record["detail"] = shorter
                size -= len(usb_json(full)) - len(usb_json(shorter))
                if size <= maximum:
                    break
    return result


def status_frame(snapshot):
    """Retry an expired USB stream with the required session fields only."""
    result = {"generated_at_ms": snapshot["generated_at_ms"]}
    for group in ("sessions", "overflow_sessions"):
        if group not in snapshot:
            continue
        result[group] = []
        for record in snapshot[group]:
            card = {k: record[k] for k in ("agent", "session_id", "state", "connected", "demo", "elapsed_seconds")}
            card["project"] = limited(record.get("project"), 127) or "Agent Desk"
            card["action"] = limited(record.get("action"), 255)
            tool = limited(record.get("last_tool"), 120)
            card["detail"] = "Tool: " + tool if tool else ""
            result[group].append(card)
    return result


class AtomicJsonWriter:
    """One writer per output stream. Only discard our own unfinished file."""
    def __init__(self):
        self._temp = None

    def _discard_temp(self):
        if self._temp is not None:
            self._temp.unlink(missing_ok=True)
            self._temp = None

    def write(self, path, value, *, retry=True):
        # Windows can lock the temporary file itself. Finish its cleanup before
        # creating another so a long lock cannot leave a new file every 500 ms.
        self._discard_temp()
        path = Path(path)
        path.parent.mkdir(parents=True, exist_ok=True)
        try:
            with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", dir=path.parent,
                                             prefix=path.name + ".", suffix=".tmp", delete=False) as stream:
                self._temp = Path(stream.name)
                stream.write(json.dumps(value, ensure_ascii=False, separators=(",", ":")))
            # A reader may briefly deny replacement while its handle is open.
            for attempt in range(10):
                try:
                    os.replace(self._temp, path)
                    self._temp = None
                    return
                except PermissionError:
                    if not retry or attempt == 9:
                        raise
                    time.sleep(.01)
        finally:
            self._discard_temp()


def write_atomic(path, value):
    AtomicJsonWriter().write(path, value)


def empty_slot(index):
    agent = "codex" if index == 0 else "claude"
    return {"agent": agent, "session_id": f"offline-{agent}-{index+1}",
            "project": "等待会话", "state": "offline", "action": "等待终端事件",
            "detail": "", "connected": False,
            "demo": False, "elapsed_seconds": None}


class DeskStore:
    def __init__(self, event_timeout=120, clock=time.monotonic, *, daily_path=None, history_ready=True,
                 tool_timeout=TOOL_TIMEOUT):
        self.clock = clock
        self.event_timeout = event_timeout
        self.personal = PersonalDesk(clock=clock)
        self.tool_timeout = tool_timeout
        self.lock = threading.RLock()
        self.slots = [None] * CARD_COUNT
        self.session_names = {}
        self.claude_completions = ClaudeCompletions()
        self.daily = DailyCompletions(daily_path)
        self.history_ready = history_ready
        self.completion_storage_failed = False
        self._snapshot_writer = AtomicJsonWriter()
        self.snapshot_write_failed = False
        self.snapshot_write_errors = 0
        self.early_context = {}
        self.link_events = deque(maxlen=24)

    def _link_event(self, reason, agent, state):
        # Called under self.lock. No session IDs, names, paths, arguments or answers.
        self.link_events.append((self.clock(), reason, agent, state))

    def diagnostics(self):
        with self.lock:
            now = self.clock()
            return {"online": sum(1 for s in self.slots if s and s["connected"]),
                    "snapshot": {"write_failed": self.snapshot_write_failed, "write_errors": self.snapshot_write_errors},
                    "events": [{"seconds_ago": int(max(0, now - at)), "reason": reason,
                                "agent": agent, "state": state}
                               for at, reason, agent, state in self.link_events]}

    def observe_context(self, sample):
        if not isinstance(sample, dict):
            raise ValueError("object required")
        sid = sample.get("session_id")
        if not isinstance(sid, str) or not re.fullmatch(r"claude-[a-f0-9]{24}", sid):
            raise ValueError("sanitized Claude session required")
        used = percentage(sample.get("used_percentage"))
        with self.lock:
            for slot in self.slots:
                if slot and slot["session_id"] == sid and slot["connected"]:
                    slot["studio"].sample(used)
                    return
            # A status-line redraw can precede SessionStart. It must never
            # create a session, evict a real terminal or refresh its heartbeat.
            if len(self.early_context) >= MAX_SESSIONS:
                self.early_context.pop(next(iter(self.early_context)))
            self.early_context[sid] = (self.clock(), used)

    def claude_targets(self):
        with self.lock:
            return {s["session_id"]: s["log_turn"] for s in self.slots
                    if s and s["agent"] == "claude" and s["connected"]}

    def observe_claude_log(self, sid, update):
        # A scan can span a new prompt, close, timeout or slot replacement.
        # Never create/revive a card, prolong its timer, or satisfy an approval.
        with self.lock:
            s = next((s for s in self.slots if s and s["session_id"] == sid), None)
            if not s or not s["connected"] or s["agent"] != "claude" or s["log_turn"] != update.turn:
                return
            s["studio"].observe_inputs(update)
            if s.get("owner") or not update.tools or not update.turn:
                return
            trail = s["trail"]
            for use, tool, preview, failed in update.tools:
                if tool:
                    trail.start({"tool_use_id": use}, tool, preview, self.clock(), running=False)
                else:
                    call = next((c for c in trail.calls if c.use_id == use), None)
                    if call and call.name in LOG_TOOLS and not call.outcome:
                        call.outcome = {"status": "failed" if failed else "ok"}
                        call.logged_result = True
            if trail.calls and not s["approvals"] and s["state"] != "waiting":
                latest = trail.calls[0]
                if latest.name in LOG_TOOLS:
                    s.update(tool_name=latest.name, detail=latest.preview)

    def handle(self, event, *, light=False):
        if not isinstance(event, dict):
            raise ValueError("object required")
        agent, sid, name = event.get("agent"), event.get("session_id"), event.get("hook_event_name")
        if not accepts_event(agent, name):
            raise ValueError("unsupported event")
        if agent == "claude" and name in ("Stop", "StopFailure") and event.get("subagent") is True:
            return
        if not isinstance(sid, str) or not re.fullmatch(r"(?:claude|codex)-[a-f0-9]{24}", sid) or not sid.startswith(agent + "-"):
            raise ValueError("sanitized session identifier required")
        # Read only the normalized preview and run the display filter at both boundaries.
        project = limited(event.get("project", ""), 127) or "Unknown project"
        preview = display_preview(event.get("tool_preview")) if name in DETAIL_EVENTS else ""
        tool = event.get("tool_name", "Tool")
        if not isinstance(tool, str) or not re.fullmatch(r"[A-Za-z0-9_.:-]{1,120}", tool):
            tool = "Tool"
        native_codex = agent == "codex" and event.get("codex_approval_hook") is True
        notification = event.get("notification_type") if name == "Notification" else ""
        permission_notice = agent == "claude" and notification == "permission_prompt"
        completion_only = name == "PostToolBatch" or (native_codex and name != "PermissionRequest")
        with self.lock:
            now = self.clock()
            index = next((i for i, s in enumerate(self.slots) if s and s["session_id"] == sid), None)
            previous = self.slots[index]["state"] if index is not None else "new"
            if event.get("preview_omitted") is True or (name in DETAIL_EVENTS and event.get("tool_preview") and not preview):
                self._link_event("preview_omitted", agent, previous)
            if agent == "claude":
                if name in WORKER_EVENTS or "worker_id" in event:
                    if index is not None:
                        parent = self.slots[index]
                        if parent["connected"] and parent["studio"].worker(event, tool, preview, now):
                            parent["seen"] = now
                    return
                if name in ("SessionEnd", "Stop", "StopFailure") and self.claude_completions.superseded(event):
                    self._link_event("old_turn_ignored", agent, previous)
                    return
                if name in TOOL_EVENTS or name == "PostToolBatch":
                    if self.claude_completions.finished(event):
                        return
                self.claude_completions.observe(event)
            if name == "Stop":
                epoch = time.time_ns() // 1000000
                if agent == "claude" and (not light or self.history_ready):
                    self.daily.add(agent, sid, event.get("turn_id"), epoch, epoch)
                elif agent == "codex" and not native_codex:
                    self.daily.add(agent, sid, event.get("turn_id"), event.get("completed_at_ms"), epoch, logged=True)
            if index is None:
                # Ignore late termination and non-state notifications for unseen
                # sessions rather than evicting a visible active session.
                if (name == "SessionEnd" or completion_only
                        or (name == "Notification" and not permission_notice)):
                    return
                index = next((i for i, s in enumerate(self.slots) if s is None and empty_slot(i)["agent"] == agent), None)
                if index is None:
                    index = next((i for i, s in enumerate(self.slots) if s is None), None)
                if index is None:
                    if len(self.slots) == MAX_SESSIONS:
                        for s in self.slots:
                            self._refresh(s, now)
                        victim = min(range(MAX_SESSIONS),
                                     key=lambda i: (self.slots[i]["state"] != "offline", self.slots[i]["seen"]))
                        self.slots.pop(victim)
                    index = len(self.slots)
                    self.slots.append(None)
                self.slots[index] = {**empty_slot(index), "agent": agent, "session_id": sid,
                                     "elapsed": None, "anchor": now, "seen": now, "tool_name": "",
                                     "trail": ToolTrail(), "studio": ClaudeStudio(),
                                      "approval_turn": "", "approvals": {}, "log_turn": ""}
            s = self.slots[index]
            if light:
                s["owner"] = (event["pid"], event["created"])
                # Guard events only maintain wait lifetimes. Never build a tool
                # trail, store commands, count workers or show tool-level errors.
                if name in TOOL_EVENTS or name == "PostToolBatch":
                    self._freeze(s, now)
                    self._apply_approval_event(s, event, name, tool, "", False, "")
                    if s["approvals"]:
                        state, action = "waiting", "等待确认"
                    elif name == "PreToolUse":
                        state, action = "working", "处理中"
                    else:
                        state, action = "thinking", "继续分析"
                    s.update(project=project, state=state, action=action, detail="", tool_name="",
                             connected=True, demo=False, seen=now, anchor=now)
                    return
            if name == "Stop" and not native_codex:
                completed = event.get("completed_at_ms") if agent == "codex" else epoch
                if type(completed) is int and 0 < completed <= epoch + 5000:
                    s["last_completed_ms"] = max(completed, s.get("last_completed_ms", 0))
            if agent == "claude":
                if name == "SessionStart" and event.get("source") != "compact":
                    s["studio"] = ClaudeStudio()
                    s["log_turn"] = ""
                elif name == "UserPromptSubmit":
                    s["log_turn"] = opaque_field(event, "turn_id")
                early = self.early_context.pop(sid, None)
                if early and now - early[0] <= 10:
                    s["studio"].sample(early[1])
                s["studio"].observe(event, now)
            elif not native_codex:
                s["studio"].restore_rollout(event.get("context"))
            self._freeze(s, now)
            if name == "PostToolBatch":
                uses = event.get("completed_tool_uses")
                if isinstance(uses, list):
                    for use in uses:
                        if isinstance(use, str):
                            s["trail"].running.pop(use, None)
                s["trail"].running.pop("", None)
            if completion_only and not s["approvals"]:
                # A terminal denial may have no PostToolUse. A batch can also
                # beat the asynchronous permission status hook to the bridge.
                uses = event.get("completed_tool_uses")
                calls = s["trail"].calls
                if (agent != "claude" or s["state"] != "working" or not calls or not calls[0].use_id
                        or not isinstance(uses, list) or calls[0].use_id not in uses):
                    return
            if agent == "claude":
                if name == "PreToolUse" and not s["trail"].start(event, tool, preview, now):
                    return
                if name in ("PostToolUse", "PostToolUseFailure"):
                    # Fast reads often finish before the next log poll. Use
                    # the same ID on both paths, including older full hooks.
                    if tool in LOG_TOOLS and opaque_field(event, "tool_use_id"):
                        s["trail"].start(event, tool, preview, now, running=False)
                    s["trail"].finish(event, tool)
                if (name in ("Stop", "StopFailure", "SessionEnd", "PreCompact")
                        or notification == "idle_prompt"):
                    s["trail"].running.clear()
            if not self._apply_approval_event(s, event, name, tool, preview, native_codex, notification):
                s["seen"] = now
                return
            state, action = s["state"], s["action"]
            if name == "SessionStart":
                if event.get("source") != "compact" or state not in ACTIVE:
                    state, action = "idle", "等待输入"
                    s["elapsed"] = None
                    if event.get("source") != "compact":
                        s.update(detail="", tool_name="", trail=ToolTrail())
            elif name == "UserPromptSubmit":
                s["elapsed"] = 0.0
                s.update(detail="", tool_name="", trail=ToolTrail())
                state, action = "thinking", "分析任务"
            elif name == "PreToolUse":
                if tool == "AskUserQuestion":
                    state, action = "waiting", "请回到终端回答"
                else:
                    state, action = "working", TOOL_ACTIONS.get(tool, "调用工具")
            elif name in ("PostToolUse", "PostToolBatch", "PostCompact"):
                state, action = "thinking", "继续分析"
            elif name in ("PostToolUseFailure", "StopFailure"):
                state, action = "error", "工具返回错误" if name == "PostToolUseFailure" else "本轮遇到问题"
            elif name == "PermissionRequest" or permission_notice:
                state, action = "waiting", "请回到终端确认"
            elif name == "Notification":
                if notification in ("permission_prompt", "elicitation_dialog"):
                    state, action = "waiting", "请回到终端处理"
                elif notification == "idle_prompt":
                    state, action = "idle", "等待输入"
                else:
                    return
            elif name == "PreCompact":
                state, action = "thinking", "整理上下文"
            elif name == "Stop":
                state, action = "done", "本轮回复结束"
            elif name == "SessionEnd":
                self._link_event("session_end", agent, state)
                state, action = "offline", "会话已结束"
            elif name == CODEX_STALE_EVENT:
                self._link_event("codex_stale", agent, state)
                state, action = "offline", "实时状态未知"
            if preview or (agent == "claude" and name == "PreToolUse"):
                s["detail"] = preview
            if name in TOOL_EVENTS and tool != "Tool":
                s["tool_name"] = tool
            if s["trail"].calls and name in ("PostToolUse", "PostToolUseFailure", "PostToolBatch"):
                # A parallel tool can finish after the latest invocation.
                latest = s["trail"].calls[0]
                s["tool_name"], s["detail"] = latest.name, latest.preview
            s.update(project=project, state=state, action=action,
                     connected=state != "offline", demo=False, seen=now, anchor=now)

    @staticmethod
    def _approval_key(event, tool, preview, claude):
        identifier = event.get("tool_input_id") if claude else None
        if claude and tool == "AskUserQuestion" and event.get("tool_use_id"):
            identifier = event["tool_use_id"]
        return tool, identifier if isinstance(identifier, str) and OPAQUE_ID.fullmatch(identifier) else preview

    def touch_decided(self, event, action):
        with self.lock:
            slot = next((s for s in self.slots if s and s["session_id"] == event["session_id"]), None)
            if (not slot or slot["state"] != "waiting"
                    or slot["approval_turn"] != event.get("turn_id", "")):
                return
            key = self._approval_key(event, event["tool_name"], "", True)
            if key not in slot["approvals"]:
                return
            del slot["approvals"][key]
            if not slot["approvals"]:
                slot.update(state="working" if action == "allow" else "thinking",
                            action="处理中" if action == "allow" else "继续分析", seen=self.clock())

    def _apply_approval_event(self, s, event, name, tool, preview, native_hook, notification):
        """Apply approval lifecycle events and keep unrelated updates from clearing a wait."""
        turn = event.get("turn_id", "")
        if not isinstance(turn, str) or not OPAQUE_ID.fullmatch(turn):
            turn = ""
        pending = s["approvals"]
        claude = s["agent"] == "claude"
        question = claude and tool == "AskUserQuestion"
        key = self._approval_key(event, tool, preview, claude)
        if name == "PermissionRequest" or (question and name == "PreToolUse"):
            if turn and s["approval_turn"] and turn != s["approval_turn"]:
                pending.clear()
            pending.pop(("Tool", ""), None)
            s["approval_turn"] = turn
            pending[key] = s["detail"] if not key[1] and s["tool_name"] == tool else preview
            return True
        if claude and notification == "permission_prompt":
            if pending:
                return False
            s["approval_turn"] = turn
            pending[("Tool", "")] = ""
            return True
        if not pending:
            return True
        if name == "UserPromptSubmit" and turn and turn == s["approval_turn"]:
            # Approvals can arrive before the bridge first observes the prompt.
            s["elapsed"] = 0.0
            return False
        if name in ("UserPromptSubmit", "SessionEnd", CODEX_STALE_EVENT):
            pending.clear()
            return True
        if turn and s["approval_turn"] and turn != s["approval_turn"]:
            return False
        if (name in ("Stop", "StopFailure") or (claude and notification == "idle_prompt")
                or (name == "SessionStart" and event.get("source") in ("startup", "resume", "clear"))):
            pending.clear()
        elif name == "PostToolBatch":
            completed = event.get("completed_tool_inputs")
            uses = event.get("completed_tool_uses")
            if isinstance(completed, list):
                identifiers = {value for value in completed if isinstance(value, str) and OPAQUE_ID.fullmatch(value)}
                if isinstance(uses, list):
                    identifiers.update(value for value in uses if isinstance(value, str) and OPAQUE_ID.fullmatch(value))
                for pending_key in list(pending):
                    if pending_key[1] in identifiers or pending_key == ("Tool", ""):
                        pending.pop(pending_key)
        elif name in ("PostToolUse", "PostToolUseFailure") and event.get("rollout_heartbeat") is not True:
            if claude and tool == "Tool" and len(pending) == 1:
                pending.clear()
            elif native_hook or claude:
                pending.pop(key if key in pending else (tool, ""), None)
            else:
                pending.clear()
        return not pending

    def _deadline(self, s):
        deadline = s["seen"] + self.event_timeout
        running = s["trail"].running
        if (s["agent"] == "claude" and s["state"] in ("working", "thinking")
                and running and not s["approvals"]):
            # A tool can be silent until its result. Reading our own snapshots
            # must never restart this grace period or keep an abandoned CLI alive.
            deadline = max(deadline, next(reversed(running.values())) + self.tool_timeout)
        return deadline

    def _freeze(self, s, now):
        if s["state"] in ACTIVE and s["elapsed"] is not None:
            # Once event freshness expires the bridge stops claiming active time.
            until = min(now, self._deadline(s))
            s["elapsed"] += max(0, until - s["anchor"])
        s["anchor"] = now

    def _refresh(self, s, now):
        self._freeze(s, now)
        if s["state"] != "offline" and now > self._deadline(s):
            # No transcript scan or continuously running Node heartbeat. Only
            # renew an expired quiet interval if the original CLI still exists.
            if s.get("owner") and owner_alive(*s["owner"]):
                s["seen"] = now
                return
            self._link_event("event_timeout", s["agent"], s["state"])
            s["approvals"].clear()
            s["trail"].running.clear()
            s["studio"] = ClaudeStudio()
            s.update(state="offline", connected=False, action="实时状态未知")

    def observe_completions(self, completions):
        for agent, sid, turn, completed_ms in completions:
            with self.lock:
                self.daily.add(agent, sid, turn, completed_ms, time.time_ns() // 1000000, logged=True)

    def observe_token_usage(self, key, epoch_ms, parts, model):
        with self.lock:
            self.daily.add_token_usage(key, epoch_ms, parts, model, time.time_ns() // 1000000)

    def completion_history_ready(self):
        with self.lock:
            self.history_ready = True

    def session_ids(self, agent):
        with self.lock:
            return {s["session_id"] for s in self.slots if s and s["agent"] == agent}

    def update_session_names(self, names):
        with self.lock:
            self.session_names = names.copy()

    def flush_completions(self):
        with self.lock:
            try:
                self.daily.flush(write_atomic, time.time_ns() // 1000000)
                self.completion_storage_failed = False
            except OSError:
                if not self.completion_storage_failed:
                    print("Could not save Agent Desk daily activity history", file=sys.stderr, flush=True)
                self.completion_storage_failed = True

    def write_live_snapshot(self, path):
        """Return the current USB frame even if the desktop snapshot is locked."""
        snapshot = self.snapshot()
        # Only the main loop writes this file. Keep disk I/O outside the store
        # lock. During a persistent failure retry once per new frame, without
        # delaying USB or replaying an old snapshot after the file is released.
        try:
            self._snapshot_writer.write(path, summary_only(snapshot), retry=not self.snapshot_write_failed)
        except OSError as error:
            with self.lock:
                first_failure = not self.snapshot_write_failed
                self.snapshot_write_failed = True
                self.snapshot_write_errors += 1
            if first_failure:
                code = getattr(error, "winerror", None)
                reason = f"WinError {code}" if code else error.strerror or type(error).__name__
                print(f"Agent Desk: could not write live snapshot ({reason}).",
                      file=sys.stderr, flush=True)
        else:
            if self.snapshot_write_failed:
                with self.lock:
                    self.snapshot_write_failed = False
                print("Agent Desk: live snapshot writes resumed.", file=sys.stderr, flush=True)
        return snapshot

    def snapshot(self, epoch_ms=None):
        records = []
        epoch_ms = epoch_ms if epoch_ms is not None else time.time_ns() // 1000000
        with self.lock:
            now = self.clock()
            for i, s in enumerate(self.slots):
                if s is None:
                    records.append(empty_slot(i))
                    continue
                self._refresh(s, now)
                record = {key: s[key] for key in ("agent", "session_id", "project", "state", "action", "detail", "connected", "demo")}
                if name := self.session_names.get(s["session_id"]):
                    record["session_name"] = name
                s["studio"].display(record, now)
                if s.get("last_completed_ms"):
                    record["last_completed_ms"] = s["last_completed_ms"]
                if s["approvals"]:
                    (tool, _), preview = next(reversed(s["approvals"].items()))
                    record["detail"] = preview or ("Tool: " + tool if tool != "Tool" else "")
                    if s["agent"] == "claude":
                        record["action"] = "请回到终端回答" if tool == "AskUserQuestion" else "请回到终端确认"
                elif not record["detail"] and s["tool_name"]:
                    record["detail"] = "Tool: " + s["tool_name"]
                s["trail"].display(record, tool if s["approvals"] else "")
                record["elapsed_seconds"] = min(31536000, max(0, int(s["elapsed"]))) if s["elapsed"] is not None else None
                records.append(record)
            daily = self.daily.snapshot(epoch_ms) if self.history_ready else None
            tokens = self.daily.token_snapshot(epoch_ms) if self.history_ready else None
            token_history = self.daily.token_history(epoch_ms) if self.history_ready else None
        value = {"generated_at_ms": epoch_ms, "sessions": records[:CARD_COUNT]}
        if daily is not None:
            value["daily_completed"] = daily
        if tokens is not None:
            value["daily_tokens"] = tokens
        if token_history is not None:
            value["token_history"] = token_history
        if len(records) > CARD_COUNT:
            value["overflow_sessions"] = records[CARD_COUNT:]
        snapshot = limit_tool_history(value, USB_LINE_BYTES)
        _, team = self.personal.snapshot()
        if team:
            budget = USB_LINE_BYTES - len(usb_json(snapshot)) - 10
            if len(usb_json(team)) > budget:
                team = without_visitors(team)
            if "feed" in team and len(usb_json(team)) > budget:
                team = titles_only(team)
            if "feed" in team and len(usb_json(team)) > budget:
                team = summary_only({"team": team})["team"]
            if len(usb_json(team)) <= budget:
                snapshot["team"] = team
        return snapshot

    def disconnect(self):
        with self.lock:
            now = self.clock()
            for s in self.slots:
                if s:
                    self._freeze(s, now)
                    s["approvals"].clear()
                    s.update(state="offline", connected=False, action="连接已断开")


class DeskServer(ThreadingHTTPServer):
    # Parallel Claude tools can finish together while USB requests are pending.
    request_queue_size = 64
    daemon_threads = True
    allow_reuse_address = os.name != "nt"

    def __init__(self, address, store, device=None):
        self.store = store
        self.device = device
        self.interaction_key = None
        self.native = None
        self.claude_history = False
        self.sessions = SessionHooks(self)
        self.plugin_ready = False
        self.migration_requested = threading.Event()
        super().__init__(address, DeskHandler)

    def check_migration(self):
        self.migration_requested.clear()
        if self.plugin_ready:
            return
        try:
            self.plugin_ready = migrate_claude_hooks()
        except (OSError, ValueError, RecursionError) as error:
            print(f"Claude settings not migrated: {error}", file=sys.stderr, flush=True)

    def start_native(self):
        if os.name == "nt" and self.native is None:
            from desk_native import NativeHooks
            self.native = NativeHooks(self, claude_config_dir())

    def uses_plugin(self, session_id):
        return self.plugin_ready or self.sessions.owns(session_id)

    def observe_hook(self, payload, *, light=False):
        if (not light and isinstance(payload, dict) and payload.get("agent") == "claude"
                and self.uses_plugin(payload.get("session_id"))):
            return  # old CLI still holds a global registration until it restarts
        self.store.handle(payload, light=light)
        if self.device:
            self.device.interactions.observe(payload)

    def server_close(self):
        if self.native is not None:
            self.native.close()
            self.native = None
        super().server_close()


class DeskHandler(BaseHTTPRequestHandler):
    def setup(self):
        super().setup()
        self.connection.settimeout(2)

    def allowed(self):
        return (not self.headers.get("Origin") and self.headers.get("Sec-Fetch-Site") in (None, "none")
                and self.headers.get("Host", "") in
                (f"127.0.0.1:{self.server.server_port}", f"localhost:{self.server.server_port}"))

    def reply(self, code, body=b"", content_type="text/plain", mac=None):
        self.send_response(code)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        if mac:
            self.send_header("X-Agent-Desk-MAC", mac)
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        if not self.allowed():
            self.reply(403); return
        if self.path not in ("/hook", "/context", "/interaction", RELAY_PATH, SESSION_PATH):
            self.reply(404); return
        try:
            n = int(self.headers.get("Content-Length", "0"))
            maximum = {"/interaction": INTERACTION_BODY_BYTES, RELAY_PATH: RELAY_BYTES,
                       SESSION_PATH: SESSION_BYTES}.get(self.path, 4096)
            if not 0 < n <= maximum or self.headers.get("Transfer-Encoding"):
                raise ValueError("size")
            raw = self.rfile.read(n)
            if len(raw) != n:
                raise ValueError("partial")
            if self.path in (RELAY_PATH, SESSION_PATH):
                self.handle_relay(raw)
            elif self.path == "/context":
                self.server.store.observe_context(json.loads(raw))
                self.reply(204)
            elif self.path == "/hook":
                self.server.observe_hook(json.loads(raw))
                self.reply(204)
            else:
                self.handle_interaction(raw)
        except (ValueError, TypeError, RecursionError):
            self.reply(400)
        except OSError:
            # Claude can terminate its waiting hook when the terminal handles it first.
            pass

    def handle_relay(self, raw):
        key, device = self.server.interaction_key, self.server.device
        nonce = self.headers.get("X-Agent-Desk-Nonce", "")
        supplied = self.headers.get("X-Agent-Desk-MAC", "")
        session = self.path == SESSION_PATH
        scope = "claude" if session else "team"
        if (key is None or (not session and not device) or not REQUEST_ID.fullmatch(nonce)
                or not MAC.fullmatch(supplied)
                or not hmac.compare_digest(supplied, interaction_mac(key, scope + "-request", nonce, raw))):
            self.reply(403)
            return
        if session:
            result = self.server.sessions.exchange(nonce, json.loads(raw), self.peer_open)
        else:
            result = device.relay.exchange(nonce, json.loads(raw), self.server.store.personal.refresh)
        body = usb_json(result)
        self.reply(200, body, "application/json", interaction_mac(key, scope + "-result", nonce, body))

    def handle_interaction(self, raw):
        key, device = self.server.interaction_key, self.server.device
        if self.server.plugin_ready or key is None or not device or not device.interaction_ready():
            self.reply(204)
            return
        nonce = self.headers.get("X-Agent-Desk-Nonce", "")
        supplied = self.headers.get("X-Agent-Desk-MAC", "")
        if (not REQUEST_ID.fullmatch(nonce) or not MAC.fullmatch(supplied)
                or not hmac.compare_digest(supplied, interaction_mac(key, "request", nonce, raw))):
            self.reply(403)
            return
        request = json.loads(raw)
        if isinstance(request, dict) and self.server.uses_plugin(request.get("session_id")):
            self.reply(204)
            return
        result = device.interactions.wait(request, device.interaction_ready, self.peer_open)
        if self.peer_open():
            if result is None:
                self.reply(204)
            else:
                body = json.dumps(result).encode("ascii")
                self.reply(200, body, "application/json", interaction_mac(key, "reply", nonce, body))

    def peer_open(self):
        try:
            readable, _, _ = select.select([self.connection], [], [], 0)
            return not readable or bool(self.connection.recv(1, socket.MSG_PEEK))
        except OSError:
            return False

    def do_GET(self):
        if not self.allowed():
            self.reply(403); return
        if self.path == "/status":
            value = summary_only(self.server.store.snapshot())
        elif self.path == "/api/v1/personal":
            value = self.server.store.personal.summary(self.server.store, self.server.device)
            if self.server.interaction_key:
                value["claude"].update(mode="interaction", history=self.server.claude_history,
                                       user_plugin=self.server.plugin_ready)
                value["usb"]["interaction"] = bool(self.server.device and self.server.device.interaction_ready())
        elif self.path == "/diagnostics":
            value = self.server.store.diagnostics()
            value["usb"] = self.server.device.diagnostics() if self.server.device else None
            value["version"] = VERSION
            value["claude_mode"] = "interaction"
            value["claude_plugin"] = self.server.plugin_ready
            value["claude_history"] = self.server.claude_history
            value["native_hooks"] = bool(self.server.native and self.server.native.listener.is_alive())
        elif self.path == "/device":
            value = self.server.device.status() if self.server.device else None
        else:
            self.reply(404); return
        self.reply(200, json.dumps(value, ensure_ascii=False).encode(), "application/json; charset=utf-8")

    def log_message(self, *unused):
        pass


def native_hook_path():
    directory = Path(sys.executable).resolve().parent if getattr(sys, "frozen", False) else HERE / "bin"
    return directory / "AgentDeskHook.exe"


def hook_arguments(agent, port):
    if agent == "claude" and os.name == "nt" and native_hook_path().is_file():
        # Compatibility client for old sessions and the optional status line.
        return [str(native_hook_path()), "hook", "--agent", agent, "--port", str(port)]
    entry = "hook" if getattr(sys, "frozen", False) else str(HERE / "desk_hook.py")
    return [str(Path(sys.executable).resolve()), entry, "--agent", agent, "--port", str(port)]


POWERSHELL_APOSTROPHE = r"['\u2018\u2019\u201a\u201b]"
POWERSHELL_ARGUMENT = re.compile(r"'((?:[^']|'')*)'")


def powershell_command(args):
    quoted = ["'" + re.sub(POWERSHELL_APOSTROPHE, r"\g<0>\g<0>", arg) + "'" for arg in args]
    return "& " + " ".join(quoted)


def codex_approval_settings(port=47824):
    args = hook_arguments("codex", port)
    command = powershell_command(args) if os.name == "nt" else shlex.join(args)
    handler = {"type": "command", "command": command, "timeout": 1}
    return {"hooks": {event: [{"hooks": [handler.copy()]}] for event in CODEX_APPROVAL_HOOKS}}


def read_optional(path):
    try:
        return path.read_bytes()
    except FileNotFoundError:
        return None


def registration_arguments(handler):
    command = handler.get("command")
    if not isinstance(command, str):
        return []
    if "args" in handler:
        args = handler["args"]
        return [command, *args] if isinstance(args, list) else []
    if os.name == "nt":
        tokens = list(POWERSHELL_ARGUMENT.finditer(command))
        if command != "& " + " ".join(token[0] for token in tokens):
            return []
        return [re.sub(f"({POWERSHELL_APOSTROPHE})\\1", r"\1", token[1]) for token in tokens]
    try:
        return shlex.split(command)
    except ValueError:
        return []


def matches_registration(candidate):
    # Only the explicit Codex export still writes a registration file.
    if (not isinstance(candidate, dict) or set(candidate) != {"hooks"}
            or not isinstance(candidate["hooks"], list) or len(candidate["hooks"]) != 1):
        return False
    previous = candidate["hooks"][0]
    if (not isinstance(previous, dict) or set(previous) != {"type", "command", "timeout"}
            or previous["type"] != "command" or previous["timeout"] != 1):
        return False
    args = registration_arguments(previous)
    if (len(args) != 6 or args[2:5] != ["--agent", "codex", "--port"] or not args[5].isdecimal()
            or not Path(args[0]).is_absolute()):
        return False
    entry = Path(args[1])
    if args[1] == "hook":
        return Path(args[0]).name.casefold() == "agentdeskbridge.exe"
    return entry.is_absolute() and entry.parent.name == "bridge" and entry.name == "desk_hook.py"


def merge_hook_groups(current, registration, source):
    if not isinstance(current, dict) or not isinstance(current.get("hooks", {}), dict):
        raise ValueError(f"Invalid hooks file: {source}")
    hooks = current.setdefault("hooks", {})
    changed = False
    for event, groups in registration["hooks"].items():
        existing = hooks.setdefault(event, [])
        if not isinstance(existing, list):
            raise ValueError(f"Invalid {event} hooks in {source}")
        for group in groups:
            matches = [i for i, candidate in enumerate(existing)
                       if candidate == group or matches_registration(candidate)]
            if not matches:
                existing.append(group)
                changed = True
                continue
            first, *duplicates = matches
            if existing[first] != group or duplicates:
                existing[first] = group
                for index in reversed(duplicates):
                    del existing[index]
                changed = True
    return changed


def write_codex_hooks(path, port):
    original = read_optional(path)
    current = json.loads(original) if original is not None else {}
    if merge_hook_groups(current, codex_approval_settings(port), path):
        write_atomic(path, current)


def claude_config_dir():
    return Path(os.environ.get("CLAUDE_CONFIG_DIR") or Path.home() / ".claude").expanduser()


def follow_session_names(store, codex, claude, stopped):
    while not stopped.is_set():
        codex_names = codex.poll() if codex and store.session_ids("codex") else {}
        claude_names = claude.poll(store.session_ids("claude")) if claude else {}
        store.update_session_names({**codex_names, **claude_names})
        stopped.wait(5)


def migrate_claude_hooks():
    ready, count, backup = migrate(claude_config_dir())
    if count:
        print(f"Moved Claude hooks to desk@agent-desk. Removed {count} legacy entries. Backup: {backup}")
        print("Restart existing Claude Code sessions to unload the old hooks.", flush=True)
    elif not ready:
        print("Claude Code: install or update desk@agent-desk (user scope, 0.8+). "
              "Existing hooks left unchanged.", flush=True)
    return ready


class DeskDevice:
    def __init__(self, port):
        import serial

        self.port = port
        self.link = serial.Serial(baudrate=115200, timeout=0, write_timeout=.5)
        self.link.dtr = False
        self.link.rts = False
        self.link.port = port
        self.ready = False
        self.received = b""
        self.report = None
        self.next_probe = 0
        self.interactions = DeskInteractions()
        self.relay = DeskRelay()
        self.recovering = False
        self.boot_until = None
        self.recoveries = self.io_errors = 0

    def status(self):
        report = self.report
        if report and time.monotonic() - report[0] <= 3:
            return {"status": report[1]}
        return None

    def diagnostics(self):
        report = self.status()
        fields = report["status"].split() if report else ()
        return {"report_received": bool(report), "recoveries": self.recoveries,
                "live": True if "LIVE=1" in fields else False if "LIVE=0" in fields else None,
                "filter": "online" if "FILTER=online" in fields else "all" if "FILTER=all" in fields else None,
                "io_errors": self.io_errors, "recovering": self.recovering}

    def interaction_ready(self):
        report = self.status()
        return (self.ready and not self.recovering and self.link.is_open and report is not None
                and "LIVE=0" not in report["status"].split()
                and "INTERACTION=1" in report["status"].split())

    def publish(self, snapshot):
        try:
            if not self.link.is_open:
                self.link.open()
            now = time.monotonic()
            self.received += self.link.read_all()
            complete, _, self.received = self.received.rpartition(b"\n")
            self.received = self.received[-1024:]
            for row in complete.splitlines():
                if row.startswith(b"DESK/1 PSRAM=") and len(row) <= 512 and row.isascii():
                    self.report = (now, row.decode("ascii"))
                    # The boot report and a queued ping can both precede the
                    # first accepted frame. Count only a persistent or new loss.
                    if self.boot_until is None:
                        self.boot_until = now + 3
                    if b"LIVE=1" in row.split():
                        self.boot_until = 0
                        self.recovering = False
                    elif now >= self.boot_until and b"LIVE=0" in row.split() and not self.recovering:
                        self.recovering = True
                        self.recoveries += 1
                        print("Agent Desk: display reports LIVE=0. Retrying with session status only.", flush=True)
            if not self.ready:
                if not self.report:
                    self.link.write(b"\nping\n")
                    return
                self.ready = True
                print(f"Agent Desk USB connected on {self.port}", flush=True)
            supports_interactions = self.interaction_ready()
            if supports_interactions:
                for row in complete.splitlines():
                    if row.startswith(b"interaction "):
                        self.interactions.resolve_device_line(row)
            else:
                self.interactions.disconnect()
            capabilities = self.report[1].split()
            entries = self.interactions.display_entries() if supports_interactions else []
            controls = ("TEAM_OPS=1" in capabilities and "TEAM_FEED=2" in capabilities
                        and "TEAM=1" in capabilities and "LIVE=1" in capabilities
                        and not self.recovering and self.status() and not entries
                        and "feed" in snapshot.get("team", {}))
            if not controls:
                self.relay.disconnect()
            # The screen is optional. Never trade a permission prompt, local
            # event history or a recovery frame for a remote inbox preview.
            if "team" in snapshot and ("TEAM=1" not in capabilities or not self.status()
                                       or self.recovering or entries):
                snapshot = snapshot.copy()
                snapshot.pop("team")
            elif "team" in snapshot:
                team = snapshot["team"]
                if "TEAM_FEED=2" not in capabilities:
                    team = {k: v for k, v in team.items() if k != "feed"}
                elif "TEAM_DESC=1" not in capabilities:
                    team = titles_only(team)
                if "TEAM_PEER=1" not in capabilities:
                    team = without_visitors(team)
                if controls:
                    team = self.relay.project(team, complete.splitlines())
                snapshot = {**snapshot, "team": team}
                if controls:
                    snapshot = limit_tool_history(snapshot, USB_LINE_BYTES)
                    # A preview is all-or-nothing. Fall back to a passive screen
                    # instead of losing local sessions or truncating a reply.
                    if len(usb_json(snapshot)) + 1 > USB_LINE_BYTES:
                        self.relay.disconnect()
                        snapshot.pop("team")
            if "token_history" in snapshot and "MODEL_TOKEN_HISTORY=1" not in capabilities:
                snapshot = snapshot.copy()
                snapshot.pop("token_history")
            overflow = snapshot.get("overflow_sessions")
            if overflow:
                capability = re.search(r"(?:^|\s)CAPACITY=([0-9]{1,3})(?=\s|$)", self.report[1])
                capacity = int(capability[1]) if capability else CARD_COUNT
                available = max(0, capacity - CARD_COUNT)
                if available < len(overflow):
                    snapshot = snapshot.copy()
                    if available:
                        snapshot["overflow_sessions"] = overflow[:available]
                    else:
                        snapshot.pop("overflow_sessions")
            if self.recovering:
                snapshot = status_frame(snapshot)
            if entries:
                snapshot = limit_tool_history(snapshot, USB_LINE_BYTES - len(usb_json(entries)) - len(b',"interactions":'))
            frame = usb_json(snapshot) + b"\n"
            if len(frame) > USB_LINE_BYTES:
                frame = usb_json(status_frame(snapshot)) + b"\n"
                if len(frame) > USB_LINE_BYTES:
                    print("Agent Desk USB snapshot exceeds the line buffer", file=sys.stderr, flush=True)
                    return
            if supports_interactions:
                section = b',"interactions":['
                skipped = []
                for item in entries:
                    encoded = usb_json(item)
                    separator = b"" if section.endswith(b"[") else b","
                    if len(frame) + len(section) + len(separator) + len(encoded) + 1 > USB_LINE_BYTES:
                        skipped.append(item["id"])
                    else:
                        section += separator + encoded
                if skipped:
                    self.interactions.release(skipped)
                if len(frame) + len(section) + 1 <= USB_LINE_BYTES:
                    frame = frame[:-2] + section + b"]}\n"
            for offset in range(0, len(frame), USB_CHUNK_BYTES):
                if offset:
                    time.sleep(USB_CHUNK_PAUSE)
                chunk = frame[offset:offset + USB_CHUNK_BYTES]
                if self.link.write(chunk) != len(chunk):
                    raise OSError("Incomplete Agent Desk USB write")
            if now >= self.next_probe:
                probe = b"ping\n"
                if "CLOCK=1" in capabilities:
                    epoch_ms = time.time_ns() // 1_000_000
                    local = datetime.fromtimestamp(epoch_ms / 1000, timezone.utc).astimezone()
                    offset_seconds = int(local.utcoffset().total_seconds())
                    probe = f"clock {epoch_ms} {offset_seconds}\n".encode("ascii") + probe
                if self.link.write(probe) != len(probe):
                    raise OSError("Incomplete Agent Desk USB probe write")
                self.next_probe = now + 1
        except OSError:
            if self.ready:
                self.io_errors += 1
                print(f"Agent Desk USB disconnected from {self.port}", flush=True)
            self.close()

    def close(self):
        self.ready = False
        self.recovering = False
        self.boot_until = None
        self.relay.disconnect()
        self.interactions.disconnect()
        self.link.close()
        self.received = b""
        self.report = None
        self.next_probe = 0


def usb_json(value):
    return json.dumps(value, ensure_ascii=False, separators=(",", ":")).encode("utf-8")


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--version", action="version", version=f"Agent Desk Bridge {VERSION}")
    p.add_argument("--port", type=int, default=47824)
    p.add_argument("--snapshot", type=Path, default=DEFAULT_SNAPSHOT)
    p.add_argument("--event-timeout", type=int, default=120)
    p.add_argument("--tool-timeout", type=int, default=TOOL_TIMEOUT,
                   help="Seconds to keep an unfinished Claude tool live (default 900, 0 disables extra time)")
    config = p.add_mutually_exclusive_group()
    config.add_argument("--write-settings", type=Path, help=argparse.SUPPRESS)
    config.add_argument("--write-codex-hooks", type=Path, help="Merge the Codex approval hooks into the given hooks.json")
    config.add_argument("--migrate-claude-hooks", action="store_true",
                        help="Remove legacy Agent Desk hooks only after a user installation of desk@agent-desk 0.8+")
    config.add_argument("--install-user-hooks", "--install-claude-hooks", dest="legacy_install",
                        action="store_true", help=argparse.SUPPRESS)
    p.add_argument("--claude-history", action="store_true",
                   help="Opt in to local Claude transcript, title and usage scans (off by default)")
    p.add_argument("--simulator", type=Path, help="Run desktop renderer as a managed child")
    p.add_argument("--serial-port", help="Send live status over USB to an Agent Desk device, e.g. COM3")
    p.add_argument("--codex-auto", action=argparse.BooleanOptionalAction, default=False,
                   help="Track recent local interactive Codex sessions (use --no-codex-auto for Claude only)")
    p.add_argument("--duration", type=float, default=0, help="Optional bridge run time for smoke tests")
    args = p.parse_args(argv)
    if not 1 <= args.port <= 65535 or not 10 <= args.event_timeout <= 86400 or not 0 <= args.tool_timeout <= 86400:
        p.error("port must be 1..65535, event timeout 10..86400, tool timeout 0..86400")
    if args.write_settings:
        p.error("Use the desk@agent-desk Claude Code plugin. Bridge no longer generates --settings files.")
    if args.write_codex_hooks:
        try:
            write_codex_hooks(args.write_codex_hooks, args.port)
        except (OSError, ValueError) as error:
            p.error(str(error))
        print(str(args.write_codex_hooks.resolve()))
        return 0
    if args.legacy_install or args.migrate_claude_hooks:
        # Never register a new command, even through a historical shortcut.
        if args.legacy_install:
            print("Hook installation has moved to the Claude Code plugin. Checking migration only.")
        try:
            return 0 if migrate_claude_hooks() else 1
        except (OSError, ValueError, RecursionError) as error:
            p.error(str(error))
    if args.simulator and not args.simulator.is_file():
        p.error("Simulator executable missing. Run start-simulator.cmd first to build it.")
    device = DeskDevice(args.serial_port) if args.serial_port else None
    daily_path = (args.snapshot.with_name(args.snapshot.stem + "-completions.json")
                  if args.claude_history or args.codex_auto else None)
    store = DeskStore(args.event_timeout, daily_path=daily_path, history_ready=False, tool_timeout=args.tool_timeout)
    try:
        server = DeskServer(("127.0.0.1", args.port), store, device)
    except OSError:
        print(f"Cannot listen on 127.0.0.1:{args.port}; another bridge may already be running.", file=sys.stderr)
        return 1
    server.claude_history = args.claude_history
    store.write_live_snapshot(args.snapshot)
    try:
        server.start_native()
    except OSError as error:
        print(f"Claude Code native hooks unavailable: {error}", file=sys.stderr, flush=True)
    try:
        key = secrets.token_bytes(32)
        publish_interaction_key(args.port, key)
        server.interaction_key = key
    except OSError as error:
        print(f"Claude Code interaction unavailable: {error}", file=sys.stderr, flush=True)
    if server.interaction_key is not None:
        server.check_migration()
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    child = None
    codex_watcher = None
    watcher_stop = threading.Event()
    personal_watcher = threading.Thread(target=store.personal.follow, args=(watcher_stop,),
                                        name="personal-desk", daemon=True)
    personal_watcher.start()
    codex_root = codex_sessions_dir() if args.codex_auto else None
    claude_root = claude_config_dir() / "projects" if args.claude_history else None
    history_watcher = threading.Thread(target=follow_completions,
                                      args=(codex_root,
                                            claude_root, store.observe_completions,
                                            store.completion_history_ready, watcher_stop),
                                      kwargs={"observe_usage": store.observe_token_usage,
                                              "claude_targets": store.claude_targets,
                                              "publish_claude": store.observe_claude_log,
                                              "codex_archive": codex_root.parent / "archived_sessions" if codex_root else None},
                                      name="daily-activity", daemon=True)
    names_watcher = threading.Thread(target=follow_session_names,
                                     args=(store, CodexSessionNames(codex_root) if codex_root else None,
                                           ClaudeSessionNames(claude_root) if claude_root else None, watcher_stop),
                                     name="session-names", daemon=True)
    if codex_root or claude_root:
        history_watcher.start()
        names_watcher.start()
    start = time.monotonic()
    print(f"Agent Desk live bridge: 127.0.0.1:{args.port}\nSnapshot: {args.snapshot.resolve()}", flush=True)
    try:
        if args.codex_auto:
            def publish_codex(event):
                if watcher_stop.is_set():
                    return False
                store.handle(event)
                return True

            codex_watcher = threading.Thread(target=follow_recent,
                                             args=(codex_sessions_dir(), publish_codex, watcher_stop),
                                             name="codex-rollouts", daemon=True)
            codex_watcher.start()
        if args.simulator:
            child = subprocess.Popen([str(args.simulator.resolve()), "--live-file", str(args.snapshot.resolve())])
        while not child or child.poll() is None:
            if args.duration and time.monotonic() - start >= args.duration:
                break
            if server.migration_requested.is_set():
                server.check_migration()
            snapshot = store.write_live_snapshot(args.snapshot)
            store.flush_completions()
            if device:
                device.publish(snapshot)
            time.sleep(.5)
    except KeyboardInterrupt:
        pass
    finally:
        watcher_stop.set()
        personal_watcher.join(timeout=1)
        if codex_root or claude_root:
            history_watcher.join(timeout=3)
            names_watcher.join(timeout=3)
        if codex_watcher:
            codex_watcher.join(timeout=3)
        if device:
            device.interactions.disconnect()
        server.shutdown()
        try:
            clear_interaction_key(args.port, server.interaction_key)
        except OSError as error:
            print(f"Could not clear the Claude Code interaction key: {error}", file=sys.stderr, flush=True)
        server.server_close()
        store.disconnect()
        store.flush_completions()
        snapshot = store.write_live_snapshot(args.snapshot)
        if device:
            if device.ready:
                device.publish(snapshot)
            device.close()
        if child and child.poll() is None:
            child.terminate()
            try: child.wait(timeout=3)
            except subprocess.TimeoutExpired: child.kill(); child.wait()
    return child.returncode if child and child.returncode and child.returncode > 0 else 0


if __name__ == "__main__":
    sys.exit(main())
