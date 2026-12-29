"""Regression fixtures for historical registrations and in-place upgrades."""
import copy
import json
import os
from pathlib import Path
import time
import tempfile
import unittest
from unittest.mock import patch

import desk_bridge
from desk_hook import CLAUDE_EVENTS
from desk_migration import BACKUP_SUFFIX, OLD_PRE, PLUGIN, migrate, plugin_ready, remove_legacy


def legacy(exe=r"C:\Moved 目录\AgentDeskHook.exe", entry="hook", unfiltered=False):
    # Frozen v0.7 installation shape. Never use a production registration helper.
    cmd = {"type": "command", "command": exe, "timeout": 2,
           "args": [entry, "--agent", "claude", "--port", "47824"]}
    hooks = {event: [{"hooks": [{**cmd, "async": event not in ("Stop", "SessionEnd")}]}]
             for event in CLAUDE_EVENTS}
    if not unfiltered:
        hooks["PreToolUse"][0]["matcher"] = OLD_PRE
    for event, matcher in (("PreToolUse", "AskUserQuestion"),
                           ("PermissionRequest", "Bash|PowerShell|Read|Write|Edit")):
        hooks[event].append({"matcher": matcher, "hooks": [
            {**cmd, "timeout": 30, "args": [*cmd["args"], "--interaction"]}]})
    return hooks


def put(path, content):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(content, ensure_ascii=False), encoding="utf-8")


def install(home, scope="user", version="0.8.0"):
    root = home / "plugins/cache/agent-desk/desk" / version
    put(home / "plugins/installed_plugins.json", {"version": 2, "plugins": {PLUGIN: [
        {"scope": scope, "installPath": str(root), "version": version}]}})
    put(root / ".claude-plugin/plugin.json", {"version": version, "name": "desk"})
    hooks = {}
    for event, script in [("SessionStart", "wake"), ("Stop", "wake"), ("UserPromptSubmit", "entry"),
                          ("StopFailure", "session"), ("SessionEnd", "session"),
                          ("PreToolUse", "session"), ("PermissionRequest", "session"),
                          ("PostToolUse", "session"), ("PostToolUseFailure", "session"),
                          ("PostToolBatch", "session")]:
        hook = {"type": "command", "command": "node",
                "args": ["${CLAUDE_PLUGIN_ROOT}/bin/" + script + ".mjs"]}
        group = {"hooks": [hook]}
        if event in ("PreToolUse", "PermissionRequest"):
            group["matcher"] = "^AskUserQuestion$" if event == "PreToolUse" else "^(Bash|PowerShell|Read|Write|Edit)$"
            hook["timeout"] = 30
        hooks[event] = [group]
        put(root / "bin" / (script + ".mjs"), {})
    put(root / "hooks/hooks.json", {"hooks": hooks})
    for name in ("session", "control", "local", "link", "work", "portrait", "companions"):
        put(root / "lib" / (name + ".mjs"), {})
    return root


class MigrationTests(unittest.TestCase):
    def setUp(self):
        tmp = self.enterContext(tempfile.TemporaryDirectory())
        self.home = Path(tmp).resolve() / "Claude 配置"
        self.cfg = self.home / "settings.json"
        self.codex = self.home.parent / "other"
        self.enterContext(patch.dict(os.environ, {"CLAUDE_CONFIG_DIR": str(self.home),
                                                 "CODEX_HOME": str(self.codex)}))
        self.original = {"model": "custom", "enabledPlugins": {PLUGIN: True, "other@mine": True},
                         "statusLine": {"type": "command", "command": "my-status --context"},
                         "permissions": {"deny": ["Bash"]}, "hooks": legacy()}

    def test_safely_retires_17_old_entries_with_neighbouring_handlers(self):
        root = install(self.home)
        self.assertTrue(root.is_dir())
        for command, entry, unfiltered in [(r"C:\Old\AgentDeskBridge.exe", "hook", True),
                                            (r"D:\New 目录\AgentDeskHook.exe", "hook", False),
                                            (r"C:\tools\python.exe", r"E:\repo\bridge\desk_hook.py", True),
                                            ("/opt/env/bin/python3.12", "/old/bridge/desk_hook.py", True)]:
            with self.subTest(command):
                hooks = legacy(command, entry, unfiltered)
                for groups in hooks.values():
                    if unfiltered:
                        groups[0]["hooks"][0].pop("async")
                additional = {"type": "command", "command": "leave-me"}
                hooks["Stop"][0]["hooks"].append(additional)
                hooks["Stop"].append(copy.deepcopy(hooks["Stop"][0]))
                hooks["MyHook"] = [{"hooks": [additional]}]
                custom = {**hooks["PreToolUse"][1], "matcher": "^AskUserQuestion$"}
                hooks["PreToolUse"].append(custom)
                put(self.cfg, dict(self.original, hooks=hooks))
                before = self.cfg.read_bytes()
                ready, removed, backup = migrate(self.home)
                self.assertTrue(ready)
                self.assertEqual(removed, 18)
                self.assertEqual(backup.read_bytes(), before)
                cleaned = self.cfg.read_bytes()
                self.assertEqual(json.loads(cleaned), dict(self.original, hooks={
                    "Stop": [{"hooks": [additional]}, {"hooks": [additional]}],
                    "MyHook": [{"hooks": [additional]}], "PreToolUse": [custom]}))
                self.assertEqual(migrate(self.home), (True, 0, None))
                self.assertEqual(cleaned, self.cfg.read_bytes())
        self.assertEqual(len(list(self.home.glob("*" + BACKUP_SUFFIX + "*"))), 4)
        self.assertFalse(self.codex.exists())

    def test_lookalikes_are_never_removed(self):
        original = self.original["hooks"]["Stop"][0]["hooks"][0]
        others = [{**original, **p} for p in (
            {"statusMessage": "custom"}, {"async": "true"}, {"timeout": 3},
            {"command": "AgentDeskHook.exe"}, {"command": "/folder/Another.exe"},
            {"args": ["hook", "--agent", "codex", "--port", "47824"]},
            {"args": [*original["args"], "--context"]},
            {"args": ["hook", "--agent", "claude", "--port", "0"]},
            {"args": ["hook", "--agent", "claude", "--port", "99999"]},
            {"args": ["/tmp/desk_hook.py", "--agent", "claude", "--port", "47824"]})]
        config = {"hooks": {"Stop": [{"hooks": others}, {"hooks": [original], "matcher": "custom"}],
                            "Unknown": [{"hooks": [original]}]}}
        saved = copy.deepcopy(config)
        self.assertEqual(remove_legacy(config), 0)
        self.assertEqual(saved, config)

    def test_no_install_disabled_project_old_or_incomplete_package_do_not_remove(self):
        self.assertEqual(migrate(self.home), (False, 0, None))
        self.assertFalse(self.cfg.exists())
        put(self.cfg, self.original)
        saved = self.cfg.read_bytes()
        self.assertEqual(migrate(self.home), (False, 0, None))
        for scope, version in [("project", "0.8.0"), ("local", "0.8.0"), ("user", "0.7.0")]:
            install(self.home, scope, version)
            self.assertEqual(migrate(self.home), (False, 0, None))
        root = install(self.home)
        self.assertTrue(plugin_ready(self.home, self.original))
        self.assertFalse(plugin_ready(self.home, dict(self.original, enabledPlugins={PLUGIN: False})))
        self.assertFalse(plugin_ready(self.home, dict(self.original, disableAllHooks=True)))
        file = root / "hooks/hooks.json"
        broken = json.loads(file.read_bytes())
        broken["hooks"]["PreToolUse"][0]["hooks"][0]["async"] = True
        put(file, broken)
        self.assertEqual(migrate(self.home), (False, 0, None))
        for missing in ("bin/session.mjs", "lib/link.mjs"):
            install(self.home)
            (root / missing).unlink()
            self.assertEqual(migrate(self.home), (False, 0, None))
        self.assertEqual(self.cfg.read_bytes(), saved)
        self.assertFalse(list(self.home.glob("*.bak*")))

    def test_failure_before_replace_keeps_original_and_does_not_clobber_edits(self):
        install(self.home)
        for raw in (b'{"hooks":', b'{"hooks":{},"hooks":{}}', b'{"hooks":{"Stop":1}}'):
            self.cfg.write_bytes(raw)
            with self.assertRaises(ValueError):
                migrate(self.home)
            self.assertEqual(self.cfg.read_bytes(), raw)
        put(self.cfg, self.original)
        before = self.cfg.read_bytes()
        with patch("desk_migration.os.replace", side_effect=PermissionError("locked")):
            with self.assertRaises(PermissionError):
                migrate(self.home)
        self.assertEqual(before, self.cfg.read_bytes())
        self.assertFalse(list(self.home.glob(".desk-migrate-*")))
        from desk_migration import _backup
        def concurrent(path, data):
            saved = _backup(path, data)
            path.write_bytes(b'{"model":"edited concurrently"}')
            return saved
        with patch("desk_migration._backup", side_effect=concurrent):
            with self.assertRaises(ValueError):
                migrate(self.home)
        self.assertEqual(json.loads(self.cfg.read_bytes()), {"model": "edited concurrently"})

    def test_legacy_flags_and_interactive_launcher_never_register_hooks(self):
        import desk_app
        with patch("builtins.input", side_effect=AssertionError("unexpected setup prompt")), \
                patch("desk_app.choose_serial_port", return_value=None), \
                patch("desk_bridge.main", return_value=0) as start:
            self.assertEqual(desk_app.main([]), 0)
            self.assertNotIn("--codex-auto", start.call_args.args[0])
        for flag in ("--install-claude-hooks", "--install-user-hooks", "--migrate-claude-hooks"):
            self.assertEqual(desk_bridge.main([flag]), 1)
            self.assertFalse(self.cfg.exists())
        install(self.home)
        put(self.cfg, self.original)
        for flag in ("--install-claude-hooks", "--install-user-hooks", "--migrate-claude-hooks"):
            self.assertEqual(desk_bridge.main([flag]), 0)
            self.assertNotIn("hooks", json.loads(self.cfg.read_bytes()))
            self.assertFalse(self.codex.exists())

    def test_startup_before_install_rechecks_upon_plugin_start(self):
        put(self.cfg, self.original)
        with desk_bridge.DeskServer(("127.0.0.1", 0), desk_bridge.DeskStore()) as server:
            server.check_migration()
            self.assertFalse(server.plugin_ready)
            install(self.home)
            now = time.time()
            server.sessions.exchange("a" * 32, {"at": int(now), "created": int(now * 1e6),
                "pid": os.getpid(), "session_id": "claude-" + "a" * 24, "hook_event_name": "SessionStart"},
                lambda: True)
            self.assertTrue(server.migration_requested.is_set())
            server.check_migration()
            self.assertTrue(server.plugin_ready)
            self.assertNotIn("hooks", json.loads(self.cfg.read_bytes()))
