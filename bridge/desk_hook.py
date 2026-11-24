#!/usr/bin/env python3
"""Forward bounded Claude Code and Codex hook metadata to localhost.

Failure is intentionally a silent success so the display cannot block the CLI.
"""
import argparse
import hashlib
import json
import re
import sys
import urllib.request

from desk_detail import tool_preview

MAX_INPUT = 1024 * 1024
EVENTS = ("SessionStart", "UserPromptSubmit", "PreToolUse", "PostToolUse",
          "PostToolUseFailure", "PermissionRequest", "Notification", "Stop",
          "StopFailure", "PreCompact", "PostCompact", "SessionEnd")
CLAUDE_EVENTS = EVENTS + ("PostToolBatch",)
CODEX_STALE_EVENT = "SessionStale"


def accepts_event(agent, name):
    return (agent == "claude" and name in CLAUDE_EVENTS
            or agent == "codex" and name in (*EVENTS, CODEX_STALE_EVENT))


def opaque_id(value):
    return hashlib.sha256(value.encode()).hexdigest()[:24]


def tool_input_id(tool, arguments):
    if not isinstance(tool, str) or not isinstance(arguments, dict):
        return ""
    return opaque_id(json.dumps([tool, arguments], sort_keys=True, separators=(",", ":")))


def limited(text, maximum):
    if not isinstance(text, str):
        return ""
    return "".join(c for c in text if c >= " " and c != "\x7f").encode("utf-8")[:maximum].decode("utf-8", "ignore")


def sanitize_event(event, agent="claude", *, native_codex=False):
    if not isinstance(event, dict) or agent not in ("claude", "codex"):
        raise ValueError("bad event")
    native_codex = native_codex and agent == "codex"
    name = event.get("hook_event_name")
    if native_codex and name == "Interrupt":
        name = "Stop"
    sid = event.get("session_id")
    if not accepts_event(agent, name) or not isinstance(sid, str) or not sid or len(sid) > 4096:
        raise ValueError("unsupported event or missing session")
    # The card's session identifier and project label use a hash and a basename.
    session = agent + "-" + opaque_id(sid)
    cwd = event.get("cwd", "")
    project = limited(re.split(r"[/\\]", cwd.rstrip("/\\"))[-1], 127) if isinstance(cwd, str) and cwd else "Unknown project"
    tool = event.get("tool_name", "")
    if not isinstance(tool, str) or not re.fullmatch(r"[A-Za-z0-9_.:-]{1,120}", tool):
        tool = "Tool"
    payload = {"agent": agent, "session_id": session, "project": project,
               "hook_event_name": name, "tool_name": tool,
               "notification_type": event.get("notification_type") if event.get("notification_type") in
                   ("permission_prompt", "idle_prompt", "elicitation_dialog", "auth_success") else "",
               "source": event.get("source") if event.get("source") in
                   ("startup", "resume", "clear", "compact") else ""}
    turn = event.get("turn_id" if agent == "codex" else "prompt_id")
    if isinstance(turn, str) and 0 < len(turn) <= 4096:
        payload["turn_id"] = opaque_id(turn)
    if native_codex:
        payload["codex_approval_hook"] = True
    arguments = event.get("tool_input")
    if agent == "claude" and name in ("PermissionRequest", "PostToolUse", "PostToolUseFailure"):
        identifier = tool_input_id(tool, arguments)
        if identifier:
            payload["tool_input_id"] = identifier
    if name == "PostToolBatch" and isinstance(event.get("tool_calls"), list):
        identifiers = [tool_input_id(call.get("tool_name"), call.get("tool_input"))
                       for call in event["tool_calls"][:64] if isinstance(call, dict)]
        payload["completed_tool_inputs"] = [identifier for identifier in identifiers if identifier]
    if ((name in ("PreToolUse", "PermissionRequest") or (native_codex and name == "PostToolUse"))
            and isinstance(arguments, dict)
            and not tool.lower().startswith("mcp__")):
        preview = tool_preview(tool, arguments)
        if preview:
            payload["tool_preview"] = preview
    return payload


def main(argv=None):
    try:
        parser = argparse.ArgumentParser()
        parser.add_argument("--agent", choices=("claude", "codex"), default="claude")
        parser.add_argument("--port", type=int, default=47824)
        args = parser.parse_args(argv)
        if not 1 <= args.port <= 65535:
            return 0
        raw = sys.stdin.buffer.read(MAX_INPUT + 1)
        if len(raw) > MAX_INPUT:
            return 0
        event = sanitize_event(json.loads(raw), args.agent, native_codex=args.agent == "codex")
        req = urllib.request.Request(f"http://127.0.0.1:{args.port}/hook",
                                     data=json.dumps(event, ensure_ascii=False).encode("utf-8"),
                                     headers={"Content-Type": "application/json"})
        # Never send localhost metadata through an environment-configured proxy.
        opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
        with opener.open(req, timeout=.4) as response:
            response.read(1024)
    except Exception:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
