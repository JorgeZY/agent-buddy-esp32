"""In-memory rendezvous between the attached Desk and opt-in Claude listeners.

Only USB can create an action. A plugin can offer a one-use handle, never an
instruction for the display to execute. No Hub credentials, session IDs, raw
letter IDs or draft bodies in diagnostics, the state store, or the public API.
"""

import re
import secrets
import threading
import time

from desk_personal import FEED_LIMIT, marker

RELAY_PATH = "/api/v1/personal/relay"
RELAY_BYTES = 32 * 1024
TOKEN = re.compile(r"[a-f0-9]{32}")
ACTION = re.compile(rb"team ([a-f0-9]{32}) (start|review|send|close)")
LEASE = 5
DELIVERY = 9
BUSY_WAIT = 120
MAX_LISTENERS = 32


def require(ok):
    if not ok:
        raise ValueError("invalid team relay")


def ticket(value):
    require(isinstance(value, str) and TOKEN.fullmatch(value))
    return value


def body(value, size, optional=False):
    require(isinstance(value, str) and len(value) <= size and (optional or value.strip()))
    require(not re.search(r"[\x00-\x08\x0b-\x1f\x7f\u202a-\u202e\u2066-\u2069\ud800-\udfff]", value))
    return value


def offers(rows, busy):
    require(type(busy) is bool)
    require(isinstance(rows, list) and len(rows) <= FEED_LIMIT)
    result = {}
    ids = set()
    for row in rows:
        require(isinstance(row, dict))
        key = marker(row.get("key"))
        token = ticket(row.get("ticket"))
        stage, action = row.get("stage"), row.get("action")
        require(key not in result and token not in ids)
        require(stage in ("open", "accepted", "working"))
        require(action == "start" or (action == "review" and stage == "working"))
        result[key] = {"stage": stage, "action": action, "ticket": token}
        if action == "start":
            result[key].update(stamp=ticket(row.get("stamp")), busy=busy)
        ids.add(token)
    return result


class DeskRelay:
    def __init__(self, clock=time.monotonic):
        self.lock = threading.Lock()
        self.clock = clock
        self.nonces = {}
        self._reset("")

    def _reset(self, stream):
        self.stream = stream
        self.epoch = secrets.token_hex(16)
        self.visible = {}
        self.listeners = {}
        self.pending = {}
        self.feedback = {}
        self.review = None
        self.last_frame = 0
        self.refresh_after = 0

    def disconnect(self):
        with self.lock:
            if self.stream:
                self._reset("")

    def _live(self, key):
        # A collision, including two competing instances of a session, disables
        # the row until a single unambiguous listener remains.
        matches = [(owner, rows[key]) for owner, (_, rows) in self.listeners.items()
                   if key in rows and rows[key]["stage"] == self.visible.get(key)]
        return matches[0] if len(matches) == 1 else (None, None)

    def _expire(self, now):
        for owner, (until, _) in list(self.listeners.items()):
            if until <= now:
                del self.listeners[owner]
        for key, (_, until) in list(self.feedback.items()):
            if until <= now or key not in self.visible:
                del self.feedback[key]
        for key, item in list(self.pending.items()):
            if key not in self.visible or self.visible[key] != item["row"]["stage"]:
                # A fresh Hub projection outranks transient local feedback.
                del self.pending[key]
                continue
            # The sender can replace a draft between a USB tap and the next
            # exchange. Drop the obsolete tap now, without waiting for a
            # receipt from a handler that will never see it.
            current = self.listeners.get(item["owner"], (None, {}))[1].get(key)
            if item["queued"]:
                same = current and current.get("stamp") == item["row"]["stamp"]
            else:
                same = current and current["ticket"] == item["row"]["ticket"]
            if item["until"] <= now or (not item["delivered"] and not same):
                del self.pending[key]
                self.feedback[key] = ("failed", now + 3)
        if self.review:
            key, view = self.review
            _, row = self._live(key)
            if not row or row["ticket"] != view["ticket"]:
                self.review = None

    def _tap(self, line, now):
        match = ACTION.fullmatch(line)
        if not match:
            return
        handle, action = (value.decode("ascii") for value in match.groups())
        if action in ("send", "close"):
            if not self.review or self.review[1]["send"] != handle:
                return
            key = self.review[0]
            self.review = None
            if action == "close":
                return
            owner, row = self._live(key)
        else:
            if self.review:
                return
            hits = []
            for key in self.visible:
                owner, row = self._live(key)
                if row and row["ticket"] == handle and row["action"] == action:
                    hits.append((key, owner, row))
            if len(hits) != 1:
                return
            key, owner, row = hits[0]
        if (not row or key in self.feedback or
                any(item["owner"] == owner or item["action"] == "review"
                    for item in self.pending.values())):
            return
        queued = action == "start" and row["busy"]
        self.pending[key] = {"owner": owner, "row": row, "action": action, "ticket": handle,
                             "queued": queued, "until": now + (BUSY_WAIT if queued else DELIVERY),
                             "delivered": False}

    def project(self, team, lines):
        """Only called on the USB path, never while building a file or GET response."""
        feed = team["feed"]
        now = self.clock()
        with self.lock:
            if feed["stream"] != self.stream or now - self.last_frame > 3:
                self._reset(feed["stream"])
            self.last_frame = now
            self.visible = {row["key"]: row["stage"] for row in feed["in"]
                            if row["stage"] in ("open", "accepted", "working")}
            self._expire(now)
            for line in lines:
                if line.startswith(b"team "):
                    self._tap(line, now)
            rows = []
            for row in feed["in"]:
                key = row["key"]
                _, live = self._live(key)
                if key in self.pending:
                    status = {"start": "starting", "review": "loading", "send": "sending"}
                    pending = self.pending[key]
                    op = {"action": "queued" if pending["queued"] else status[pending["action"]]}
                elif (key in self.feedback and not
                      (live and live["action"] == "review" and self.feedback[key][0] == "started")):
                    op = {"action": self.feedback[key][0]}
                elif live:
                    if self.feedback.get(key, (None,))[0] == "started":
                        self.feedback.pop(key)
                    op = {"action": "queue" if live.get("busy") else live["action"],
                          "ticket": live["ticket"]}
                else:
                    rows.append(row)
                    continue
                rows.append({**row, "op": op})
            projected = {**feed, "in": rows}
            if self.review:
                projected["review"] = self.review[1]
            return {**team, "feed": projected}

    def _accept_review(self, owner, view):
        require(isinstance(view, dict))
        request = ticket(view.get("ticket"))
        send = ticket(view.get("send"))
        require(request != send)
        for key, item in self.pending.items():
            if (item["owner"] == owner and item["delivered"] and item["action"] == "review"
                    and item["ticket"] == request and self._live(key) == (owner, item["row"])):
                self.review = (key, {"ticket": request, "send": send,
                                     "answer": body(view.get("answer"), 4000),
                                     "source": body(view.get("source"), 300, optional=True)})
                del self.pending[key]
                break

    def _receipt(self, owner, receipt, now):
        require(isinstance(receipt, dict))
        handle, result = ticket(receipt.get("ticket")), receipt.get("result")
        for key, item in self.pending.items():
            if item["owner"] == owner and item["ticket"] == handle and item["delivered"]:
                require(result == "failed" or (item["action"], result) in
                        (("start", "started"), ("send", "sent")))
                del self.pending[key]
                self.feedback[key] = (result, now + 3)
                return True
        return False

    def exchange(self, nonce, data, refresh):
        """Called only after authenticating both the entire request and its nonce."""
        require(isinstance(data, dict) and type(data.get("at")) is int
                and abs(time.time() - data["at"]) <= 6)
        owner = ticket(data.get("owner"))
        rows = offers(data.get("offers"), data.get("busy", False))
        now = self.clock()
        with self.lock:
            self.nonces = {k: v for k, v in self.nonces.items() if v > now}
            require(nonce not in self.nonces and len(self.nonces) < 2048)
            self.nonces[nonce] = now + 14
            if not self.stream or now - self.last_frame > 3:
                return {}
            self._expire(now)
            result = {"stream": self.stream, "epoch": self.epoch,
                      "visible": ",".join(k + v for k, v in sorted(self.visible.items()))}
            if data.get("stream") != self.stream or data.get("epoch") != self.epoch:
                return result
            self.listeners.pop(owner, None)
            if rows:
                require(len(self.listeners) < MAX_LISTENERS)
                self.listeners[owner] = (now + LEASE, rows)
            if "receipt" in data and self._receipt(owner, data["receipt"], now):
                refresh()
            if now >= self.refresh_after and any(
                    row["stage"] == "working" and self.visible.get(key) in ("accepted", "open")
                    for key, row in rows.items()):
                # A very short Claude turn can finish just after the accept
                # receipt. Wake the feed worker instead of waiting for a poll.
                self.refresh_after = now + 3
                refresh()
            if "review" in data:
                self._accept_review(owner, data["review"])
            self._expire(now)
            if self.review and self._live(self.review[0])[0] == owner:
                result["review"] = self.review[1]["send"]
            for key, item in self.pending.items():
                current, row = self._live(key)
                if item["owner"] != owner or item["delivered"] or current != owner:
                    continue
                if item["action"] == "start":
                    if row.get("stamp") != item["row"]["stamp"]:
                        continue
                    if not item["queued"] and row["ticket"] != item["ticket"]:
                        continue
                    if row["busy"]:
                        if not item["queued"]:
                            item.update(queued=True, until=now + BUSY_WAIT)
                        continue
                    # A new Stop listener may inherit a queued tap only within
                    # the same process lifetime, stream, USB epoch and revision.
                    item.update(queued=False, ticket=row["ticket"], until=now + DELIVERY)
                elif row != item["row"]:
                    continue
                item["delivered"] = True
                result["event"] = {"action": item["action"], "ticket": item["ticket"]}
                break
            return result
