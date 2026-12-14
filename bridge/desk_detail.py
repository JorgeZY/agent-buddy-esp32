"""Build a short, display-only preview from selected tool fields."""
import re
import shlex

PREVIEW_BYTES = 1536
_INPUT_CHARS = 65536
_HIDDEN = "[redacted]"
_VALUE = r'''"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|[^\s"';&|]+'''
_SECRET_WORD = r"(?:password|passwd|passphrase|secret|token|api[_-]?key|access[_-]?key|credential|authorization)"
_ASSIGNMENT = re.compile(
    rf"""(?i)(\b[\w.-]*{_SECRET_WORD}[\w.-]*["']?\s*[:=]\s*)(?:{_VALUE})"""
)
_OPTION = re.compile(
    rf"(?i)((?:--(?:[\w-]*{_SECRET_WORD}[\w-]*|user|auth)|-u)\b(?:\s+|=))(?:{_VALUE})"
)
_AUTH = re.compile(r'(?i)(\b(?:bearer|basic)\s+)[^\s"\';&|]+')
_KNOWN_TOKEN = re.compile(
    r"\b(?:sk-(?:ant-|proj-)?[A-Za-z0-9_-]{8,}|(?:gh[pousr]_|github_pat_|xox[baprs]-)[A-Za-z0-9_-]{8,}"
    r"|AIza[A-Za-z0-9_-]{16,}|eyJ[A-Za-z0-9_-]*\.[A-Za-z0-9_-]+\.[A-Za-z0-9_-]+)"
)
_URL_PASSWORD = re.compile(r"(?i)(://[^:/@\s]+:)[^/@\s]+(@)")
_PRIVATE_KEY = re.compile(r"-----BEGIN [^\r\n]*PRIVATE KEY-----[\s\S]*?(?:-----END [^\r\n]*PRIVATE KEY-----|\Z)")
_CONTROL = re.compile(r"[\x00-\x08\x0a-\x1f\x7f-\x9f\u061c\u200e\u200f\u202a-\u202e\u2066-\u2069]")
_SHELL = {"bash", "cmd", "powershell", "pwsh", "shell", "shell_command", "exec_command", "local_shell"}
_FILE = {"read", "read_file", "edit", "write", "multiedit", "write_file", "apply_patch", "notebookedit"}
_SEARCH = {"grep", "glob", "list_directory", "rg"}


def display_preview(text):
    if not isinstance(text, str):
        return ""
    text = text[:_INPUT_CHARS].replace("\r\n", "\n").replace("\r", "\n")
    # The deployed panel treats U+FFFD as a decoding failure, which rejects
    # the whole frame. Drop just this preview. Never rewrite an approval.
    if "\ufffd" in text:
        return ""
    text = "\n".join(_CONTROL.sub("", line.replace("\t", "    ")) for line in text.split("\n"))
    text = _PRIVATE_KEY.sub(_HIDDEN, text)
    text = _URL_PASSWORD.sub(r"\1" + _HIDDEN + r"\2", text)
    text = _AUTH.sub(r"\1" + _HIDDEN, text)
    text = _ASSIGNMENT.sub(r"\1" + _HIDDEN, text)
    text = _OPTION.sub(r"\1" + _HIDDEN, text)
    text = _KNOWN_TOKEN.sub(_HIDDEN, text)
    data = text.strip().encode("utf-8", errors="replace")
    if len(data) > PREVIEW_BYTES:
        return data[:PREVIEW_BYTES - 4].decode("utf-8", errors="ignore").rstrip() + "\n..."
    return data.decode("utf-8")


def tool_preview(tool_name, arguments):
    if not isinstance(tool_name, str) or not isinstance(arguments, dict):
        return ""
    name = tool_name.casefold()
    if name in _SHELL:
        value = arguments.get("command", arguments.get("cmd"))
        if isinstance(value, list) and len(value) <= 64 and all(isinstance(part, str) for part in value):
            value = shlex.join(part[:_INPUT_CHARS] for part in value)
        return display_preview(value)
    if name in _FILE:
        return display_preview(arguments.get("file_path") or arguments.get("notebook_path") or arguments.get("path"))
    if name in _SEARCH:
        return display_preview(arguments.get("path") or arguments.get("glob"))
    return ""
