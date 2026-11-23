#!/usr/bin/env python3
"""Forward bounded Claude Code status and a sanitized tool preview to localhost.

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
CODEX_STALE_EVENT = "SessionStale"


def accepts_event(agent, name):
    return (agent in ("claude", "codex") and name in EVENTS
            or agent == "codex" and name == CODEX_STALE_EVENT)


def limited(text, maximum):
    if not isinstance(text, str):
        return ""
    return "".join(c for c in text if c >= " " and c != "\x7f").encode("utf-8")[:maximum].decode("utf-8", "ignore")


def sanitize_event(event, agent="claude"):
    if not isinstance(event, dict) or agent not in ("claude", "codex"):
        raise ValueError("bad event")
    name = event.get("hook_event_name")
    sid = event.get("session_id")
    if not accepts_event(agent, name) or not isinstance(sid, str) or not sid or len(sid) > 4096:
        raise ValueError("unsupported event or missing session")
    # The card's session identifier and project label use a hash and a basename.
    session = agent + "-" + hashlib.sha256(sid.encode()).hexdigest()[:24]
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
    arguments = event.get("tool_input")
    if (name in ("PreToolUse", "PermissionRequest") and isinstance(arguments, dict)
            and not tool.lower().startswith("mcp__")):
        preview = tool_preview(tool, arguments)
        if preview:
            payload["tool_preview"] = preview
    return payload


def main():
    try:
        parser = argparse.ArgumentParser()
        parser.add_argument("--agent", choices=("claude", "codex"), default="claude")
        parser.add_argument("--port", type=int, default=47824)
        args = parser.parse_args()
        if not 1 <= args.port <= 65535:
            return 0
        raw = sys.stdin.buffer.read(MAX_INPUT + 1)
        if len(raw) > MAX_INPUT:
            return 0
        event = sanitize_event(json.loads(raw), args.agent)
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
