"""Retire only user-level Claude command hooks previously installed by this Bridge."""
import json
import os
from pathlib import Path, PurePosixPath, PureWindowsPath
import re
import tempfile

from desk_hook import CLAUDE_EVENTS
from desk_interaction import APPROVAL_TOOLS


PLUGIN = "desk@agent-desk"
OLD_PRE = "^(?!(?:Read|Grep|Glob)$).+"
MATCHERS = {"PermissionRequest": "|".join(APPROVAL_TOOLS), "PreToolUse": "AskUserQuestion"}
BACKUP_SUFFIX = ".agent-desk-pre-plugin.bak"


def _unique(pairs):
    values = dict(pairs)
    if len(values) != len(pairs):
        raise ValueError("duplicate JSON key")
    return values


def _object(raw):
    result = json.loads(raw, object_pairs_hook=_unique)
    if not isinstance(result, dict):
        raise ValueError("expected a JSON object")
    return result


def _absolute(value):
    path = PureWindowsPath(value) if PureWindowsPath(value).is_absolute() else PurePosixPath(value)
    return path if path.is_absolute() else None


def _owned(event, matcher, handler):
    if not isinstance(handler, dict) or handler.keys() - {"type", "command", "args", "timeout", "async"}:
        return False
    if handler.get("type") != "command" or type(handler.get("async", False)) is not bool:
        return False
    args = handler.get("args")
    command = handler.get("command")
    if (not isinstance(command, str) or not isinstance(args, list) or len(args) not in (5, 6)
            or not all(isinstance(a, str) for a in args)
            or args[1:4] != ["--agent", "claude", "--port"]
            or not re.fullmatch(r"[0-9]{1,5}", args[4]) or not 1 <= int(args[4]) <= 65535):
        return False
    executable = _absolute(command)
    if not executable:
        return False
    if args[0] == "hook":
        if executable.name.casefold() not in ("agentdeskbridge.exe", "agentdeskhook.exe"):
            return False
    else:
        entry = _absolute(args[0])
        if not (entry and entry.parent.name == "bridge" and entry.name == "desk_hook.py"
                and re.fullmatch(r"pythonw?(?:\d+(?:\.\d+)*)?(?:\.exe)?", executable.name, re.I)):
            return False
    if len(args) == 6:
        return (args[5] == "--interaction" and handler.get("timeout") == 30
                and event in MATCHERS and matcher == MATCHERS[event])
    return handler.get("timeout") == 2 and (matcher is None or (event == "PreToolUse" and matcher == OLD_PRE))


def remove_legacy(settings):
    """Filter individual handlers so neighbours, custom matchers and statusLine survive."""
    hooks = settings.get("hooks", {})
    if not isinstance(hooks, dict):
        raise ValueError("invalid Claude hooks")
    count = 0
    for event in CLAUDE_EVENTS:
        if event not in hooks:
            continue
        groups = hooks[event]
        if not isinstance(groups, list):
            raise ValueError("invalid Claude hook group")
        keep = []
        for group in groups:
            if (not isinstance(group, dict) or group.keys() - {"matcher", "hooks"}
                    or not isinstance(group.get("hooks"), list) or not group["hooks"]
                    or ("matcher" in group and not isinstance(group["matcher"], str))):
                keep.append(group)
                continue
            remaining = [h for h in group["hooks"] if not _owned(event, group.get("matcher"), h)]
            count += len(group["hooks"]) - len(remaining)
            if remaining:
                keep.append({**group, "hooks": remaining})
        if keep or not groups:
            hooks[event] = keep
        else:
            del hooks[event]
    if count and not hooks:
        del settings["hooks"]
    return count


def plugin_ready(home, settings):
    """A project install or a temporary --plugin-dir must never remove global hooks."""
    enabled = settings.get("enabledPlugins")
    if (settings.get("disableAllHooks") or not isinstance(enabled, dict)
            or enabled.get(PLUGIN) is not True):
        return False
    try:
        index = _object((home / "plugins/installed_plugins.json").read_bytes()).get("plugins")
        if not isinstance(index, dict) or not isinstance(index.get(PLUGIN), list):
            return False
        installs = [item for item in index[PLUGIN] if isinstance(item, dict) and item.get("scope") == "user"]
        if len(installs) != 1 or not isinstance(installs[0].get("installPath"), str):
            return False
        root = Path(installs[0]["installPath"])
        if not root.is_absolute() or not root.resolve(strict=True).is_relative_to((home / "plugins/cache").resolve()):
            return False
        package = _object((root / ".claude-plugin/plugin.json").read_bytes())
        version = package.get("version")
        if (package.get("name") != "desk" or version != installs[0].get("version")
                or not isinstance(version, str) or not re.fullmatch(r"\d+\.\d+\.\d+", version)
                or tuple(map(int, version.split("."))) < (0, 8, 0)):
            return False
        hooks = _object((root / "hooks/hooks.json").read_bytes()).get("hooks")
        if not isinstance(hooks, dict):
            return False
        required = {"SessionStart": "wake", "UserPromptSubmit": "entry", "Stop": "wake",
                    "StopFailure": "session", "SessionEnd": "session", "PreToolUse": "session",
                    "PermissionRequest": "session", "PostToolUse": "session",
                    "PostToolUseFailure": "session", "PostToolBatch": "session"}
        decisions = {"PreToolUse": "^AskUserQuestion$", "PermissionRequest": "^(Bash|PowerShell|Read|Write|Edit)$"}
        for name, script in required.items():
            path = "${CLAUDE_PLUGIN_ROOT}/bin/" + script + ".mjs"
            if not any(h.get("type") == "command" and h.get("command") == "node" and h.get("args") == [path]
                       and (name not in decisions or (g.get("matcher") == decisions[name]
                            and not h.get("async") and not h.get("asyncRewake") and h.get("timeout") == 30))
                       for g in hooks.get(name, []) for h in g["hooks"]):
                return False
        # The lifecycle entry points also import the team modules, even when
        # unpaired. A half-copied marketplace must not replace working hooks.
        modules = ("bin/wake.mjs", "bin/entry.mjs", "bin/session.mjs", "lib/session.mjs",
                   "lib/control.mjs", "lib/local.mjs", "lib/link.mjs", "lib/work.mjs",
                   "lib/portrait.mjs", "lib/companions.mjs")
        return all((root / f).is_file() and (root / f).stat().st_size > 0 for f in modules)
    except (OSError, ValueError, KeyError, AttributeError, TypeError, RecursionError):
        return False


def _backup(path, original):
    for index in range(1000):
        backup = path.with_name(path.name + BACKUP_SUFFIX + (f".{index}" if index else ""))
        try:
            fd = os.open(backup, os.O_WRONLY | os.O_CREAT | os.O_EXCL | getattr(os, "O_BINARY", 0), 0o600)
        except FileExistsError:
            continue
        with os.fdopen(fd, "wb") as stream:
            stream.write(original)
            stream.flush()
            os.fsync(stream.fileno())
        return backup
    raise OSError("no free backup name")


def migrate(home):
    """Return (plugin ready, removed count, backup). Never create an unconfigured profile."""
    path = home / "settings.json"
    if path.is_symlink() or not path.is_file():
        return False, 0, None
    previous = path.read_bytes()
    settings = _object(previous)
    ready = plugin_ready(home, settings)
    count = remove_legacy(settings)
    if not ready or not count:
        return ready, 0, None
    replacement = (json.dumps(settings, ensure_ascii=False, indent=2, allow_nan=False) + "\n").encode("utf-8")
    backup = _backup(path, previous)
    temp = None
    try:
        with tempfile.NamedTemporaryFile(dir=home, prefix=".desk-migrate-", delete=False) as stream:
            temp = Path(stream.name)
            stream.write(replacement)
            stream.flush()
            os.fsync(stream.fileno())
        if not plugin_ready(home, settings) or path.is_symlink() or path.read_bytes() != previous:
            raise ValueError("Claude settings or plugin changed during migration")
        os.replace(temp, path)
    finally:
        if temp is not None:
            temp.unlink(missing_ok=True)
    return True, count, backup
