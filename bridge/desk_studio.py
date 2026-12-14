"""Bounded, in-memory Claude team and context state, scoped to a single terminal."""
from collections import OrderedDict, deque
import math
import re

from desk_interaction import opaque_field

WORKER_LIMIT = 8
SAMPLE_LIMIT = 12
WORKER_EVENTS = ("SubagentStart", "SubagentStop")
ROLE = re.compile(r"[A-Za-z0-9_.:-]{1,40}")


def percentage(number):
    if type(number) not in (int, float) or not 0 <= number <= 100 or not math.isfinite(number):
        raise ValueError("invalid context percentage")
    return int(number + .5)


class ClaudeStudio:
    def __init__(self):
        self.members = OrderedDict()
        self.samples = deque(maxlen=SAMPLE_LIMIT)
        self.compacting = False
        self.before = None
        self.after = None
        self.post_sample = None

    def sample(self, value):
        if self.compacting:
            # The CLI may redraw its status line before PostCompact arrives.
            self.post_sample = value
            return
        if self.before is not None and self.after is None:
            self.after = value
        if not self.samples or self.samples[-1] != value:
            self.samples.append(value)

    def observe(self, event, now):
        name = event["hook_event_name"]
        if name == "UserPromptSubmit":
            self.members = OrderedDict((key, member) for key, member in self.members.items()
                                       if member["ended"] is None or
                                       (member.get("background") and now - member["ended"] < 15))
        elif name == "Stop":
            # Background results can trigger an immediate automatic prompt.
            # Keep their just-finished cards visible across that boundary.
            for member in self.members.values():
                if member["ended"] is None:
                    member["background"] = True
        elif name == "PreCompact":
            self.compacting = True
            self.before = self.samples[-1] if self.samples else None
            self.after = self.post_sample = None
        elif name == "PostCompact" or (name == "SessionStart" and event.get("source") == "compact"):
            self.compacting = False
            if self.post_sample is not None and self.post_sample != self.before:
                self.sample(self.post_sample)
            self.post_sample = None
        elif name in ("SessionEnd", "StopFailure"):
            self.members.clear()
            self.compacting = False

    def worker(self, event, tool, preview, now):
        key = opaque_field(event, "worker_id")
        name = event["hook_event_name"]
        member = self.members.get(key)
        if not key:
            return False
        if name == "SubagentStart":
            if member:
                return False
            if len(self.members) >= WORKER_LIMIT:
                finished = next((k for k, m in self.members.items() if m["ended"] is not None), None)
                if finished is None:
                    return False
                del self.members[finished]
            role = event.get("role")
            self.members[key] = {
                "id": key, "role": role if isinstance(role, str) and ROLE.fullmatch(role) else "Agent",
                "state": "thinking", "tool": "", "preview": "", "started": now, "ended": None, "use": "",
            }
            return True
        if not member or member["ended"] is not None:
            return False  # Includes unpaired internal suggestion agents.
        use = opaque_field(event, "tool_use_id")
        if name == "SubagentStop":
            member.update(state="done", ended=now)
        elif name in ("PreToolUse", "PermissionRequest"):
            waiting = name == "PermissionRequest" or tool == "AskUserQuestion"
            member.update(tool=tool, preview=preview.encode()[:160].decode("utf-8", "ignore"),
                          state="waiting" if waiting else "working", use=use)
        elif name in ("PostToolUse", "PostToolUseFailure"):
            if use and member["use"] and member["use"] != use:
                return False
            member.update(state="error" if name.endswith("Failure") else "thinking")
        elif name == "PostToolBatch":
            member.update(state="thinking")
        else:
            return False
        return True

    def display(self, record, now):
        if not record["connected"]:
            return
        if self.samples or self.compacting:
            context = {"samples": list(self.samples), "compacting": self.compacting}
            if self.before is not None:
                context["before"] = self.before
                if self.after is not None:
                    context["after"] = self.after
            record["context"] = context
        if not self.members:
            return
        rows = []
        for member in sorted(self.members.values(), key=lambda m: m["ended"] is not None):
            end = member["ended"] if member["ended"] is not None else now
            row = {field: member[field] for field in ("id", "role", "state", "tool", "preview")}
            row["elapsed_seconds"] = min(31536000, max(0, int(end - member["started"])))
            rows.append(row)
            if row["state"] == "waiting":
                record.update(state="waiting", action="小队等待确认")
        record["workers"] = rows
