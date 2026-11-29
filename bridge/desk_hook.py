#!/usr/bin/env python3
"""Forward bounded hook data to Agent Desk, and optionally relay Claude replies.

Failure is intentionally a silent success so the display cannot block the CLI.
"""
import argparse
import hashlib
import hmac
import json
import re
import secrets
import sys
import unicodedata
import urllib.request

from desk_detail import PREVIEW_BYTES, display_preview, tool_preview
from desk_interaction import interaction_mac, read_interaction_key

MAX_INPUT = 1024 * 1024
MAX_INTERACTION_REPLY = 1024
INTERACTION_TIMEOUT = 28
INTERACTION_SHELLS = {"Bash", "PowerShell"}
INTERACTION_FILES = {"Read", "Write", "Edit"}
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
    tool_use = event.get("tool_use_id")
    if agent == "claude" and isinstance(tool_use, str) and 0 < len(tool_use) <= 4096:
        payload["tool_use_id"] = opaque_id(tool_use)
    if agent == "claude" and name == "Stop" and isinstance(event.get("agent_id"), str) and event["agent_id"]:
        payload["subagent"] = True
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


def interaction_text(value, maximum, *, optional=False, multiline=False, preserve_edges=False):
    if not isinstance(value, str):
        raise ValueError("interaction text must be a string")
    if not value and optional:
        return ""
    if not value or any(unicodedata.category(char) in ("Cc", "Cf", "Cs", "Zl", "Zp")
                        and not (multiline and char == "\n") for char in value):
        raise ValueError("interaction text cannot be displayed faithfully")
    expected = value.strip() if preserve_edges else value
    if len(value.encode("utf-8")) > maximum or display_preview(value) != expected:
        raise ValueError("interaction text would be truncated or changed")
    return value


def shell_detail(arguments):
    if arguments.keys() - {"command", "description", "timeout", "run_in_background", "dangerouslyDisableSandbox"}:
        raise ValueError("unknown shell permission scope")
    if any(arguments.get(flag, False) is not False for flag in ("run_in_background", "dangerouslyDisableSandbox")):
        raise ValueError("unsupported shell permission scope")
    command = interaction_text(arguments.get("command"), PREVIEW_BYTES, multiline=True)
    description = interaction_text(arguments.get("description", ""), 256, optional=True, multiline=True)
    timeout_label = ""
    if "timeout" in arguments:
        timeout = arguments["timeout"]
        if type(timeout) is not int or timeout < 1:
            raise ValueError("invalid shell timeout")
        timeout_label = f"Timeout {timeout} ms"
    return "\n\n".join(part for part in (description, timeout_label, command) if part)


def file_detail(tool, arguments):
    allowed = {"Read": {"offset", "limit", "pages"}, "Write": {"content"},
               "Edit": {"old_string", "new_string", "replace_all"}}
    if arguments.keys() - (allowed[tool] | {"file_path"}):
        raise ValueError("unknown file permission scope")
    path = interaction_text(arguments.get("file_path"), PREVIEW_BYTES)
    lines = [f"File {path}"]
    if tool == "Read":
        for key, label, minimum in (("offset", "Line offset", 0), ("limit", "Line limit", 1)):
            if key in arguments:
                bound = arguments[key]
                if type(bound) is not int or bound < minimum:
                    raise ValueError("invalid read bound")
                lines.append(f"{label} {bound}")
        if "pages" in arguments:
            pages = interaction_text(arguments["pages"], 128)
            lines.append(f"PDF pages {pages}")
        return "\n".join(lines)
    if tool == "Edit":
        replace_all = arguments.get("replace_all", False)
        if not isinstance(replace_all, bool):
            raise ValueError("invalid edit scope")
        lines.append(f"Replace all {'Yes' if replace_all else 'No'}")
    fields = (("content", "Contents"),) if tool == "Write" else (("old_string", "Old"), ("new_string", "New"))
    for key, label in fields:
        value = interaction_text(arguments.get(key), PREVIEW_BYTES, optional=True, multiline=True, preserve_edges=True)
        lines.extend((label, value))
    lines.append("End")
    return "\n".join(lines)


def interaction_questions(questions):
    if not isinstance(questions, list) or not 1 <= len(questions) <= 4:
        raise ValueError("unsupported number of questions")
    display = []
    seen_questions = set()
    for question in questions:
        if not isinstance(question, dict) or question.keys() - {"header", "question", "multiSelect", "options"}:
            raise ValueError("invalid question")
        text = interaction_text(question.get("question"), 512, multiline=True)
        multi_select = question.get("multiSelect", False)
        options = question.get("options")
        if text in seen_questions or not isinstance(multi_select, bool) or not isinstance(options, list) or not 2 <= len(options) <= 4:
            raise ValueError("unsupported question options")
        seen_questions.add(text)
        display_options = []
        seen_labels = set()
        for option in options:
            if not isinstance(option, dict) or option.keys() - {"label", "description"}:
                raise ValueError("invalid option")
            label = interaction_text(option.get("label"), 128)
            description = interaction_text(option.get("description", ""), 256, optional=True, multiline=True)
            if label in seen_labels or (multi_select and "," in label):
                raise ValueError("ambiguous answer labels")
            seen_labels.add(label)
            display_options.append({"label": label, "description": description})
        display.append({"text": text, "multi_select": multi_select, "options": display_options})
    return display


def interaction_request(event):
    metadata = sanitize_event(event)
    name, tool = metadata["hook_event_name"], metadata["tool_name"]
    arguments = event.get("tool_input")
    if not isinstance(arguments, dict):
        return None
    request = {key: metadata[key] for key in ("session_id", "project", "turn_id", "tool_use_id", "tool_input_id")
               if key in metadata}
    if name == "PermissionRequest" and tool in (INTERACTION_SHELLS | INTERACTION_FILES):
        cwd = interaction_text(event.get("cwd"), PREVIEW_BYTES)
        body = shell_detail(arguments) if tool in INTERACTION_SHELLS else file_detail(tool, arguments)
        detail = interaction_text(f"CWD {cwd}\n\n{body}", PREVIEW_BYTES, multiline=True)
        return {**request, "kind": "approval", "tool": tool, "detail": detail}
    if (name == "PreToolUse" and tool == "AskUserQuestion"
            and not (arguments.keys() - {"questions", "answers", "metadata"}) and not arguments.get("answers")):
        return {**request, "kind": "question", "questions": interaction_questions(arguments.get("questions"))}
    return None


def interaction_output(event, request, reply):
    if not isinstance(reply, dict):
        return None
    action = reply.get("action")
    if request["kind"] == "approval" and action in ("allow", "deny"):
        decision = {"behavior": action}
        if action == "deny":
            decision["message"] = "Denied by the user on Agent Desk."
        return {"hookSpecificOutput": {"hookEventName": "PermissionRequest", "decision": decision}}
    if request["kind"] != "question" or action != "answer":
        return None
    masks = reply.get("masks")
    questions = event["tool_input"]["questions"]
    if not isinstance(masks, list) or len(masks) != len(questions):
        return None
    answers = {}
    for question, mask in zip(questions, masks):
        options = question["options"]
        if type(mask) is not int or not 0 < mask < (1 << len(options)):
            return None
        if not question.get("multiSelect") and mask.bit_count() != 1:
            return None
        answers[question["question"]] = ", ".join(option["label"] for i, option in enumerate(options) if mask & (1 << i))
    return {"hookSpecificOutput": {"hookEventName": "PreToolUse", "permissionDecision": "allow",
                                   "updatedInput": {**event["tool_input"], "answers": answers}}}


class NoInteractionRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


def relay_interaction(event, port):
    key = read_interaction_key(port)
    if not isinstance(key, bytes) or len(key) != 32:
        return
    request = interaction_request(event)
    if request is None:
        return
    body = json.dumps(request, ensure_ascii=False).encode("utf-8")
    nonce = secrets.token_hex(16)
    post = urllib.request.Request(f"http://127.0.0.1:{port}/interaction",
                                  data=body, headers={"Content-Type": "application/json", "X-Agent-Desk-Nonce": nonce,
                                                      "X-Agent-Desk-MAC": interaction_mac(key, "request", nonce, body)})
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}), NoInteractionRedirect())
    with opener.open(post, timeout=INTERACTION_TIMEOUT) as response:
        if response.status != 200:
            return
        raw = response.read(MAX_INTERACTION_REPLY + 1)
        reply_mac = response.headers.get("X-Agent-Desk-MAC")
    if (not raw or len(raw) > MAX_INTERACTION_REPLY or not isinstance(reply_mac, str)
            or not hmac.compare_digest(reply_mac, interaction_mac(key, "reply", nonce, raw))):
        return
    decision = interaction_output(event, request, json.loads(raw))
    if decision is not None:
        print(json.dumps(decision))


def main(argv=None):
    try:
        parser = argparse.ArgumentParser()
        parser.add_argument("--agent", choices=("claude", "codex"), default="claude")
        parser.add_argument("--port", type=int, default=47824)
        parser.add_argument("--interaction", action="store_true")
        args = parser.parse_args(argv)
        if not 1 <= args.port <= 65535:
            return 0
        raw = sys.stdin.buffer.read(MAX_INPUT + 1)
        if len(raw) > MAX_INPUT:
            return 0
        event = json.loads(raw)
        if args.interaction:
            if args.agent == "claude":
                relay_interaction(event, args.port)
            return 0
        event = sanitize_event(event, args.agent, native_codex=args.agent == "codex")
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
