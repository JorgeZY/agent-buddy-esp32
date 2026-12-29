"""Authenticated local Claude plugin events. No transcript, prompt or tool result transport."""
from collections import OrderedDict
import json
import os
import secrets
import threading
import time

from desk_hook import interaction_output, interaction_request, limited
from desk_interaction import APPROVAL_TOOLS, INTERACTION_BODY_BYTES, OPAQUE_ID, SESSION_ID


SESSION_PATH = "/api/v1/personal/claude"
SESSION_BYTES = 20 * 1024
BOUNDARIES = {"SessionStart", "UserPromptSubmit", "Stop", "StopFailure", "SessionEnd"}
GUARDS = {"PreToolUse", "PermissionRequest", "PostToolUse", "PostToolUseFailure"}
QUESTION = "AskUserQuestion"


def owner_alive(pid, created):
    """Check only the parent of this signed hook, never enumerate processes or projects."""
    if not 1 < pid <= 0x7fffffff:
        return False
    try:
        if os.name != "nt":
            os.kill(pid, 0)
            return True
        import ctypes
        import _winapi
        handle = _winapi.OpenProcess(0x1000 | 0x100000, False, pid)  # query limited + synchronize
        try:
            if _winapi.WaitForSingleObject(handle, 0) != _winapi.WAIT_TIMEOUT:
                return False
            times = (ctypes.c_ulonglong * 4)()
            if not ctypes.windll.kernel32.GetProcessTimes(ctypes.c_void_p(handle),
                                                         *(ctypes.byref(times, i * 8) for i in range(4))):
                return False
            # Do not extend a lease for a recycled PID. FILETIME starts in 1601.
            return times[0] // 10 - 11644473600000000 <= created
        finally:
            _winapi.CloseHandle(handle)
    except (OSError, OverflowError):
        return False


def _metadata(data, now):
    name = data.get("hook_event_name")
    sid = data.get("session_id")
    created, pid = data.get("created"), data.get("pid")
    if (not isinstance(sid, str) or not SESSION_ID.fullmatch(sid)
            or not isinstance(name, str) or name not in BOUNDARIES | GUARDS | {"PostToolBatch"}
            or type(created) is not int or abs(created - now * 1000000) > 30000000
            or type(pid) is not int or not 0 <= pid <= 0x7fffffff):
        raise ValueError("invalid Claude event")
    project = limited(data.get("project"), 127)
    if "/" in project or "\\" in project:
        raise ValueError("expected project basename")
    payload = {"agent": "claude", "session_id": sid, "hook_event_name": name,
               "project": project or "Unknown project", "created": created, "pid": pid}
    for key in ("turn_id", "tool_use_id", "tool_input_id"):
        if key in data:
            if not isinstance(data[key], str) or not OPAQUE_ID.fullmatch(data[key]):
                raise ValueError("invalid identity")
            payload[key] = data[key]
    if name == "SessionStart" and data.get("source") in ("startup", "resume", "clear", "compact"):
        payload["source"] = data["source"]
    if name in GUARDS:
        tool = data.get("tool_name")
        if tool not in APPROVAL_TOOLS and (tool != QUESTION or name == "PermissionRequest"):
            raise ValueError("unsupported Claude tool")
        payload["tool_name"] = tool
    if name == "PostToolBatch":
        for key in ("completed_tool_uses", "completed_tool_inputs"):
            values = data.get(key)
            if (not isinstance(values, list) or len(values) > 64
                    or not all(isinstance(v, str) and OPAQUE_ID.fullmatch(v) for v in values)):
                raise ValueError("invalid completed identifiers")
            payload[key] = values
    if data.keys() - payload.keys() - {"at"}:
        raise ValueError("unexpected Claude fields")
    return payload


class SessionHooks:
    """One short metadata message, then an optional device-bound, single-use request."""

    def __init__(self, server):
        self.server = server
        self.lock = threading.Lock()
        self.recent = OrderedDict()
        self.boundaries = OrderedDict()
        self.tickets = OrderedDict()

    def owns(self, sid):
        return isinstance(sid, str) and sid in self.boundaries

    def exchange(self, nonce, data, peer_open):
        now = time.time()
        if not isinstance(data, dict) or type(data.get("at")) is not int or abs(data["at"] - now) > 10:
            raise ValueError("expired Claude event")
        with self.lock:
            while self.recent and next(iter(self.recent.values())) < now - 21:
                self.recent.popitem(last=False)
            if nonce in self.recent or len(self.recent) >= 4096:
                raise ValueError("duplicate or excess events")
            self.recent[nonce] = now
            if "ticket" not in data:
                return self._observe(_metadata(data, now), now)
            ticket = data["ticket"]
            if not isinstance(ticket, str) or data.keys() - {"ticket", "at", "tool_input", "cwd"}:
                raise ValueError("invalid Claude decision")
            issued, generation, payload = self.tickets.pop(ticket, (0, None, None))
            if not payload or not 0 <= now - issued <= 3:
                return {}
        # Never hold the event lock while the terminal waits for touch.
        return self._interact(payload, data, generation, peer_open)

    def _observe(self, event, now):
        name, sid = event["hook_event_name"], event["session_id"]
        created = event["created"]
        latest, boundary, closed = self.boundaries.get(sid, (0, 0, False))
        # Node processes can start handling stdin out of order. Late guards must
        # not restore a completed or superseded turn, even without prompt_id.
        if created < boundary or (name in BOUNDARIES and created < latest):
            return {}
        if closed and name not in ("SessionStart", "UserPromptSubmit"):
            return {}
        if name in ("Stop", "StopFailure", "SessionEnd"):
            # A terminal can also report the previous prompt late, through a
            # newly launched hook. Reject it before invalidating live tickets.
            with self.server.store.lock:
                if self.server.store.claude_completions.superseded(event):
                    return {}
        if name in BOUNDARIES and event.get("source") != "compact":
            boundary = created
        self.boundaries[sid] = max(created, latest), boundary, name == "SessionEnd"
        self.boundaries.move_to_end(sid)
        if len(self.boundaries) > 128:
            self.boundaries.popitem(last=False)
        if not self.server.plugin_ready and (name == "SessionStart" or not latest):
            self.server.migration_requested.set()
        device = self.server.device
        # Read intentionally has no extra PreToolUse process. A fresh permission
        # event can retry a previous identical input after its batch ended.
        if name == "PermissionRequest" and event["tool_name"] == "Read" and created > latest:
            self.server.observe_hook(dict(event, hook_event_name="PreToolUse"), light=True)
        self.server.observe_hook(event, light=True)
        if name != "PermissionRequest" and not (name == "PreToolUse" and event["tool_name"] == QUESTION):
            return {}
        if not device or not device.interaction_ready():
            return {}
        ticket = secrets.token_hex(16)
        self.tickets[ticket] = now, device.interactions.generation, event
        if len(self.tickets) > 32:
            self.tickets.popitem(last=False)
        return {"ticket": ticket}

    def _interact(self, event, data, generation, peer_open):
        device = self.server.device
        if not device or not device.interaction_ready():
            return {}
        request = interaction_request(data, metadata=event)
        if not request or len(json.dumps(request, ensure_ascii=False).encode()) > INTERACTION_BODY_BYTES:
            return {}
        request["hook_event_name"] = event["hook_event_name"]

        def current():
            _, boundary, closed = self.boundaries.get(event["session_id"], (0, 0, True))
            return (not closed and event["created"] >= boundary
                    and device.interactions.generation == generation and peer_open())

        result = device.interactions.wait(request, device.interaction_ready, current)
        if not current():
            return {}
        decision = interaction_output(data, request, result)
        if decision:
            # A long tool may not emit its result for minutes. Retire the
            # waiting state without treating authorization as tool completion.
            self.server.store.touch_decided(event, result["action"])
        return decision or {}
