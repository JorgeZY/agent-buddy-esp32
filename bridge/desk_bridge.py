#!/usr/bin/env python3
"""Small local metadata bridge for the 480x272 LVGL Agent Desk.

The optional USB connection uses an explicitly selected serial port.
"""
import argparse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import threading
import time

from codex_desk import codex_sessions_dir, follow_recent
from desk_detail import display_preview
from desk_hook import CODEX_STALE_EVENT, EVENTS, accepts_event, limited

HERE = Path(__file__).resolve().parent
DEFAULT_SNAPSHOT = HERE / "state" / "desk-live.json"
CARD_COUNT = 3
MAX_SESSIONS = 30
USB_LINE_BYTES = 128 * 1024
USB_CHUNK_BYTES = 2048
USB_CHUNK_PAUSE = .004
ACTIVE = {"thinking", "working", "waiting"}
TOOL_EVENTS = {"PreToolUse", "PermissionRequest", "PostToolUse", "PostToolUseFailure"}
DETAIL_EVENTS = TOOL_EVENTS | {"Stop", "StopFailure", "SessionEnd", CODEX_STALE_EVENT}
TOOL_ACTIONS = {"Bash": "运行命令", "PowerShell": "运行命令", "Read": "阅读文件",
                "Edit": "修改文件", "Write": "编写文件", "Grep": "搜索代码",
                "Glob": "搜索文件", "WebFetch": "读取网页", "WebSearch": "搜索资料"}


def write_atomic(path, value):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    temp = path.with_name(path.name + f".{os.getpid()}.tmp")
    temp.write_text(json.dumps(value, ensure_ascii=False, separators=(",", ":")), encoding="utf-8")
    try:
        # Windows readers may briefly deny replacement while their fopen handle
        # is alive. Keep the previous complete snapshot until a retry succeeds.
        for attempt in range(10):
            try:
                os.replace(temp, path)
                break
            except PermissionError:
                if attempt == 9:
                    raise
                time.sleep(.01)
    finally:
        temp.unlink(missing_ok=True)


def empty_slot(index):
    agent = "codex" if index == 0 else "claude"
    return {"agent": agent, "session_id": f"offline-{agent}-{index+1}",
            "project": "等待会话", "state": "offline", "action": "等待终端事件",
            "detail": "", "connected": False,
            "demo": False, "elapsed_seconds": None}


class DeskStore:
    def __init__(self, event_timeout=120, clock=time.monotonic):
        self.clock = clock
        self.event_timeout = event_timeout
        self.lock = threading.RLock()
        self.slots = [None] * CARD_COUNT

    def handle(self, event):
        if not isinstance(event, dict):
            raise ValueError("object required")
        agent, sid, name = event.get("agent"), event.get("session_id"), event.get("hook_event_name")
        if not accepts_event(agent, name):
            raise ValueError("unsupported event")
        if not isinstance(sid, str) or not re.fullmatch(r"(?:claude|codex)-[a-f0-9]{24}", sid) or not sid.startswith(agent + "-"):
            raise ValueError("sanitized session identifier required")
        # Read only the normalized preview and run the display filter at both boundaries.
        project = limited(event.get("project", ""), 127) or "Unknown project"
        preview = display_preview(event.get("tool_preview")) if name in DETAIL_EVENTS else ""
        tool = event.get("tool_name", "Tool")
        if not isinstance(tool, str) or not re.fullmatch(r"[A-Za-z0-9_.:-]{1,120}", tool):
            tool = "Tool"
        with self.lock:
            now = self.clock()
            index = next((i for i, s in enumerate(self.slots) if s and s["session_id"] == sid), None)
            if index is None:
                # Ignore late termination and non-state notifications for unseen
                # sessions rather than evicting a visible active session.
                if name in ("SessionEnd", "Notification"):
                    return
                index = next((i for i, s in enumerate(self.slots) if s is None and empty_slot(i)["agent"] == agent), None)
                if index is None:
                    index = next((i for i, s in enumerate(self.slots) if s is None), None)
                if index is None:
                    if len(self.slots) == MAX_SESSIONS:
                        for s in self.slots:
                            self._refresh(s, now)
                        victim = min(range(MAX_SESSIONS),
                                     key=lambda i: (self.slots[i]["state"] != "offline", self.slots[i]["seen"]))
                        self.slots.pop(victim)
                    index = len(self.slots)
                    self.slots.append(None)
                self.slots[index] = {**empty_slot(index), "agent": agent, "session_id": sid,
                                     "elapsed": None, "anchor": now, "seen": now, "tool_name": ""}
            s = self.slots[index]
            self._freeze(s, now)
            state, action = s["state"], s["action"]
            if name == "SessionStart":
                if event.get("source") != "compact" or state not in ACTIVE:
                    state, action = "idle", "等待输入"
                    s["elapsed"] = None
                    if event.get("source") != "compact":
                        s.update(detail="", tool_name="")
            elif name == "UserPromptSubmit":
                s["elapsed"] = 0.0
                s.update(detail="", tool_name="")
                state, action = "thinking", "分析任务"
            elif name == "PreToolUse":
                if tool == "AskUserQuestion":
                    state, action = "waiting", "请回到终端回答"
                else:
                    state, action = "working", TOOL_ACTIONS.get(tool, "调用工具")
            elif name in ("PostToolUse", "PostCompact"):
                state, action = "thinking", "继续分析"
            elif name in ("PostToolUseFailure", "StopFailure"):
                state, action = "error", "工具返回错误" if name == "PostToolUseFailure" else "本轮遇到问题"
            elif name == "PermissionRequest":
                state, action = "waiting", "请回到终端确认"
            elif name == "Notification":
                kind = event.get("notification_type")
                if kind in ("permission_prompt", "elicitation_dialog"):
                    state, action = "waiting", "请回到终端处理"
                elif kind == "idle_prompt":
                    state, action = "idle", "等待输入"
                else:
                    return
            elif name == "PreCompact":
                state, action = "thinking", "整理上下文"
            elif name == "Stop":
                state, action = "done", "本轮回复结束"
            elif name == "SessionEnd":
                state, action = "offline", "会话已结束"
            elif name == CODEX_STALE_EVENT:
                state, action = "offline", "实时状态未知"
            if preview:
                s["detail"] = preview
            if name in TOOL_EVENTS and tool != "Tool":
                s["tool_name"] = tool
            s.update(project=project, state=state, action=action,
                     connected=state != "offline", demo=False, seen=now, anchor=now)

    def _freeze(self, s, now):
        if s["state"] in ACTIVE and s["elapsed"] is not None:
            # Once event freshness expires the bridge stops claiming active time.
            until = min(now, s["seen"] + self.event_timeout)
            s["elapsed"] += max(0, until - s["anchor"])
        s["anchor"] = now

    def _refresh(self, s, now):
        self._freeze(s, now)
        if s["state"] != "offline" and now - s["seen"] > self.event_timeout:
            s.update(state="offline", connected=False, action="实时状态未知")

    def snapshot(self, epoch_ms=None):
        records = []
        with self.lock:
            now = self.clock()
            for i, s in enumerate(self.slots):
                if s is None:
                    records.append(empty_slot(i))
                    continue
                self._refresh(s, now)
                record = {key: s[key] for key in ("agent", "session_id", "project", "state", "action", "detail", "connected", "demo")}
                if not record["detail"] and s["tool_name"]:
                    record["detail"] = "Tool: " + s["tool_name"]
                record["elapsed_seconds"] = min(31536000, max(0, int(s["elapsed"]))) if s["elapsed"] is not None else None
                records.append(record)
        value = {"generated_at_ms": epoch_ms if epoch_ms is not None else int(time.time() * 1000),
                 "sessions": records[:CARD_COUNT]}
        if len(records) > CARD_COUNT:
            value["overflow_sessions"] = records[CARD_COUNT:]
        return value

    def disconnect(self):
        with self.lock:
            now = self.clock()
            for s in self.slots:
                if s:
                    self._freeze(s, now)
                    s.update(state="offline", connected=False, action="连接已断开")


class DeskServer(ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = os.name != "nt"

    def __init__(self, address, store, device=None):
        self.store = store
        self.device = device
        super().__init__(address, DeskHandler)


class DeskHandler(BaseHTTPRequestHandler):
    def setup(self):
        super().setup()
        self.connection.settimeout(2)

    def allowed(self):
        return (not self.headers.get("Origin") and self.headers.get("Sec-Fetch-Site") in (None, "none")
                and self.headers.get("Host", "") in
                (f"127.0.0.1:{self.server.server_port}", f"localhost:{self.server.server_port}"))

    def reply(self, code, body=b"", content_type="text/plain"):
        self.send_response(code)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        if not self.allowed():
            self.reply(403); return
        if self.path != "/hook":
            self.reply(404); return
        try:
            n = int(self.headers.get("Content-Length", "0"))
            if not 0 < n <= 4096 or self.headers.get("Transfer-Encoding"):
                raise ValueError("size")
            raw = self.rfile.read(n)
            if len(raw) != n:
                raise ValueError("partial")
            self.server.store.handle(json.loads(raw))
            self.reply(204)
        except (ValueError, TypeError, OSError):
            self.reply(400)

    def do_GET(self):
        if not self.allowed():
            self.reply(403); return
        if self.path == "/status":
            value = self.server.store.snapshot()
        elif self.path == "/device":
            value = self.server.device.status() if self.server.device else None
        else:
            self.reply(404); return
        self.reply(200, json.dumps(value, ensure_ascii=False).encode(), "application/json; charset=utf-8")

    def log_message(self, *unused):
        pass


def settings(port=47824):
    # Official exec-form hook arguments avoid shell quoting and injection.
    handler = {"type": "command", "command": str(Path(sys.executable).resolve()),
               "args": [str(HERE / "desk_hook.py"), "--agent", "claude", "--port", str(port)],
               "timeout": 2}
    return {"hooks": {event: [{"hooks": [handler.copy()]}] for event in EVENTS}}


class DeskDevice:
    def __init__(self, port):
        import serial

        self.port = port
        self.link = serial.Serial(baudrate=115200, timeout=0, write_timeout=.5)
        self.link.dtr = False
        self.link.rts = False
        self.link.port = port
        self.ready = False
        self.received = b""
        self.report = None
        self.next_probe = 0

    def status(self):
        report = self.report
        if report and time.monotonic() - report[0] <= 3:
            return {"status": report[1]}
        return None

    def publish(self, snapshot):
        try:
            if not self.link.is_open:
                self.link.open()
            now = time.monotonic()
            self.received += self.link.read_all()
            complete, _, self.received = self.received.rpartition(b"\n")
            self.received = self.received[-1024:]
            for row in complete.splitlines():
                if row.startswith(b"DESK/1 PSRAM=") and len(row) <= 512 and row.isascii():
                    self.report = (now, row.decode("ascii"))
            if not self.ready:
                if not self.report:
                    self.link.write(b"\nping\n")
                    return
                self.ready = True
                print(f"Agent Desk USB connected on {self.port}", flush=True)
            overflow = snapshot.get("overflow_sessions")
            if overflow:
                capability = re.search(r"(?:^|\s)CAPACITY=([0-9]{1,3})(?=\s|$)", self.report[1])
                capacity = int(capability[1]) if capability else CARD_COUNT
                available = max(0, capacity - CARD_COUNT)
                if available < len(overflow):
                    snapshot = snapshot.copy()
                    if available:
                        snapshot["overflow_sessions"] = overflow[:available]
                    else:
                        snapshot.pop("overflow_sessions")
            frame = json.dumps(snapshot, ensure_ascii=False, separators=(",", ":")).encode("utf-8") + b"\n"
            if len(frame) > USB_LINE_BYTES:
                print("Agent Desk USB snapshot exceeds the line buffer", file=sys.stderr, flush=True)
                return
            for offset in range(0, len(frame), USB_CHUNK_BYTES):
                if offset:
                    time.sleep(USB_CHUNK_PAUSE)
                chunk = frame[offset:offset + USB_CHUNK_BYTES]
                if self.link.write(chunk) != len(chunk):
                    raise OSError("Incomplete Agent Desk USB write")
            if now >= self.next_probe:
                self.link.write(b"ping\n")
                self.next_probe = now + 1
        except OSError:
            if self.ready:
                print(f"Agent Desk USB disconnected from {self.port}", flush=True)
            self.close()

    def close(self):
        self.link.close()
        self.ready = False
        self.received = b""
        self.report = None
        self.next_probe = 0


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--port", type=int, default=47824)
    p.add_argument("--snapshot", type=Path, default=DEFAULT_SNAPSHOT)
    p.add_argument("--event-timeout", type=int, default=120)
    p.add_argument("--write-settings", type=Path, help="Only generate a Claude --settings file; no global config edit")
    p.add_argument("--simulator", type=Path, help="Run desktop renderer as a managed child")
    p.add_argument("--serial-port", help="Send live status over USB to an Agent Desk device, e.g. COM3")
    p.add_argument("--codex-auto", action="store_true", help="Track recent local interactive Codex sessions")
    p.add_argument("--duration", type=float, default=0, help="Optional bridge run time for smoke tests")
    args = p.parse_args(argv)
    if not 1 <= args.port <= 65535 or not 10 <= args.event_timeout <= 86400:
        p.error("port must be 1..65535; event timeout 10..86400")
    if args.write_settings:
        write_atomic(args.write_settings, settings(args.port))
        print(str(args.write_settings.resolve()))
        return 0
    if args.simulator and not args.simulator.is_file():
        p.error("Simulator executable missing. Run start-simulator.cmd first to build it.")
    device = DeskDevice(args.serial_port) if args.serial_port else None
    store = DeskStore(args.event_timeout)
    try:
        server = DeskServer(("127.0.0.1", args.port), store, device)
    except OSError:
        print(f"Cannot listen on 127.0.0.1:{args.port}; another bridge may already be running.", file=sys.stderr)
        return 1
    write_atomic(args.snapshot, store.snapshot())
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    child = None
    codex_watcher = None
    codex_stop = threading.Event()
    start = time.monotonic()
    print(f"Agent Desk live bridge: 127.0.0.1:{args.port}\nSnapshot: {args.snapshot.resolve()}", flush=True)
    try:
        if args.codex_auto:
            def publish_codex(event):
                if codex_stop.is_set():
                    return False
                store.handle(event)
                return True

            codex_watcher = threading.Thread(target=follow_recent,
                                             args=(codex_sessions_dir(), publish_codex, codex_stop),
                                             name="codex-rollouts", daemon=True)
            codex_watcher.start()
        if args.simulator:
            child = subprocess.Popen([str(args.simulator.resolve()), "--live-file", str(args.snapshot.resolve())])
        while not child or child.poll() is None:
            if args.duration and time.monotonic() - start >= args.duration:
                break
            snapshot = store.snapshot()
            write_atomic(args.snapshot, snapshot)
            if device:
                device.publish(snapshot)
            time.sleep(.5)
    except KeyboardInterrupt:
        pass
    finally:
        if codex_watcher:
            codex_stop.set()
            codex_watcher.join(timeout=3)
        server.shutdown(); server.server_close()
        store.disconnect()
        snapshot = store.snapshot()
        write_atomic(args.snapshot, snapshot)
        if device:
            if device.ready:
                device.publish(snapshot)
            device.close()
        if child and child.poll() is None:
            child.terminate()
            try: child.wait(timeout=3)
            except subprocess.TimeoutExpired: child.kill(); child.wait()
    return child.returncode if child and child.returncode and child.returncode > 0 else 0


if __name__ == "__main__":
    sys.exit(main())
