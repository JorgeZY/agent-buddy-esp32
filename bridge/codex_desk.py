#!/usr/bin/env python3
"""Follow local Codex rollouts and forward only bounded status to Agent Desk."""

import argparse
import json
import os
from pathlib import Path
import re
import sys
import time
import urllib.request
from uuid import UUID

from desk_daily import timestamp_ms, valid_token_count
from desk_detail import tool_preview
from desk_hook import CODEX_STALE_EVENT, limited, opaque_id, sanitize_event
from desk_studio import ContextHistory


MAX_RECORD = 4 * 1024 * 1024
PUBLISH_INTERVAL = 10
ACTIVE_STALE_AFTER = 120
DISCOVERY_MAX_AGE = 30 * 60
DISCOVERY_INTERVAL = 5
DISCOVERY_LIMIT = 30
ROLLOUT_ID = re.compile(r"-([0-9a-f]{8}-(?:[0-9a-f]{4}-){3}[0-9a-f]{12})\.jsonl$")
TOOL_CALLS = ("function_call", "custom_tool_call")
TOOL_RESULTS = ("function_call_output", "custom_tool_call_output")
TOOL_NAMES = {
    "exec": "Tool",
    "exec_command": "PowerShell",
    "shell_command": "Bash",
    "apply_patch": "Edit",
    "read_file": "Read",
    "write_file": "Write",
    "request_user_input": "AskUserQuestion",
    "request_user_input_async": "AskUserQuestion",
}

DETAIL_EVENTS = ("PostToolUse", "PostToolUseFailure", "Stop", "StopFailure", "SessionEnd", CODEX_STALE_EVENT)
DIRECT_DETAILS = ("exec_command", "shell_command", "apply_patch", "read_file", "write_file")
JS_TOKENS = re.compile(
    r'''//[^\r\n]*|/\*[\s\S]*?\*/|(?P<shell>\btools\.exec_command\s*\(\s*\{\s*cmd\s*:\s*)'''
    r'''|(?P<patch>\btools\.apply_patch\s*\(\s*)|(?P<quote>['"\x60])'''
)
JS_LITERAL = re.compile(r'''(['"\x60])((?:\\(?:\r\n|[\s\S])|(?!\1)[^\\])*)\1''')
JS_ESCAPE = re.compile(r"\\(?:\r\n|u(?:\{[\da-fA-F]{1,6}\}|[\da-fA-F]{4})|x[\da-fA-F]{2}|[\s\S])")
JS_SUBSTITUTION = re.compile(r"(?:^|[^\\])(?:\\\\)*\$\{")
PATCH_TARGET = re.compile(r"^\*\*\* (?:Add|Update|Delete) File: ([^\r\n]+)", re.MULTILINE)


def unescape_js(match):
    escape = match.group()[1:]
    if len(escape) > 1 and escape[0] in ("x", "u"):
        value = int(escape[1:].strip("{}"), 16)
        if 0xD800 <= value <= 0xDFFF:
            raise ValueError("lone surrogate")
        return chr(value)
    special = {"n": "\n", "r": "\r", "t": "\t", "b": "\b", "f": "\f",
               "v": "\v", "0": "\0", "\n": "", "\r": "", "\r\n": ""}
    return special.get(escape, escape)


def patch_preview(patch):
    target = PATCH_TARGET.search(patch)
    return tool_preview("Edit", {"file_path": target.group(1)}) if target else ""


def wrapped_preview(source):
    """Read literal arguments from known desktop tool wrappers without evaluating JavaScript."""
    if not isinstance(source, str):
        return "Tool", ""
    source = source[:65536]
    index = 0
    while token := JS_TOKENS.search(source, index):
        index = token.end()
        if not token.lastgroup:
            continue
        literal = JS_LITERAL.match(source, token.start() if token.lastgroup == "quote" else index)
        if not literal:
            if token.lastgroup == "quote":
                break
            continue
        quote, body = literal.groups()
        if quote == "\x60" and JS_SUBSTITUTION.search(body):
            # Nested expressions can contain other strings, so stop at this template.
            break
        index = literal.end()
        if token.lastgroup == "quote":
            continue
        delimiter = r"\s*[,}]" if token.lastgroup == "shell" else r"\s*\)"
        if not re.match(delimiter, source[index:]):
            continue
        try:
            value = JS_ESCAPE.sub(unescape_js, body)
        except (ValueError, OverflowError):
            continue
        if token.lastgroup == "shell":
            return "PowerShell", tool_preview("PowerShell", {"command": value})
        return "Edit", patch_preview(value)
    return "Tool", ""


def tool_call(payload):
    name = payload.get("name")
    if not isinstance(name, str):
        return "Tool", ""
    tool = TOOL_NAMES.get(name, "Tool")
    if payload.get("type") == "custom_tool_call":
        source = payload.get("input")
        if name == "exec":
            return wrapped_preview(source)
        if name == "apply_patch" and isinstance(source, str):
            return tool, patch_preview(source)
    if name not in DIRECT_DETAILS:
        return tool, ""
    arguments = payload.get("arguments")
    if isinstance(arguments, str):
        try:
            arguments = json.loads(arguments)
        except (ValueError, RecursionError):
            return tool, ""
    if not isinstance(arguments, dict):
        return tool, ""
    if name in ("exec_command", "shell_command"):
        arguments = {"command": arguments.get("command", arguments.get("cmd"))}
    elif isinstance(arguments.get("patch"), str) and name == "apply_patch":
        return tool, patch_preview(arguments["patch"])
    return tool, tool_preview(tool, arguments)


class CodexStatus:
    def __init__(self, thread_id):
        self.thread_id = thread_id
        self.cwd = None
        self.turn_id = None
        self.completed_at_ms = None
        self.active = False
        self.event = "SessionStart"
        self.tools = {}
        self.last_detail = (None, "")
        self.context = ContextHistory()

    def read(self, record):
        if not isinstance(record, dict) or not isinstance(record.get("payload"), dict):
            return
        kind, payload = record.get("type"), record["payload"]
        if kind == "session_meta":
            if payload.get("id", payload.get("session_id")) != self.thread_id:
                raise ValueError("Rollout metadata belongs to a different Codex chat.")
            self.cwd = payload.get("cwd") or ""
            return
        if self.cwd is None:
            return
        name = payload.get("type")
        if kind == "compacted":
            self.context.mark_compaction()
        elif kind == "event_msg" and name == "token_count":
            info = payload.get("info")
            if not isinstance(info, dict):
                return
            window, last = info.get("model_context_window"), info.get("last_token_usage")
            used = last.get("total_tokens") if isinstance(last, dict) else None
            # The cumulative total counts the same input many times. Use the
            # latest window estimate, including the estimate after compaction.
            if valid_token_count(window) and window and valid_token_count(used):
                self.context.sample(min(100, (used * 100 + window // 2) // window))
        elif kind == "event_msg":
            turn_id = payload.get("turn_id")
            if name in ("task_started", "turn_started") and isinstance(turn_id, str):
                self.turn_id = turn_id
                self.completed_at_ms = None
                self.active = True
                self.event = "UserPromptSubmit"
                self.tools.clear()
                self.last_detail = (None, "")
            elif self.active and turn_id == self.turn_id:
                if name in ("task_complete", "turn_completed", "turn_aborted"):
                    self.event = "Stop"
                    if name != "turn_aborted":
                        self.completed_at_ms = timestamp_ms(record.get("timestamp"))
                elif name in ("task_failed", "turn_failed"):
                    self.event = "StopFailure"
                else:
                    return
                self.active = False
                self.tools.clear()
        elif kind == "response_item" and self.active:
            call_id = payload.get("call_id")
            if not isinstance(call_id, str):
                return
            if name in TOOL_CALLS:
                tool, preview = tool_call(payload)
                self.tools[call_id] = (tool, preview)
                if preview:
                    self.last_detail = (call_id, preview)
            elif name in TOOL_RESULTS and call_id in self.tools:
                self.tools.pop(call_id)
                self.event = "PostToolUse"

    def view(self, stale=False):
        if self.active and stale:
            return CODEX_STALE_EVENT, "Tool"
        if self.tools:
            return "PreToolUse", next(reversed(self.tools.values()))[0]
        return self.event, "Tool"

    def detail(self, event):
        if event == "PreToolUse" and self.tools:
            call_id = next(reversed(self.tools))
            return call_id, self.tools[call_id][1]
        return self.last_detail if event in DETAIL_EVENTS else (None, "")

    def hook(self, name, tool="Tool"):
        event = {"hook_event_name": name, "session_id": self.thread_id, "cwd": self.cwd,
                 "turn_id": self.turn_id, "tool_name": tool}
        event = sanitize_event(event, agent="codex")
        event["context"] = self.context.snapshot() or {"samples": []}
        if name == "Stop" and self.completed_at_ms is not None:
            event["completed_at_ms"] = self.completed_at_ms
        _, preview = self.detail(name)
        if preview:
            event["tool_preview"] = preview
        return event


class RolloutTail:
    def __init__(self, path, thread_id):
        self.path = path
        self.thread_id = thread_id
        self.file_id = None
        self.offset = 0
        self.last_write = 0.0
        self.skip = False
        self.status = CodexStatus(thread_id)

    def poll(self):
        previous = self.offset
        with self.path.open("rb") as stream:
            st = os.fstat(stream.fileno())
            self.last_write = st.st_mtime
            file_id = (st.st_dev, st.st_ino)
            replaced = file_id != self.file_id or st.st_size < self.offset
            if replaced:
                self.file_id, self.offset, self.skip = file_id, 0, False
                self.status = CodexStatus(self.thread_id)
            stream.seek(self.offset)
            while line := stream.readline(MAX_RECORD + 1):
                self.skip |= len(line) > MAX_RECORD
                if not line.endswith(b"\n") and not self.skip:
                    break
                self.offset = stream.tell()
                if line.endswith(b"\n"):
                    if not self.skip:
                        try:
                            record = json.loads(line)
                        except ValueError:
                            continue
                        self.status.read(record)
                    self.skip = False
        return replaced or self.offset != previous


class CodexSessionNames:
    def __init__(self, sessions):
        self.path = sessions.parent / "session_index.jsonl"
        self.fingerprint = None
        self.names = {}

    def poll(self):
        try:
            stat = self.path.stat()
        except FileNotFoundError:
            self.fingerprint, self.names = None, {}
            return self.names
        except OSError:
            return self.names

        fingerprint = (stat.st_dev, stat.st_ino, stat.st_size, stat.st_mtime_ns, stat.st_ctime_ns)
        if fingerprint == self.fingerprint:
            return self.names

        names = {}
        oversized = False
        try:
            with self.path.open("rb") as stream:
                while line := stream.readline(MAX_RECORD + 1):
                    oversized |= len(line) > MAX_RECORD
                    if not line.endswith(b"\n"):
                        continue
                    if not oversized:
                        self._read_name(line, names)
                    oversized = False
        except OSError:
            return self.names

        self.fingerprint, self.names = fingerprint, names
        return self.names

    @staticmethod
    def _read_name(line, names):
        try:
            entry = json.loads(line)
            if not isinstance(entry, dict):
                return
            thread_id = entry.get("id")
            if not isinstance(thread_id, str) or len(thread_id) != 36:
                return
            key = "codex-" + opaque_id(str(UUID(thread_id)))
            name = limited(entry.get("thread_name"), 127).strip()
        except (ValueError, RecursionError):
            return
        # Codex appends rename records. A rewrite removes any deleted titles.
        if name:
            names[key] = name


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


def send(opener, port, event):
    url = f"http://127.0.0.1:{port}/hook"
    request = urllib.request.Request(url, data=json.dumps(event, ensure_ascii=False).encode(),
                                     headers={"Content-Type": "application/json"})
    try:
        with opener.open(request, timeout=.4):
            return True
    except OSError:
        return False


class CodexFollower:
    def __init__(self, path, thread_id):
        self.tail = RolloutTail(path, thread_id)
        self.seen_turn = self.last_sent = None
        self.last_context = None
        self.last_publish = 0.0
        self.announced = False

    def poll(self, publish):
        self.tail.poll()
        status = self.tail.status
        if status.cwd is None:
            raise ValueError("No Codex session header was found.")
        if not self.announced:
            print("Codex rollout verified", flush=True)
            self.announced = True
        event, tool = status.view(stale=time.time() - self.tail.last_write > ACTIVE_STALE_AFTER)
        state = (status.turn_id, event, tool, *status.detail(event))
        context = status.context.snapshot()
        now = time.monotonic()
        new_turn = (event != CODEX_STALE_EVENT and status.turn_id and status.turn_id != self.seen_turn
                    and (self.last_sent is not None or status.active))
        if new_turn:
            if not publish(status.hook("UserPromptSubmit")):
                return
            self.seen_turn = status.turn_id
            self.last_sent = (status.turn_id, "UserPromptSubmit", "Tool", None, "")
            self.last_context = context
            self.last_publish = now
            print("Codex status forwarded: UserPromptSubmit", flush=True)
        heartbeat = event != CODEX_STALE_EVENT and now - self.last_publish >= PUBLISH_INTERVAL
        if state != self.last_sent or context != self.last_context or heartbeat:
            # Restore ongoing work after a bridge restart without resetting the turn clock.
            hook = "PostToolUse" if state == self.last_sent and event == "UserPromptSubmit" else event
            notice = status.hook(hook, tool)
            if state == self.last_sent:
                notice["rollout_heartbeat"] = True
            if publish(notice):
                if state != self.last_sent:
                    print(f"Codex status forwarded: {event}", flush=True)
                self.last_sent = state
                self.last_context = context
                self.last_publish = now
                self.seen_turn = status.turn_id

    def disconnect(self, publish):
        if self.tail.status.cwd is not None:
            publish(self.tail.status.hook("SessionEnd"))


def discover_rollouts(sessions, now):
    candidates = []
    for path in sessions.rglob("rollout-*.jsonl"):
        match = ROLLOUT_ID.search(path.name)
        if not match:
            continue
        try:
            modified = path.stat().st_mtime
        except OSError:
            continue
        if now - DISCOVERY_MAX_AGE <= modified <= now + 5:
            candidates.append((modified, match[1], path))

    found = {}
    for _, thread_id, path in sorted(candidates, reverse=True):
        if thread_id in found:
            continue
        try:
            with path.open("rb") as stream:
                line = stream.readline(MAX_RECORD + 1)
            if not line.endswith(b"\n") or len(line) > MAX_RECORD:
                continue
            header = json.loads(line)
        except (OSError, ValueError, RecursionError):
            continue
        if not isinstance(header, dict) or header.get("type") != "session_meta":
            continue
        metadata = header.get("payload")
        if (isinstance(metadata, dict) and metadata.get("source") in ("cli", "vscode")
                and metadata.get("id", metadata.get("session_id")) == thread_id):
            found[thread_id] = path
            if len(found) == DISCOVERY_LIMIT:
                break
    return found


def follow_recent(sessions, publish, stopped):
    followers = {}
    next_scan = 0.0
    while not stopped.is_set():
        now = time.monotonic()
        if now >= next_scan:
            next_scan = now + DISCOVERY_INTERVAL
            try:
                discovered = discover_rollouts(sessions, time.time())
            except OSError:
                discovered = None
            if discovered is not None:
                for thread_id in list(followers):
                    if thread_id not in discovered:
                        del followers[thread_id]
                for thread_id, path in discovered.items():
                    follower = followers.get(thread_id)
                    if follower is None or follower.tail.path != path:
                        followers[thread_id] = CodexFollower(path, thread_id)
        for follower in followers.values():
            if stopped.is_set():
                return
            try:
                follower.poll(publish)
            except (OSError, ValueError):
                # Rollouts being created or replaced must not interrupt other sessions.
                continue
        stopped.wait(.25)


def follow(path, thread_id, port):
    follower = CodexFollower(path, thread_id)
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}), NoRedirect())

    def publish(event):
        return send(opener, port, event)

    try:
        while True:
            try:
                follower.poll(publish)
            except FileNotFoundError:
                time.sleep(.5)
                continue
            time.sleep(.25)
    except KeyboardInterrupt:
        follower.disconnect(publish)


def codex_sessions_dir():
    return Path(os.environ.get("CODEX_HOME") or Path.home() / ".codex").expanduser() / "sessions"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--thread-id", default=os.environ.get("CODEX_THREAD_ID"))
    parser.add_argument("--rollout", type=Path, help="Path to the selected thread's local JSONL file")
    parser.add_argument("--port", type=int, default=47824)
    args = parser.parse_args()
    try:
        thread_id = str(UUID(args.thread_id or ""))
    except ValueError:
        parser.error("--thread-id must be a Codex chat UUID")
    if not 1 <= args.port <= 65535:
        parser.error("--port must be 1..65535")
    path = args.rollout
    if path is None:
        matches = list(codex_sessions_dir().rglob(f"rollout-*-{thread_id}.jsonl"))
        if len(matches) != 1:
            parser.error("Could not uniquely locate the local rollout. Supply --rollout.")
        path = matches[0]
    if not path.is_file():
        parser.error("The selected rollout file does not exist.")
    try:
        follow(path, thread_id, args.port)
    except (OSError, ValueError) as error:
        print(str(error) if isinstance(error, ValueError) else "Could not read the selected rollout.", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
