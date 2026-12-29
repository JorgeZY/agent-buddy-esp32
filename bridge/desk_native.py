"""Local, authenticated Windows transport for the small Claude command hook.

The bridge owns the pipe and a delete-on-close key. Only the already running
bridge imports the display policies. No hook JSON is written to disk or sent
over HTTP here. See desk_hook_win.c for the other end of the protocol.
"""
from collections import OrderedDict
from concurrent.futures import ThreadPoolExecutor
import heapq
import hmac
import json
import os
import secrets
import struct
import threading

from desk_hook import MAX_INPUT, context_sample, interaction_output, interaction_request, sanitize_event
from desk_interaction import INTERACTION_BODY_BYTES

if os.name == "nt":
    import _winapi as win
    from multiprocessing.connection import PipeConnection


HEADER = struct.Struct("<32sc16sQ")
MAX_REPLY = 32 * 1024
PIPE_REJECT_REMOTE_CLIENTS = 0x08
REORDER_SECONDS = .04
PIPE_BACKLOG = 32
BOUNDARIES = {"SessionStart", "UserPromptSubmit", "Stop", "StopFailure", "SessionEnd"}
ORDER_SENSITIVE = BOUNDARIES | {"Notification", "PreCompact", "PostCompact"}


class NativeHooks:
    def __init__(self, server, home):
        self.server = server
        self.key = secrets.token_bytes(32)
        self.address = rf"\\.\pipe\AgentDeskHook-v1-{server.server_port}-{os.getpid()}"
        self.stopped = threading.Event()
        self.capacity = threading.BoundedSemaphore(128)
        self.workers = ThreadPoolExecutor(max_workers=24, thread_name_prefix="claude-hook")
        self.order = threading.Condition()
        self.pending = []
        self.sequence = 0
        self.sessions = OrderedDict()
        self.listener = threading.Thread(target=self._listen, name="claude-hooks", daemon=True)
        home.mkdir(parents=True, exist_ok=True, mode=0o700)
        self.path = home / f".agent-desk-hook-{server.server_port}.key"
        self.accepts = []
        try:
            for i in range(PIPE_BACKLOG):
                self.accepts.append(self._accept(first=i == 0))
            # No stale readiness file after a crash. Never follow or overwrite
            # an existing file. The native client checks the PID before sending.
            flags = os.O_CREAT | os.O_EXCL | os.O_WRONLY | os.O_BINARY | os.O_TEMPORARY
            self.endpoint = os.open(self.path, flags, 0o600)
            try:
                os.write(self.endpoint, struct.pack("<I32s", os.getpid(), self.key))
                self.listener.start()
            except BaseException:
                os.close(self.endpoint)
                raise
        except BaseException:
            self._cancel_accepts()
            raise

    def _accept(self, *, first=False):
        flags = win.PIPE_ACCESS_DUPLEX | win.FILE_FLAG_OVERLAPPED
        if first:
            flags |= win.FILE_FLAG_FIRST_PIPE_INSTANCE
        handle = win.CreateNamedPipe(self.address, flags,
                                     win.PIPE_TYPE_MESSAGE | win.PIPE_READMODE_MESSAGE | PIPE_REJECT_REMOTE_CLIENTS,
                                     win.PIPE_UNLIMITED_INSTANCES, MAX_REPLY + 65, 16384, 50, win.NULL)
        try:
            return handle, win.ConnectNamedPipe(handle, overlapped=True)
        except OSError as error:
            # A writer can connect, send its message and exit between the
            # two Win32 calls. The server can still read the buffered message.
            if error.winerror == win.ERROR_NO_DATA:
                return handle, None
            win.CloseHandle(handle)
            raise

    def _cancel_accepts(self):
        for handle, operation in self.accepts:
            if operation:
                operation.cancel()
                operation.GetOverlappedResult(True)
            win.CloseHandle(handle)
        self.accepts.clear()

    def _listen(self):
        # A tool batch may start many hooks before Python gets scheduled.
        # Keep accepts posted and replenish each one before doing any work.
        try:
            while not self.stopped.is_set():
                index = next((i for i, (_, op) in enumerate(self.accepts) if op is None), None)
                if index is None:
                    index = win.WaitForMultipleObjects([op.event for _, op in self.accepts], False, 100)
                    if index == win.WAIT_TIMEOUT:
                        continue
                handle, operation = self.accepts.pop(index)
                if operation:
                    operation.GetOverlappedResult(True)
                self.accepts.append(self._accept())
                connection = PipeConnection(handle)
                if not self.capacity.acquire(blocking=False):
                    connection.close()
                    continue
                self.workers.submit(self._serve, connection)
        finally:
            os.close(self.endpoint)
            self._cancel_accepts()

    def close(self):
        self.stopped.set()
        with self.order:
            self.order.notify_all()
        self.listener.join()
        self.workers.shutdown()

    def _ordered(self, created, operation):
        # Async child scheduling and stdin length can invert adjacent events.
        # Order a bounded window by process creation time. Only sanitized
        # updates run under the lock, never a wait for the user's response.
        with self.order:
            self.sequence += 1
            ticket = created, self.sequence
            heapq.heappush(self.pending, ticket)
            self.order.wait_for(self.stopped.is_set, REORDER_SECONDS)
            self.order.wait_for(lambda: self.stopped.is_set() or ticket == self.pending[0])
            if self.stopped.is_set():
                return
            heapq.heappop(self.pending)
            try:
                operation()
            finally:
                self.order.notify_all()

    def _status(self, created, payload):
        # A hook suspended beyond the reorder window must not reset a newer
        # turn or reopen a finished one, even if the CLI omitted prompt_id.
        # Parallel tool results within a turn still match by their own IDs.
        sid, event = payload["session_id"], payload["hook_event_name"]
        latest, boundary = self.sessions.get(sid, (0, 0))
        if "worker_id" not in payload:
            if created < boundary or (created < latest and event in ORDER_SENSITIVE):
                return
            if event in BOUNDARIES and not (event == "SessionStart" and payload["source"] == "compact"):
                boundary = created
            self.sessions[sid] = max(latest, created), boundary
            self.sessions.move_to_end(sid)
            if len(self.sessions) > 128:
                self.sessions.popitem(last=False)
        self.server.observe_hook(payload)

    def _serve(self, connection):
        try:
            with connection:
                if not connection.poll(.3):
                    return
                frame = connection.recv_bytes(HEADER.size + MAX_INPUT)
                if len(frame) <= HEADER.size:
                    return
                signature, mode, _, created = HEADER.unpack_from(frame)
                if not hmac.compare_digest(signature, hmac.digest(self.key, frame[32:], "sha256")):
                    return
                event = json.loads(frame[HEADER.size:])
                del frame
                if mode == b"S":
                    payload = sanitize_event(event)
                    del event
                    self._ordered(created, lambda: self._status(created, payload))
                elif mode == b"C":
                    sample = context_sample(event)
                    self._ordered(created, lambda: self.server.store.observe_context(sample))
                elif mode == b"I" and not self.server.plugin_ready:
                    self._interact(connection, event, signature, created)
        except (EOFError, OSError, ValueError, TypeError, RecursionError):
            # A malformed event or departing terminal must not stop the listener.
            pass
        finally:
            self.capacity.release()

    def _interact(self, connection, event, signature, created):
        device = self.server.device
        if not device or not device.interaction_ready():
            return
        request = interaction_request(event)
        if (not request or self.server.uses_plugin(request["session_id"])
                or len(json.dumps(request, ensure_ascii=False).encode()) > INTERACTION_BODY_BYTES):
            return

        def peer_open():
            try:
                # Also cover a terminal event between the ack and wait().
                _, boundary = self.sessions.get(request["session_id"], (0, 0))
                return created >= boundary and not self.stopped.is_set() and not connection.poll(0)
            except (OSError, EOFError):
                return False

        self._ordered(created, lambda: peer_open() and connection.send_bytes(b"W"))
        if not peer_open():
            return
        result = device.interactions.wait(request, device.interaction_ready, peer_open)
        decision = interaction_output(event, request, result)
        if decision is not None and peer_open():
            body = json.dumps(decision, ensure_ascii=False, separators=(",", ":")).encode() + b"\n"
            if len(body) <= MAX_REPLY:
                signed = b"R" + signature + body
                connection.send_bytes(hmac.digest(self.key, signed, "sha256") + signed)
