"""Aggregate local agent activity using timestamps, counters, model IDs and opaque identifiers."""

from collections import Counter, OrderedDict
from datetime import datetime, timedelta
import json
import os
from pathlib import Path
import re
import time

from desk_hook import opaque_id
from claude_log import ClaudeLogUpdate, open_transcript


PROVIDERS = ("codex", "claude")
DAY_MS = 86400000
RETAIN_MS = 2 * DAY_MS
TOKEN_HISTORY_DAYS = 30
MAX_HISTORY_MODELS = 32
MAX_RECORD = 4 * 1024 * 1024
HISTORY_INTERVAL = 5
MAX_TOKEN_COUNT = (1 << 53) - 1
OPAQUE_TURN = re.compile(r"[a-f0-9]{24}")
MODEL_ID = re.compile(r"[A-Za-z0-9][A-Za-z0-9._:/+-]{0,62}")
UUID_PATTERN = r"[a-f0-9]{8}(?:-[a-f0-9]{4}){3}-[a-f0-9]{12}"
SESSION_FILE = re.compile(rf"({UUID_PATTERN})(?:_({UUID_PATTERN}))?\.jsonl$")
SUBAGENT_FILE = re.compile(r"agent-[A-Za-z0-9_-]+\.jsonl$")
CLAUDE_TOKEN_FIELDS = ("input_tokens", "cache_creation_input_tokens", "cache_read_input_tokens", "output_tokens")


def timestamp_ms(value):
    if not isinstance(value, str) or len(value) > 64:
        return None
    try:
        stamp = datetime.fromisoformat(value.replace("Z", "+00:00"))
        return int(stamp.timestamp() * 1000) if stamp.tzinfo is not None else None
    except (ValueError, OverflowError, OSError):
        return None


def local_date(epoch_ms):
    return datetime.fromtimestamp(epoch_ms / 1000).date()


def token_retention_start(epoch_ms):
    # Keep the day preceding the displayed window for responses that span
    # midnight and must still deduplicate against their first record.
    first_day = local_date(epoch_ms) - timedelta(days=TOKEN_HISTORY_DAYS)
    return int(datetime.combine(first_day, datetime.min.time()).timestamp() * 1000)


def valid_token_count(value):
    return type(value) is int and 0 <= value <= MAX_TOKEN_COUNT


def model_id(value):
    return value if isinstance(value, str) and MODEL_ID.fullmatch(value) else ""


def codex_token_count(usage):
    if not isinstance(usage, dict):
        return None
    if "input_tokens" in usage or "output_tokens" in usage:
        # The cached-input and reasoning counters are already included. Input
        # plus output also excludes Codex's synthetic full-context marker.
        input_tokens, output_tokens = usage.get("input_tokens"), usage.get("output_tokens")
        if valid_token_count(input_tokens) and valid_token_count(output_tokens):
            total = input_tokens + output_tokens
            return total if total <= MAX_TOKEN_COUNT else None
        return None
    reported = usage.get("total_tokens")
    return reported if valid_token_count(reported) else None


def claude_token_usage(row):
    message = row.get("message")
    if row.get("type") != "assistant" or not isinstance(message, dict) or message.get("model") == "<synthetic>":
        return None
    identifier, usage = message.get("id"), message.get("usage")
    if (not isinstance(identifier, str) or not identifier.isascii() or not 0 < len(identifier) <= 4096
            or not isinstance(usage, dict)):
        return None
    parts = tuple(usage.get(field) for field in CLAUDE_TOKEN_FIELDS)
    if not any(part is not None for part in parts) or any(part is not None and not valid_token_count(part) for part in parts):
        return None
    return opaque_id("claude:" + identifier), tuple(part or 0 for part in parts), model_id(message.get("model"))


class DailyCompletions:
    def __init__(self, path=None):
        self.path = path
        self.records = {agent: {} for agent in PROVIDERS}
        self.tokens = {}
        # Only in-flight/recent fragments need component-wise maxima. The
        # durable ledger and model history contain a single aggregate per id.
        self._partial = OrderedDict()
        self.token_totals = {}
        self.tokens_pruned_before = None
        self.dirty = False
        if path is None:
            return
        try:
            with path.open(encoding="utf-8") as file:
                saved = json.load(file)
        except (OSError, ValueError, RecursionError):
            return
        if not isinstance(saved, dict):
            return
        for agent, records in self.records.items():
            values = saved.get(agent)
            if isinstance(values, dict):
                records.update({key: value for key, value in values.items()
                                if OPAQUE_TURN.fullmatch(key) and isinstance(value, list) and len(value) == 2
                                and type(value[0]) is int and type(value[1]) is bool})
        tokens = saved.get("tokens")
        if isinstance(tokens, dict):
            for key, value in tokens.items():
                if not OPAQUE_TURN.fullmatch(key) or not isinstance(value, list) or len(value) not in (2, 3):
                    continue
                stamp, parts = value[:2]
                model = model_id(value[2]) if len(value) == 3 else ""
                if (type(stamp) is int and isinstance(parts, list) and len(parts) in (1, 4)
                        and all(valid_token_count(part) for part in parts)):
                    try:
                        if len(parts) == 4:  # Migrate the old component ledger to totals.
                            self.dirty = True
                            parts = [min(sum(parts), MAX_TOKEN_COUNT)]
                        self._adjust_token_total(stamp, parts, model, 1)
                    except (ValueError, OverflowError, OSError):
                        continue
                    self.tokens[key] = stamp, tuple(parts), model

    def add(self, agent, session_id, turn_id, completed_ms, now_ms, *, logged=False):
        if (not isinstance(turn_id, str) or not OPAQUE_TURN.fullmatch(turn_id)
                or type(completed_ms) is not int or not now_ms - RETAIN_MS <= completed_ms <= now_ms + 5000):
            return
        key = opaque_id(session_id + turn_id)
        records = self.records[agent]
        previous = records.get(key)
        # Prefer a transcript timestamp over hook delivery time. Within the same
        # prompt, a later successful response can end an automatic continuation.
        if previous is None or (logged and (not previous[1] or completed_ms > previous[0])):
            records[key] = [completed_ms, logged]
            self.dirty = True

    def snapshot(self, epoch_ms):
        day = local_date(epoch_ms)
        return {"date": day.isoformat(),
                **{agent: sum(abs(stamp - epoch_ms) < RETAIN_MS and local_date(stamp) == day
                              for stamp, _ in records.values()) for agent, records in self.records.items()}}

    def add_token_usage(self, key, epoch_ms, parts, model, now_ms):
        if not token_retention_start(now_ms) <= epoch_ms <= now_ms + 5000:
            return
        if len(parts) == 4:
            # Replaying an old log can deliver an output-only update. Keep
            # the stored total as a floor until all components have arrived.
            prior = self._partial.get(key, (0, 0, 0, 0))
            merged = tuple(max(old, new) for old, new in zip(prior, parts))
            self._partial[key] = merged
            self._partial.move_to_end(key)
            if len(self._partial) > 512:
                self._partial.popitem(last=False)
            parts = (min(sum(merged), MAX_TOKEN_COUNT),)
        previous = self.tokens.get(key)
        if previous:
            old_stamp, old_parts, old_model = previous
            if len(old_parts) != len(parts):
                return
            parts = tuple(max(old, new) for old, new in zip(old_parts, parts))
            epoch_ms = min(old_stamp, epoch_ms)
            # A replay can fill in a model absent from an older ledger entry.
            model = old_model or model
        if previous != (epoch_ms, parts, model):
            if previous is not None:
                self._adjust_token_total(*previous, -1)
            self.tokens[key] = (epoch_ms, parts, model)
            self._adjust_token_total(epoch_ms, parts, model, 1)
            self.dirty = True

    def _adjust_token_total(self, epoch_ms, parts, model, direction):
        day = local_date(epoch_ms)
        totals = self.token_totals.setdefault(day, Counter())
        totals[model] += direction * sum(parts)
        if not totals[model]:
            del totals[model]
        if not totals:
            del self.token_totals[day]

    def token_snapshot(self, epoch_ms):
        day = local_date(epoch_ms)
        total = sum(self.token_totals.get(day, {}).values())
        return {"date": day.isoformat(), "total": min(total, MAX_TOKEN_COUNT)}

    def token_history(self, epoch_ms):
        today = local_date(epoch_ms)
        dates = [today - timedelta(days=offset) for offset in reversed(range(TOKEN_HISTORY_DAYS))]
        window = Counter()
        for day in dates:
            window.update(self.token_totals.get(day, {}))
        unknown = [""] if window.get("") else []
        known = sorted((model for model in window if model), key=lambda model: (-window[model], model))
        slots = MAX_HISTORY_MODELS - len(unknown)
        overflow = known[slots - 1:] if len(known) > slots else []
        models = (known[:slots - 1] if overflow else known) + unknown
        history = []
        for day in dates:
            totals = self.token_totals.get(day, {})
            counts = [min(totals.get(model, 0), MAX_TOKEN_COUNT) for model in models]
            if overflow:
                counts.append(min(sum(totals.get(model, 0) for model in overflow), MAX_TOKEN_COUNT))
            history.append({"date": day.isoformat(), "tokens": counts})
        return {"models": models + (["*"] if overflow else []), "days": history}

    def flush(self, write_atomic, now_ms):
        if self.path is None:
            return
        for records in self.records.values():
            for key, (stamp, _) in list(records.items()):
                if stamp < now_ms - RETAIN_MS:
                    del records[key]
                    self.dirty = True
        retention_start = token_retention_start(now_ms)
        if self.tokens_pruned_before != retention_start:
            for key, record in list(self.tokens.items()):
                stamp = record[0]
                if stamp < retention_start:
                    del self.tokens[key]
                    self._partial.pop(key, None)
                    self._adjust_token_total(*record, -1)
                    self.dirty = True
            self.tokens_pruned_before = retention_start
        if self.dirty:
            write_atomic(self.path, {**self.records, "tokens": self.tokens})
            self.dirty = False


class CompletionTail:
    def __init__(self, agent, session_id):
        self.agent = agent
        self.session_id = session_id
        self.file_id = None
        self.observed_size = 0
        self.offset = 0
        self.skip = False
        self.interactive = False
        self.prompt = None
        self.tokens_enabled = False
        self.forked = False
        self.own_start = None
        self.cumulative = None
        self.inherited = False
        self.token_epoch = 0
        self.active_turn = None
        self.active_model = ""
        self.turn_models = {}
        self.last_codex_response = None

    def read(self, row):
        if not isinstance(row, dict):
            return None
        kind = row.get("type")
        if self.agent == "codex":
            payload = row.get("payload")
            if not isinstance(payload, dict):
                return None
            if kind == "session_meta" and self.offset == 0:
                self.interactive = (payload.get("source") in ("cli", "vscode")
                                    and payload.get("id", payload.get("session_id")) == self.session_id)
            if (self.interactive and kind == "event_msg"
                    and payload.get("type") in ("task_complete", "turn_completed")):
                return payload.get("turn_id")
        elif (row.get("isSidechain") is not True and not row.get("agentId") and not row.get("parent_tool_use_id")
              and row.get("sessionId") == self.session_id):
            message = row.get("message")
            if not isinstance(message, dict):
                return None
            if kind == "user" and row.get("isMeta") is not True:
                content = message.get("content")
                tool_result = isinstance(content, list) and any(isinstance(part, dict) and part.get("type") == "tool_result"
                                                               for part in content)
                if not tool_result:
                    self.prompt = row.get("promptId") or row.get("uuid")
            if (kind == "assistant" and message.get("stop_reason") in ("end_turn", "stop_sequence")
                    and message.get("model") != "<synthetic>" and row.get("isApiErrorMessage") is not True):
                return row.get("promptId") or self.prompt
        return None

    def read_codex_usage(self, row):
        kind, payload = row.get("type"), row.get("payload")
        if not isinstance(payload, dict):
            return None
        if kind == "session_meta" and self.offset == 0:
            self.tokens_enabled = payload.get("id", payload.get("session_id")) == self.session_id
            self.forked = bool(payload.get("forked_from_id"))
            boundary = payload.get("subagent_history_start_ordinal")
            referenced = isinstance(payload.get("history_base"), dict)
            if type(boundary) is not int and not referenced:
                boundary = payload.get("forked_from_ordinal_exclusive")
            if type(boundary) is int and boundary >= 0:
                self.own_start = boundary
            if self.forked and self.own_start is None and not referenced:
                # Older copied forks can rewrite the inherited timestamps and
                # have no local boundary that we can attribute with confidence.
                self.tokens_enabled = False
        if not self.tokens_enabled:
            return None
        ordinal = row.get("ordinal")
        if self.own_start is not None and type(ordinal) is not int:
            return None
        inherited = self.own_start is not None and ordinal < self.own_start
        event = payload.get("type") if kind == "event_msg" else kind
        if event != "token_count":
            if not inherited:
                self.read_codex_model(event, payload, row.get("timestamp"))
            return None

        info = payload.get("info")
        if not isinstance(info, dict):
            return None
        usage = info.get("total_token_usage")
        count = codex_token_count(usage)
        if count is None:
            return None

        if inherited:
            self.cumulative = count
            self.inherited = True
            return None
        stamp = timestamp_ms(row.get("timestamp"))
        last_usage = info.get("last_token_usage")
        last = codex_token_count(last_usage)
        response, self.last_codex_response = self.last_codex_response, None
        previous = self.cumulative
        reported = usage.get("total_tokens")
        if count == 0 and valid_token_count(reported) and reported > 0 and reported == info.get("model_context_window"):
            if previous != 0:
                self.token_epoch = stamp if stamp is not None else self.offset
            self.cumulative = 0
            self.inherited = False
            return None
        if self.inherited:
            if count == last and count != previous:
                previous = 0
            self.inherited = False
        if previous is None:
            # The first physical snapshot may start with a restored baseline.
            # Only the last reported request is attributable at that timestamp.
            previous = count if self.forked else 0
            if last is not None and last <= count:
                previous = count - last
        if count <= previous:
            self.cumulative = previous
            return None
        self.cumulative = count
        if stamp is not None:
            delta = count - previous
            model = ""
            if last is None or last == delta:
                explicit = last_usage.get("model") if isinstance(last_usage, dict) else None
                model = model_id(explicit) or model_id(info.get("model")) or model_id(payload.get("model"))
                if not model:
                    if response and response[0] == delta and abs(response[1] - stamp) <= 5000:
                        model = response[2]
                    else:
                        model = self.active_model
            key = opaque_id(f"codex:{self.session_id}:{self.token_epoch}:{count}")
            return key, stamp, (delta,), model
        return None

    def read_codex_model(self, event, payload, timestamp):
        turn = payload.get("turn_id")
        if not isinstance(turn, str) or len(turn) > 4096:
            turn = None
        if event == "turn_context":
            self.active_turn = turn
            self.active_model = model_id(payload.get("model"))
            if turn is not None:
                self.turn_models[turn] = self.active_model
        elif event in ("task_started", "turn_started") and turn != self.active_turn:
            self.active_turn = turn
            self.active_model = self.turn_models.get(turn, "")
        elif event in ("task_complete", "turn_completed", "turn_aborted", "task_failed") and turn == self.active_turn:
            self.active_turn = None
            self.active_model = ""
        elif event == "model_reroute" and self.active_turn is not None:
            self.active_model = model_id(payload.get("to_model"))
            self.turn_models[self.active_turn] = self.active_model
        elif event == "token_usage_record":
            usage = payload.get("usage")
            count = codex_token_count(usage)
            stamp = timestamp_ms(timestamp)
            if count is not None and stamp is not None:
                explicit = model_id(usage.get("model")) or model_id(payload.get("model"))
                self.last_codex_response = count, stamp, explicit or self.turn_models.get(turn, "")

    def changed(self, st):
        # A writer may refresh mtime just by closing the file. Don't replay a
        # large append-only log or repeatedly reopen its unfinished last line.
        return self.file_id != (st.st_dev, st.st_ino) or self.observed_size != st.st_size

    def poll(self, path, start_ms, stopped, *, observe_usage=None, usage_start_ms=None,
             count_completion=True, live=None):
        if usage_start_ms is None:
            usage_start_ms = start_ms
        with open_transcript(path) as stream:
            st = os.fstat(stream.fileno())
            identity = (st.st_dev, st.st_ino)
            if identity != self.file_id or st.st_size < self.observed_size:
                if self.file_id is not None and live is not None:
                    live.boundary = True
                self.__init__(self.agent, self.session_id)
                self.file_id = identity
            stream.seek(self.offset)
            # Stop at the size seen on entry, even if the CLI keeps appending.
            # A partial line stays at its original offset until its size changes.
            while not stopped.is_set() and self.offset < st.st_size:
                line = stream.readline(min(MAX_RECORD + 1, st.st_size - self.offset))
                if not line:
                    break
                self.skip |= len(line) > MAX_RECORD
                if not line.endswith(b"\n") and not self.skip:
                    break
                if line.endswith(b"\n"):
                    if not self.skip:
                        try:
                            row = json.loads(line)
                            turn = self.read(row) if count_completion else None
                        except (ValueError, RecursionError):
                            row = None
                            turn = None
                        if (observe_usage is not None or live is not None) and isinstance(row, dict):
                            if self.agent == "codex":
                                usage = self.read_codex_usage(row)
                            else:
                                response = claude_token_usage(row)
                                stamp = timestamp_ms(row.get("timestamp")) if response else None
                                usage = (response[0], stamp, response[1], response[2]) if stamp is not None else None
                                if live is not None and count_completion and row.get("sessionId") == self.session_id:
                                    live.observe(row, self.prompt, response)
                            if observe_usage is not None and usage is not None and usage[1] >= usage_start_ms:
                                observe_usage(*usage)
                        if isinstance(turn, str) and 0 < len(turn) <= 4096:
                            completed_ms = timestamp_ms(row.get("timestamp"))
                            if completed_ms is not None and completed_ms >= start_ms:
                                yield self.agent, self.agent + "-" + opaque_id(self.session_id), opaque_id(turn), completed_ms
                    self.skip = False
                self.offset = stream.tell()
            self.observed_size = st.st_size


def follow_completions(codex_root, claude_root, publish, ready, stopped, *,
                       observe_usage=None, codex_archive=None, claude_targets=None, publish_claude=None):
    sources = [("codex", codex_root, "**/rollout-*.jsonl", True),
               ("claude", claude_root, "*/*.jsonl", True)]
    if observe_usage is not None:
        sources += [("codex", codex_archive, "**/rollout-*.jsonl", False),
                    ("claude", claude_root, "*/*/subagents/agent-*.jsonl", False)]
    tails = {}
    initial = True
    while not stopped.is_set():
        now = time.time_ns() // 1000000
        # Keep the previous local day's metadata for midnight and delayed hooks.
        start_ms = now - RETAIN_MS
        earliest_ms = token_retention_start(now) if observe_usage is not None else start_ms
        for agent, root, pattern, completions in sources:
            if root is None:
                continue
            # No new polling timer, file open or parse for context. Capture
            # live cards after any long Codex backfill, before this scan.
            targets = (claude_targets() if agent == "claude" and completions
                       and claude_targets and publish_claude else {})
            for path in root.glob(pattern):
                if stopped.is_set():
                    return
                match = SESSION_FILE.search(path.name)
                if match:
                    session_id = match[1]
                    count_completion = completions and match[2] is None
                elif agent == "claude" and not completions and SUBAGENT_FILE.fullmatch(path.name):
                    session_id = path.parent.parent.name
                    count_completion = False
                else:
                    continue
                try:
                    stat = path.stat()
                    if stat.st_mtime * 1000 < earliest_ms:
                        tails.pop(path, None)
                        continue
                    tail = tails.get(path)
                    if tail is None:
                        tail = tails[path] = CompletionTail(agent, session_id)
                    if not tail.changed(stat):
                        continue
                    live = None
                    if targets and agent == "claude" and count_completion and path.stem == session_id:
                        sid = "claude-" + opaque_id(session_id)
                        if sid in targets:
                            live = ClaudeLogUpdate(targets[sid])
                    publish(tail.poll(path, start_ms, stopped, observe_usage=observe_usage, usage_start_ms=earliest_ms,
                                      count_completion=count_completion, live=live))
                    if live is not None and (live.samples or live.tools or live.boundary):
                        publish_claude(sid, live)
                except OSError:
                    continue
        if initial:
            ready()
            initial = False
        stopped.wait(HISTORY_INTERVAL)
