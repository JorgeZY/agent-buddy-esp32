"""Private, loopback-only Desk projection, privacy, retry and USB negotiation."""
from http.client import HTTPConnection
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import tempfile
import threading
import unittest
from unittest.mock import Mock, patch

from desk_bridge import DeskDevice, DeskServer, DeskStore, usb_json
from desk_hook import sanitize_event
from desk_personal import PersonalDesk, Revoked, fetch, projection

TOKEN = "screen_" + "t" * 43
PAYLOAD = {"team": {"v": 1, "pending": 1, "owner": {"agent": "private-owner"},
                    "slots": [{"kind": "reply", "peer": "甲", "agent": "订单",
                               "avatar": "fox", "answer": "private-answer"}]}}


class Endpoint(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        self.server.calls.append((self.path, self.headers.get("Authorization")))
        self.server.portraits = self.headers.get("X-Desk-Portraits")
        self.send_response(self.server.code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Location", "/danger")
        self.end_headers()
        self.wfile.write(json.dumps(PAYLOAD).encode())


class PersonalTests(unittest.TestCase):
    def test_worker_endpoint_rejects_redirect_and_wrong_credentials(self):
        with ThreadingHTTPServer(("127.0.0.1", 0), Endpoint) as hub:
            hub.calls, hub.code = [], 200
            thread = threading.Thread(target=hub.serve_forever, daemon=True)
            thread.start()
            try:
                origin = f"http://127.0.0.1:{hub.server_port}"
                for url, token in ((origin + "/other", TOKEN), ("http://10.0.0.1", TOKEN),
                                   (origin, "plug_" + "a" * 43), (origin + "?a=1", TOKEN)):
                    with self.assertRaises(ValueError):
                        fetch(url, token)
                self.assertFalse(hub.calls)
                self.assertEqual(fetch(origin, TOKEN)["pending"], 1)
                self.assertEqual(hub.portraits, "1")
                hub.code = 302
                with self.assertRaises(ValueError):
                    fetch(origin, TOKEN)
                hub.code = 401
                with self.assertRaises(Revoked):
                    fetch(origin, TOKEN)
                self.assertEqual(hub.calls, [("/api/v1/desk", "Bearer " + TOKEN)] * 3)
            finally:
                hub.shutdown()
                thread.join(timeout=2)

    def test_offline_stale_revocation_and_unpair(self):
        with tempfile.TemporaryDirectory() as folder:
            link = Path(folder) / "desk-link.json"
            clock = Mock(return_value=100)
            frame = projection(PAYLOAD)
            request = Mock(side_effect=[frame, OSError(), frame, Revoked(), frame])
            client = PersonalDesk(link, clock, request)
            client.poll()
            self.assertEqual(client.snapshot(), ("unpaired", None))
            request.assert_not_called()
            link.write_text(json.dumps({"url": "http://127.0.0.1", "token": TOKEN}))
            client.poll()
            self.assertEqual(client.snapshot(), ("ready", frame))
            clock.return_value = 130
            self.assertEqual(client.snapshot(), ("offline", None))
            client.poll()
            self.assertEqual(client.snapshot(), ("offline", None))
            clock.return_value = 132
            client.poll()
            self.assertEqual(client.snapshot(), ("ready", frame))
            clock.return_value = 145
            client.poll()
            self.assertEqual(client.snapshot(), ("revoked", None))
            clock.return_value = 99999
            client.poll()
            self.assertEqual(request.call_count, 4)
            link.write_text(json.dumps({"url": "http://127.0.0.1", "token": TOKEN[:-1]+"u"}))
            client.poll()
            self.assertEqual(client.snapshot(), ("ready", frame))
            link.unlink()
            client.poll()
            self.assertEqual(client.snapshot(), ("unpaired", None))

    def test_personal_endpoint_never_returns_session_or_mail_content(self):
        store = DeskStore()
        for provider in ("claude", "codex"):
            store.handle(sanitize_event({"hook_event_name": "SessionStart",
                                         "session_id": "private-session", "cwd": "/private"}, provider))
        store.personal._set("ready", projection(PAYLOAD))
        with DeskServer(("127.0.0.1", 0), store) as bridge:
            thread = threading.Thread(target=bridge.serve_forever, daemon=True)
            thread.start()
            try:
                def read(**headers):
                    c = HTTPConnection("127.0.0.1", bridge.server_port, timeout=2)
                    try:
                        c.request("GET", "/api/v1/personal", headers=headers)
                        response = c.getresponse()
                        return response.status, response.read()
                    finally:
                        c.close()
                self.assertEqual(read(Origin="http://untrusted.test")[0], 403)
                self.assertEqual(read(Host="untrusted.test")[0], 403)
                code, data = read()
                self.assertEqual(code, 200)
                self.assertEqual(json.loads(data), {"v": 1, "claude": {"online": 1, "waiting": 0},
                    "usb": {"live": False, "team": False, "feed": False, "descriptions": False,
                            "portraits": False},
                    "team": {"state": "ready", "pending": 1, "topics": False}})
            finally:
                bridge.shutdown()
                thread.join(timeout=2)

    def test_strict_filter_and_usb_capability(self):
        store = DeskStore()
        self.assertNotIn("team", store.snapshot())
        for kind, peer in [("accept", "oops\n"), ("publish", "a"), ("reply", "x"*11)]:
            item = {"kind": kind, "avatar": "panda", "peer": peer}
            with self.assertRaises(ValueError):
                projection({"team": {"pending": 1, "v": 1, "slots": [item]}})
        for avatar in ("raccoon", "fox", "chick", "panda", "mint", "snow", "3f"*128):
            slot = {"kind": "review", "avatar": avatar, "peer": "甲"}
            self.assertEqual(len(projection({"team": {"v": 1, "pending": 1,
                "slots": [slot]}})["slots"][0]["avatar"]), 256)
        store.personal._set("ready", projection(PAYLOAD))
        data = store.snapshot()
        self.assertNotIn("private", str(data))
        for capability in (b"TEAM=1", b"TEAM=0", b"", b"TEAM=12"):
            desk = DeskDevice("mock")
            desk.link = Mock(is_open=True)
            desk.link.read_all.return_value = b"DESK/1 PSRAM=1 LIVE=1 " + capability + b"\n"
            desk.link.write.side_effect = len
            with patch("desk_bridge.time.sleep"):
                desk.publish(data)
            encoded = b"".join(call.args[0] for call in desk.link.write.call_args_list)
            msg = json.loads(encoded.splitlines()[0])
            self.assertEqual("team" in msg, capability == b"TEAM=1")
            self.assertNotIn("interactions", msg)
        self.assertIn("team", data)


    def test_visitor_is_optional_and_distinct_from_the_target(self):
        def slot(**extra):
            item = {**PAYLOAD["team"]["slots"][0], **extra}
            return projection({"team": {**PAYLOAD["team"], "slots": [item]}})["slots"][0]
        visitor = slot(peer_avatar="56"*128, peer_agent="松果", peer_id="private-id")
        self.assertEqual(visitor["peer_avatar"], "56"*128)
        self.assertEqual(visitor["peer_agent"], "松果")
        self.assertEqual(visitor["avatar"], slot()["avatar"])
        self.assertNotIn("peer_id", visitor)
        for invalid in (None, "f"*257, "0"*256, "a"*255, "https://example.org/", [], "z"*256):
            self.assertEqual(slot(peer_avatar=invalid, peer_agent="松果"), slot())
        for name in ("", "x"*11, "\u202e", "bad\n", 1):
            self.assertEqual(slot(peer_avatar="snow", peer_agent=name), slot())
        self.assertEqual(slot(peer_agent="松果"), slot())

    def test_title_feed_budget_and_firmware_negotiation(self):
        row = {"key": "a"*16, "stage": "working", "agent": "订单小獭",
               "topic": "private-title", "peer": "小李", "body": "private-body", "avatar": "chick",
               "mission": "public-description", "peer_avatar": "f3"*128, "peer_agent": "guest-agent"}
        feed = {"stream": "1"*16, "notice": row["key"], "in": [row], "out": []}
        def project(**override):
            slot = {**PAYLOAD["team"]["slots"][0], "peer_avatar": "ab"*128, "peer_agent": "courier"}
            return projection({"team": {**PAYLOAD["team"], "slots": [slot], "feed": {**feed, **override}}})
        for value in ({"notice": None}, {"stream": "x"*16}, {"out": [row]},
                      {"out": [row]*7}, {"out": None}):
            with self.assertRaises(ValueError):
                project(**value)
        for change in ({"peer": "\n"}, {"agent": "无"*21}, {"topic": "x"*61},
                       {"mission": "无"*241}, {"mission": "bad\nrow"}, {"mission": 1},
                       {"topic": "\u202e"}, {"stage": "unknown"}, {"key": "A"*16}):
            with self.assertRaises(ValueError):
                project(**{"in": [{**row, **change}]})
        store = DeskStore()
        store.personal._set("ready", project())
        with tempfile.TemporaryDirectory() as temp:
            cache = Path(temp)/"live.json"
            data = store.write_live_snapshot(cache)
            self.assertNotIn("feed", json.loads(cache.read_bytes())["team"])
            self.assertNotIn(b"peer_avatar", cache.read_bytes())
            self.assertNotIn(b"courier", cache.read_bytes())
            self.assertIn("private-title", str(data))
            self.assertIn("public-description", str(data))
            self.assertNotIn("public-description", cache.read_text(encoding="utf-8"))
            self.assertNotIn("private-body", str(data))
        # The original title and description fit even when a second portrait would not.
        with patch("desk_bridge.USB_LINE_BYTES", len(usb_json(data)) - 200):
            tight = str(store.snapshot())
            self.assertNotIn("peer_avatar", tight)
            self.assertIn("public-description", tight)
        for capability, allowed in ((b"TEAM=1 TEAM_FEED=2 TEAM_DESC=1 TEAM_PEER=1", True),
                                    (b"TEAM=1 TEAM_FEED=2 TEAM_PEER=1", True),
                                    (b"TEAM=1 TEAM_PEER=1", False), (b"TEAM_PEER=1", False),
                                    (b"TEAM=1 TEAM_FEED=2 TEAM_DESC=1 TEAM_PEER=10", True),
                                    (b"TEAM=1 TEAM_FEED=2 TEAM_DESC=1", True),
                                    (b"TEAM=1 TEAM_FEED=2 TEAM_DESC=10", True),
                                    (b"TEAM=1 TEAM_FEED=2", True), (b"TEAM=1", False),
                                    (b"TEAM=1 TEAM_FEED=20", False), (b"TEAM_FEED=2", False),
                                    (b"TEAM_DESC=1", False)):
            desk = DeskDevice("mock")
            desk.link = Mock(is_open=True)
            desk.link.read_all.return_value = b"DESK/1 PSRAM=1 LIVE=1 " + capability + b"\n"
            desk.link.write.side_effect = len
            with patch("desk_bridge.time.sleep"):
                desk.publish(data)
            frame = b"".join(call.args[0] for call in desk.link.write.call_args_list)
            self.assertEqual(b"private-title" in frame, allowed)
            supports_descriptions = allowed and b"TEAM_DESC=1" in capability.split()
            self.assertEqual(b"public-description" in frame, supports_descriptions)
            summary = store.personal.summary(store, desk)
            portraits = b"TEAM=1" in capability.split() and b"TEAM_PEER=1" in capability.split()
            self.assertEqual(summary["usb"]["portraits"], portraits)
            self.assertEqual(b"ab"*128 in frame, portraits)
            self.assertEqual(b"courier" in frame, portraits)
            self.assertEqual(b"f3"*128 in frame, portraits and allowed)
            self.assertEqual(b"guest-agent" in frame, portraits and allowed)
            self.assertNotIn("courier", str(summary))
            self.assertEqual(summary["usb"]["feed"], allowed)
            self.assertEqual(summary["usb"]["descriptions"], supports_descriptions)
            self.assertNotIn("public-description", str(summary))
            self.assertNotIn(b"private-body", frame)
        self.assertIn("feed", data["team"])
        self.assertEqual(data["team"]["feed"]["in"][0]["peer_agent"], "guest-agent")
