"""Bounded, in-memory context history and Claude teams, scoped to a single terminal."""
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


class ContextHistory:
    def __init__(self):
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

    def mark_compaction(self):
        self.before = self.samples[-1] if self.samples else None
        self.after = self.post_sample = None

    def snapshot(self):
        if not self.samples and not self.compacting:
            return None
        context = {"samples": list(self.samples), "compacting": self.compacting}
        if self.before is not None:
            context["before"] = self.before
            if self.after is not None:
                context["after"] = self.after
        return context

    def restore_rollout(self, value):
        # A follower may replay a whole rollout on its first poll. Accept only
        # bounded percentages from /hook, never arbitrary JSON from the log.
        if not isinstance(value, dict):
            return
        samples = value.get("samples")
        if not isinstance(samples, list) or len(samples) > SAMPLE_LIMIT:
            return
        before, after = value.get("before"), value.get("after")
        values = samples + [n for n in (before, after) if n is not None]
        if any(type(n) is not int or not 0 <= n <= 100 for n in values):
            return
        self.samples = deque(samples, maxlen=SAMPLE_LIMIT)
        self.before, self.after = before, after if before is not None else None


class ClaudeStudio(ContextHistory):
    def __init__(self):
        super().__init__()
        self.members = OrderedDict()
        self.log_samples = OrderedDict()

    def sample(self, value):
        # The status line knows the CLI's actual denominator. Never mix its
        # percentages with a trend scaled to recent input counts.
        self.log_samples.clear()
        super().sample(value)

    def observe_inputs(self, update):
        if self.samples or self.compacting or self.post_sample is not None:
            return
        if update.boundary:
            self.log_samples.clear()
        for key, tokens in update.samples:
            self.log_samples[key] = tokens
            if len(self.log_samples) > SAMPLE_LIMIT:
                self.log_samples.popitem(last=False)

    def snapshot(self):
        if not self.log_samples:
            return super().snapshot()
        values = list(self.log_samples.values())
        peak = max(values)
        # A single bounded hex string avoids a cJSON allocation for each
        # point on the panel. These are heights, not window percentages.
        heights = bytes((n * 100 + peak // 2) // peak for n in values)
        return {"tokens": values[-1], "peak": peak, "compacting": self.compacting,
                "trend_hex": heights.hex()}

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
            self.mark_compaction()
        elif name == "PostCompact" or (name == "SessionStart" and event.get("source") == "compact"):
            self.compacting = False
            self.log_samples.clear()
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
            if not member["use"]:
                member.update(tool=tool, preview=preview.encode()[:160].decode("utf-8", "ignore"))
            member.update(state="error" if name.endswith("Failure") else "thinking")
            member["use"] = ""
        elif name == "PostToolBatch":
            member.update(state="thinking")
        else:
            return False
        return True

    def display(self, record, now):
        if not record["connected"]:
            return
        if context := self.snapshot():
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
