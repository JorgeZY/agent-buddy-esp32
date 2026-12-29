"""One-shot Claude replies for the attached USB display."""

from collections import deque
from collections.abc import Callable
from dataclasses import dataclass
import hmac
import math
import os
from pathlib import Path
import re
import secrets
import tempfile
import threading
import time

from desk_detail import display_preview


MAX_INTERACTIONS = 8
INTERACTION_TIMEOUT = 25
INTERACTION_BODY_BYTES = 16 * 1024
REQUEST_ID = re.compile(r"[a-f0-9]{32}")
MAC = re.compile(r"[a-f0-9]{64}")
SESSION_ID = re.compile(r"claude-[a-f0-9]{24}")
OPAQUE_ID = re.compile(r"[a-f0-9]{24}")
APPROVAL_TOOLS = ("Bash", "PowerShell", "Read", "Write", "Edit")
DEVICE_REPLY = re.compile(rb"interaction ([a-f0-9]{32}) (allow|deny|handoff|answer)(?: ([1-9a-f]{1,4}))?")


def interaction_key_path(port):
    home = Path(os.environ.get("CLAUDE_CONFIG_DIR") or Path.home() / ".claude").expanduser()
    return home / f".agent-desk-interaction-{port}.key"


def read_interaction_key(port):
    path = interaction_key_path(port)
    try:
        if path.is_symlink() or not path.is_file() or (os.name != "nt" and path.stat().st_mode & 0o077):
            return None
        with path.open("rb") as stream:
            key = stream.read(33)
    except OSError:
        return None
    return key if len(key) == 32 else None


def publish_interaction_key(port, key):
    path = interaction_key_path(port)
    path.parent.mkdir(parents=True, exist_ok=True, mode=0o700)
    temp = None
    try:
        with tempfile.NamedTemporaryFile(dir=path.parent, prefix=path.name + ".", delete=False) as stream:
            temp = Path(stream.name)
            stream.write(key)
        os.replace(temp, path)
    finally:
        if temp is not None:
            temp.unlink(missing_ok=True)


def clear_interaction_key(port, key):
    if key is not None and read_interaction_key(port) == key:
        interaction_key_path(port).unlink(missing_ok=True)


def interaction_mac(key, scope, nonce, body):
    content = scope.encode("ascii") + b"\0" + nonce.encode("ascii") + b"\0" + body
    return hmac.digest(key, content, "sha256").hex()


def display_text(value, maximum, *, empty=False):
    if (not isinstance(value, str) or len(value.encode("utf-8")) > maximum
            or (not empty and not value.strip()) or display_preview(value) != value):
        raise ValueError("invalid display text")
    return value


def questions_for_display(value):
    if not isinstance(value, list) or not 1 <= len(value) <= 4:
        raise ValueError("invalid questions")
    questions = []
    for question in value:
        if not isinstance(question, dict) or type(question.get("multi_select")) is not bool:
            raise ValueError("invalid question")
        options = question.get("options")
        if not isinstance(options, list) or not 2 <= len(options) <= 4:
            raise ValueError("invalid options")
        choices = []
        for option in options:
            if not isinstance(option, dict):
                raise ValueError("invalid option")
            choices.append({"label": display_text(option.get("label"), 128),
                            "description": display_text(option.get("description", ""), 256, empty=True)})
        if len({choice["label"] for choice in choices}) != len(choices):
            raise ValueError("ambiguous options")
        questions.append({"text": display_text(question.get("text"), 512),
                          "multi_select": question["multi_select"], "options": choices})
    if len({question["text"] for question in questions}) != len(questions):
        raise ValueError("ambiguous questions")
    return questions


@dataclass
class PendingInteraction:
    display: dict
    deadline: float
    peer_open: Callable[[], bool]
    turn: str
    tool_use: str
    tool_input: str
    reply: dict | None = None


def opaque_field(value, name):
    item = value.get(name)
    return item if isinstance(item, str) and OPAQUE_ID.fullmatch(item) else ""


class ClaudeCompletions:
    """Bounded cancellation history for status and signed hooks arriving out of order.

    Call under the owning store's lock. Only opaque identities are retained.
    Matching an input can cancel a stale prompt but can never authorize a reply.
    """
    def __init__(self):
        self.prompts = deque(maxlen=64)
        self.turns = deque(maxlen=64)
        self.calls = deque(maxlen=256)

    def superseded(self, event):
        """Only reject an end notice we can tie to a known, older prompt."""
        sid, turn = event.get("session_id"), opaque_field(event, "turn_id")
        if not turn or (sid, turn) not in self.turns:
            return False
        latest = next((pid for session, pid in reversed(self.prompts) if session == sid), None)
        return latest is not None and latest != turn

    def finished(self, payload):
        name = payload.get("hook_event_name")
        turn = opaque_field(payload, "turn_id")
        key = (payload.get("session_id"), turn)
        use = opaque_field(payload, "tool_use_id")
        argument = opaque_field(payload, "tool_input_id")
        if turn and key in self.turns:
            return True
        if name in ("PostToolUse", "PostToolUseFailure", "PostToolBatch"):
            return False
        if use:
            return (key, "use", use) in self.calls
        return bool(name != "PreToolUse" and turn and argument and (key, "input", argument) in self.calls)

    def observe(self, event):
        name = event.get("hook_event_name")
        turn = opaque_field(event, "turn_id")
        key = (event.get("session_id"), turn)
        if name == "UserPromptSubmit" and turn:
            previous = next((item for item in reversed(self.prompts) if item[0] == key[0]), None)
            if previous and previous != key and previous not in self.turns:
                self.turns.append(previous)
            self.prompts.append(key)
            return
        if name in ("Stop", "StopFailure", "SessionEnd"):
            if turn and key not in self.turns:
                self.turns.append(key)
            return
        if name == "PreToolUse":
            # Claude's PermissionRequest may lack a use ID. A new invocation
            # can legitimately retry the same arguments in the same turn.
            previous = (key, "input", opaque_field(event, "tool_input_id"))
            if not self.finished(event) and previous in self.calls:
                self.calls.remove(previous)
            return
        if name not in ("PostToolUse", "PostToolUseFailure", "PostToolBatch"):
            return
        for kind in ("use", "input"):
            ids = (event.get(f"completed_tool_{kind}s") if name == "PostToolBatch"
                   else [event.get(f"tool_{kind}_id")])
            if not isinstance(ids, list) or (kind == "input" and not turn):
                continue
            for value in ids:
                item = (key, kind, value)
                if isinstance(value, str) and OPAQUE_ID.fullmatch(value) and item not in self.calls:
                    self.calls.append(item)


class DeskInteractions:
    def __init__(self, clock=time.monotonic):
        self.clock = clock
        self.changed = threading.Condition()
        self.pending = {}
        self.generation = 0
        self.completed = ClaudeCompletions()

    def wait(self, payload, available, peer_open):
        if not isinstance(payload, dict):
            raise ValueError("interaction object required")
        sid = payload.get("session_id")
        if not isinstance(sid, str) or not SESSION_ID.fullmatch(sid):
            raise ValueError("invalid Claude session")
        display = {"session_id": sid, "project": display_text(payload.get("project"), 127),
                   "kind": payload.get("kind")}
        if display["kind"] == "approval" and payload.get("tool") in APPROVAL_TOOLS:
            display.update(tool=payload["tool"], detail=display_text(payload.get("detail"), 1536))
            if payload.get("preview"):
                preview = display_text(payload["preview"], 512)
                if preview not in display["detail"]:
                    raise ValueError("unrelated approval preview")
                display["preview"] = preview
        elif display["kind"] == "question":
            display["questions"] = questions_for_display(payload.get("questions"))
        else:
            raise ValueError("unsupported interaction")

        tool_use = opaque_field(payload, "tool_use_id")
        with self.changed:
            if not available() or len(self.pending) >= MAX_INTERACTIONS or self.completed.finished(payload):
                return None
            if tool_use and any(item.display["session_id"] == sid and item.tool_use == tool_use
                                for item in self.pending.values()):
                return None
            request_id = secrets.token_hex(16)
            display["id"] = request_id
            item = PendingInteraction(display, self.clock() + INTERACTION_TIMEOUT, peer_open,
                                      opaque_field(payload, "turn_id"), tool_use,
                                      opaque_field(payload, "tool_input_id"))
            self.pending[request_id] = item
            try:
                while request_id in self.pending and available() and peer_open():
                    remaining = item.deadline - self.clock()
                    if item.reply is not None:
                        return item.reply
                    if remaining <= 0:
                        break
                    self.changed.wait(min(remaining, .15))
            finally:
                self.pending.pop(request_id, None)
        return None

    def display_entries(self):
        with self.changed:
            now = self.clock()
            # Send a relative deadline over USB only. Repeated frames must not
            # restart the hook's timeout, even before the board clock is set.
            return [dict(item.display, remaining_ms=min(INTERACTION_TIMEOUT * 1000, math.ceil((item.deadline - now) * 1000)))
                    for item in self.pending.values()
                    if item.reply is None and item.deadline > now and item.peer_open()]

    def resolve_device_line(self, line):
        match = DEVICE_REPLY.fullmatch(line)
        if not match:
            return
        request_id, action, digits = match.groups()
        action = action.decode("ascii")
        with self.changed:
            item = self.pending.get(request_id.decode("ascii"))
            if not item or item.reply is not None or item.deadline <= self.clock() or not item.peer_open():
                return
            questions = item.display.get("questions")
            reply = {"action": action}
            if action == "answer":
                if not digits or not questions or len(digits) != len(questions):
                    return
                masks = [int(digit, 16) for digit in digits.decode("ascii")]
                if any(mask >= 1 << len(question["options"])
                       or (not question["multi_select"] and mask.bit_count() != 1)
                       for mask, question in zip(masks, questions)):
                    return
                reply["masks"] = masks
            elif digits or (questions and action != "handoff"):
                return
            item.reply = reply
            self.changed.notify_all()

    def release(self, ids):
        with self.changed:
            for request_id in ids:
                self.pending.pop(request_id, None)
            self.changed.notify_all()

    def disconnect(self):
        with self.changed:
            self.generation += 1
            self.pending.clear()
            self.changed.notify_all()

    def observe(self, event):
        if event.get("agent") != "claude":
            return
        name = event.get("hook_event_name")
        if name in ("Stop", "StopFailure") and event.get("subagent") is True:
            return
        if name not in ("PreToolUse", "PostToolUse", "PostToolUseFailure", "PostToolBatch", "Stop", "StopFailure",
                        "SessionEnd", "UserPromptSubmit", "SessionStart"):
            return
        sid, turn = event.get("session_id"), opaque_field(event, "turn_id")
        tool_use, tool_input = opaque_field(event, "tool_use_id"), opaque_field(event, "tool_input_id")
        with self.changed:
            if name in ("SessionEnd", "Stop", "StopFailure") and self.completed.superseded(event):
                return
            self.completed.observe(event)
            if name == "PreToolUse":
                return
            if name == "UserPromptSubmit":
                # Status and interaction hooks can arrive in either order.
                self.release([key for key, item in self.pending.items()
                              if item.display["session_id"] == sid and turn and item.turn and item.turn != turn])
                return
            if name == "SessionStart" and event.get("source") not in ("clear", "resume", "startup"):
                return
            matches = {key: item for key, item in self.pending.items()
                       if item.display["session_id"] == sid and item.reply is None
                       and (name in ("SessionStart", "SessionEnd") or not turn or not item.turn or item.turn == turn)}
            if name == "PostToolBatch":
                completed = event.get("completed_tool_inputs")
                uses = event.get("completed_tool_uses")
                self.release([key for key, item in matches.items()
                              if (item.tool_use and isinstance(uses, list) and item.tool_use in uses)
                              or (not item.tool_use and item.tool_input and isinstance(completed, list)
                                  and item.tool_input in completed)])
            elif name in ("PostToolUse", "PostToolUseFailure"):
                exact = [key for key, item in matches.items() if tool_use and item.tool_use == tool_use]
                # Claude's PermissionRequest omits tool_use_id. A unique matching input
                # can dismiss its card, but is never used to deliver or authorize a reply.
                inferred = [key for key, item in matches.items()
                            if not item.tool_use and tool_input and item.tool_input == tool_input]
                self.release(exact or (inferred if len(inferred) == 1 else ()))
            else:
                self.release(matches)
