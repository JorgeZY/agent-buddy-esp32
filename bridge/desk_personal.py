"""Local, read-only Agent Desk API and optional Team Hub display link.

A separate worker owns all file/network I/O. USB, Claude hooks and the local HTTP
handler only see a bounded immutable projection. An unplugged Desk is optional.
"""
from http.client import HTTPConnection, HTTPSConnection, HTTPException
import json
import os
from pathlib import Path
import re
import threading
import time
from urllib.parse import urlsplit

MAX_BYTES = 32768  # 12 question cards, three slots and two 16 x 16 portraits per pair
FEED_LIMIT = 6
STAGES = ("open", "accepted", "working", "replied", "done", "declined", "cancelled", "expired")
POLL_SECONDS = 10
STALE_SECONDS = 25
KINDS = ("send", "accept", "reply", "review")

# TeamHub built-ins are complete 16 × 16 grids, including asymmetrical details.
# Travellers and user-designed portraits arrive as pixels and pass through.
BASES = {
    "fox": (
        "0010000000000100001100000000110000165111111561000017f766665f7100"
        "0015666655555100001776665677510000168176678151000017711771177100"
        "0111f771177f10001761117557110000176191444451100016519aa66a54a100"
        "0151a9a66a49a1000011799aa9a7100000001111111100000000131001310000"
    ),
    "raccoon": (
        "0000000000000000000110000001100000122111111221000122115665112210"
        "011165555555111001a1773553771a101a128115581121a11a121177771121a1"
        "01113f7117f31110155111755711000012315166665110001331544111644100"
        "0124155315444100001713231547100000001111111100000000131001310000"
    ),
    "chick": (
        "0000000110000000000001178810000000011776777710000001dddddddd1000"
        "0001666666661000001666666666610000168166668161000016611666116100"
        "00016f1441f6100000001115511100000001c171171d10000001c771477dd100"
        "0001dccd4dccd10000017ccddcc7100000001111111100000000141001410000"
    ),
    "snow": (
        "0010000000000100001100000000110000187111111781000018f78888ff7100"
        "0018888888f8710000187888881f710000188178887171000018811881188100"
        "01117f7117f7100018811187781100001781e1fff31e10001881ee77f31ee100"
        "017e1553177ee10000171323177e7100000011111111000000001e1001e10000"
    ),
    "panda": (
        "0000001001110000000110a1911011000012211a111221000122118988112210"
        "0111888888881110001122188122110000121818818121000012111881112100"
        "00017f7117f71000000011877811000000019166651a100000019aa6116aa100"
        "000a1553199aa10000071323199a7100000011111111000000001a1001a10000"
    ),
    "mint": (
        "0000001001110000000010919101000000016111111610000011617777161100"
        "1ff19999999a1ff11f3999999999a3311f1981999981a131031991199911a130"
        "01119f9119f91100199a11aaaa119a9101a1f166651f1a100011ff776166f100"
        "000133f76f3310000001f346643f100000001111111100000000131001310000"
    ),
}


def sprite(value):
    if not isinstance(value, str):
        raise ValueError("pixel type")
    if value in BASES:
        return BASES[value]
    if not re.fullmatch("[0-9a-f]{256}", value) or not value.strip("0"):
        raise ValueError("invalid pixel grid")
    return value


def label(value, limit=10):
    if (not isinstance(value, str) or not 1 <= len(value) <= limit or
            re.search(r"[\x00-\x1f\x7f\u202a-\u202e\u2066-\u2069\ud800-\udfff]", value)):
        raise ValueError("invalid team label")
    return value


def marker(value):
    if not isinstance(value, str) or not re.fullmatch(r"[0-9a-f]{16}", value):
        raise ValueError("invalid desk marker")
    return value


def visitor(row, limit=20):
    """An optional visitor must never obscure a question or supply an unverified label alone."""
    if "peer_avatar" not in row:
        return {}
    try:
        result = {"peer_avatar": sprite(row["peer_avatar"])}
        if "peer_agent" in row:
            result["peer_agent"] = label(row["peer_agent"], limit)
        return result
    except ValueError:
        return {}


def questions(data):
    """Keep only the opted-in title and display labels, never a body or actionable ID."""
    notice = data["notice"]
    result = {"stream": marker(data["stream"]), "notice": "" if notice == "" else marker(notice)}
    seen = set()
    for direction in ("in", "out"):
        rows = data[direction]
        if not isinstance(rows, list) or len(rows) > FEED_LIMIT:
            raise ValueError("invalid question list")
        result[direction] = []
        for row in rows:
            key = marker(row["key"])
            if key in seen or row["stage"] not in STAGES:
                raise ValueError("invalid question")
            seen.add(key)
            result[direction].append({
                "key": key, "stage": row["stage"], "peer": label(row["peer"], 20),
                "agent": "" if row["agent"] == "" else label(row["agent"], 20),
                "topic": label(row["topic"], 60), "avatar": sprite(row["avatar"]),
                **visitor(row),
                **({"mission": label(row["mission"], 240)} if "mission" in row else {}),
            })
    return result


def titles_only(team):
    """Keep earlier question-capable displays and tight frames within their original budget."""
    if "feed" not in team:
        return team
    feed = team["feed"]
    return {**team, "feed": {**feed, **{
        side: [{k: v for k, v in row.items() if k != "mission"} for row in feed[side]]
        for side in ("in", "out")
    }}}


def without_visitors(team):
    """Project the original single-portrait format without mutating the worker's cache."""
    def strip(rows):
        return [{k: v for k, v in row.items() if k not in ("peer_avatar", "peer_agent")}
                for row in rows]

    result = {**team, "slots": strip(team["slots"])}
    if "feed" in team:
        feed = team["feed"]
        result["feed"] = {**feed, "in": strip(feed["in"]), "out": strip(feed["out"])}
    return result


def summary_only(snapshot):
    """Keep titles and visitor portraits off disk and the status API."""
    if "team" not in snapshot:
        return snapshot
    return {**snapshot, "team": without_visitors({k: v for k, v in snapshot["team"].items()
                                                 if k != "feed"})}


def projection(data):
    """Rebuild the USB object from a small allowlist, ignoring any additional fields."""
    team = data["team"]
    pending, items = team["pending"], team["slots"]
    if (type(team.get("v")) is not int or team["v"] != 1 or type(pending) is not int or
            not 0 <= pending <= 9999 or not isinstance(items, list) or len(items) != min(pending, 3)):
        raise ValueError("invalid team frame")
    slots = []
    for item in items:
        if item["kind"] not in KINDS:
            raise ValueError("invalid team kind")
        slot = {"kind": item["kind"], "peer": label(item["peer"]), "avatar": sprite(item["avatar"]),
                **visitor(item, 10)}
        if "agent" in item:
            slot["agent"] = label(item["agent"])
        slots.append(slot)
    result = {"v": 1, "pending": pending, "slots": slots}
    if "feed" in team:
        result["feed"] = questions(team["feed"])
    return result


class Revoked(Exception):
    pass


def fetch(url, token):
    parts = urlsplit(url)
    loopback = parts.hostname in ("127.0.0.1", "localhost", "::1")
    if (not parts.hostname or parts.username is not None or parts.password is not None
            or parts.path not in ("", "/") or parts.fragment or parts.query or "\\" in url
            or re.search(r"\s", url) or not re.fullmatch(r"screen_[a-zA-Z0-9_-]{43}", token)
            or not (parts.scheme == "https" or (parts.scheme == "http" and loopback))):
        raise ValueError("invalid personal connection")
    cls = HTTPSConnection if parts.scheme == "https" else HTTPConnection
    client = cls(parts.hostname, parts.port, timeout=3)
    try:
        # No redirects, no application proxy, no local session data in either direction.
        client.request("GET", "/api/v1/desk",
                       headers={"Authorization": "Bearer " + token, "X-Desk-Feed": "2",
                                "X-Desk-Details": "1", "X-Desk-Portraits": "1"})
        response = client.getresponse()
        if response.status in (401, 403):
            raise Revoked()
        if response.status != 200 or response.getheader("Content-Type", "").split(";")[0] != "application/json":
            raise ValueError("unexpected desk response")
        raw = response.read(MAX_BYTES + 1)
        if len(raw) > MAX_BYTES:
            raise ValueError("oversized desk response")
        return projection(json.loads(raw))
    finally:
        client.close()


class PersonalDesk:
    """Polling and credential reload run on the worker. No disk or network on snapshot()."""
    def __init__(self, path=None, clock=time.monotonic, request=fetch):
        root = Path(os.environ.get("TEAM_HUB_HOME") or Path.home() / ".agent-desk")
        self.path = path or root / "desk-link.json"
        self._lock = threading.Lock()
        self._refresh = threading.Event()
        self._clock = clock
        self._request = request
        self._state, self._team, self._at = "unpaired", None, 0
        self._source = None
        self._next, self._delay = 0, 2

    def _set(self, state, team=None):
        with self._lock:
            self._state, self._team, self._at = state, team, self._clock()

    def snapshot(self):
        with self._lock:
            if self._state == "ready" and self._clock() - self._at > STALE_SECONDS:
                return "offline", None
            return self._state, self._team

    def refresh(self):
        self._refresh.set()

    def poll(self):
        if self._refresh.is_set():
            self._refresh.clear()
            if self._state != "revoked":
                self._next = 0
        try:
            if not self.path.exists():
                self._source = None
                self._set("unpaired")
                return
            with self.path.open("rb") as stream:
                raw = stream.read(4097)
            if raw != self._source:
                self._source = raw
                self._delay, self._next = 2, 0
                self._set("offline")
            if self._clock() < self._next:
                return
            if len(raw) > 4096:
                raise ValueError("invalid configuration size")
            config = json.loads(raw)
            if set(config) != {"url", "token"}:
                raise ValueError("unknown keys")
            team = self._request(config["url"], config["token"])
            # Do not display an in-flight response after unlink or a change of account.
            with self.path.open("rb") as stream:
                if stream.read(4097) != raw:
                    self._set("offline")
                    self._next = 0
                    return
            self._set("ready", team)
            self._delay = 2
            self._next = self._clock() + POLL_SECONDS
        except Revoked:
            self._set("revoked")
            self._next = float("inf")  # wait for a different credential
        except (OSError, HTTPException, ValueError, TypeError, KeyError, AttributeError, RecursionError, OverflowError):
            self._set("offline")
            self._next = self._clock() + self._delay
            self._delay = min(60, self._delay * 2)

    def follow(self, stop):
        while not stop.is_set():
            self.poll()
            stop.wait(1)
        self._set("unpaired")

    def summary(self, store, device):
        state, team = self.snapshot()
        with store.lock:
            active = [s for s in store.slots if s and s["agent"] == "claude" and
                      s["connected"] and not s.get("demo")]
            counts = {"online": len(active), "waiting": sum(s["state"] == "waiting" for s in active)}
        report = device.status() if device else None
        fields = report["status"].split() if report else ()
        feed = "TEAM=1" in fields and "TEAM_FEED=2" in fields
        return {"v": 1, "claude": counts, "usb": {"live": "LIVE=1" in fields, "team": "TEAM=1" in fields,
                                                 "feed": feed, "descriptions": feed and "TEAM_DESC=1" in fields,
                                                 **({"control": True} if feed and "TEAM_OPS=1" in fields else {}),
                                                 "portraits": "TEAM=1" in fields and "TEAM_PEER=1" in fields},
                "team": {"state": state, "pending": team["pending"] if team else 0,
                         "topics": bool(team and "feed" in team)}}
