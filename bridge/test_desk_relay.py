"""The wire can only select an active, current offer from an enrolled listener."""
from http.client import HTTPConnection
import json
import secrets
import threading
import time
import unittest
from unittest.mock import Mock, patch

from desk_bridge import DeskDevice, DeskServer, DeskStore, usb_json
from desk_interaction import interaction_mac
from desk_relay import DeskRelay, RELAY_PATH


OWNER, TICKET, SEND = "1" * 32, "2" * 32, "3" * 32
KEY, STREAM = "4" * 16, "5" * 16
START = {"key": KEY, "ticket": TICKET, "action": "start", "stage": "open", "stamp": "a" * 32}
REVIEW = {**START, "action": "review", "stage": "working"}
VIEW = {"ticket": TICKET, "send": SEND, "answer": "仅本机可见\n下一行", "source": "记录"}


def feed(stage="open"):
    incoming = {"key": KEY, "stage": stage, "topic": "Question"}
    return {"v": 1, "pending": 1, "slots": [],
            "feed": {"stream": STREAM, "notice": KEY, "in": [incoming], "out": []}}


def line(handle, action):
    return f"team {handle} {action}".encode("ascii")


class DeskRelayTests(unittest.TestCase):
    def setUp(self):
        self.clock = Mock(return_value=100)
        self.relay = DeskRelay(self.clock)
        self.team = feed()
        self.refresh = Mock()
        self.relay.project(self.team, [])
        self.epoch = self.exchange([])["epoch"]

    def exchange(self, rows, **changes):
        data = {"stream": STREAM, "epoch": getattr(self, "epoch", ""), "owner": OWNER,
                "at": int(time.time()), "offers": rows, **changes}
        return self.relay.exchange(secrets.token_hex(16), data, self.refresh)

    def project(self, *lines):
        return self.relay.project(self.team, lines)["feed"]

    def action(self, *lines):
        return self.project(*lines)["in"][0].get("op", {}).get("action")

    def test_one_shot_no_verb_or_owner_confusion(self):
        self.assertNotIn("event", self.exchange([START]))
        self.assertEqual(self.action(), "start")
        self.assertNotIn("op", self.team["feed"]["in"][0])
        for invalid in (b"interaction " + TICKET.encode() + b" allow", line(SEND, "start"),
                        line(TICKET, "review"), line(TICKET, "send"), line(TICKET, "close"),
                        line(TICKET, "start "), line(TICKET, "accept"), b"team ? start"):
            self.assertEqual(self.action(invalid), "start")
            self.assertNotIn("event", self.exchange([START]))
        self.assertEqual(self.action(line(TICKET, "start"), line(TICKET, "start")), "starting")
        self.assertNotIn("event", self.exchange([], owner=SEND))
        self.assertEqual(self.exchange([START])["event"], {"action": "start", "ticket": TICKET})
        self.assertNotIn("event", self.exchange([START]))
        self.exchange([], receipt={"ticket": TICKET, "result": "started"})
        self.refresh.assert_called_once_with()
        self.assertEqual(self.action(line(TICKET, "start")), "started")
        self.assertNotIn("event", self.exchange([]))

    def test_disconnect_collision_timeout_and_wrong_generation(self):
        self.exchange([START])
        self.exchange([START], owner=SEND)
        self.assertIsNone(self.action(line(TICKET, "start")))
        self.assertNotIn("event", self.exchange([START]))
        self.assertNotIn("event", self.exchange([START], owner=SEND))
        self.exchange([], owner=SEND)
        self.assertEqual(self.action(), "start")
        self.action(line(TICKET, "start"))
        self.relay.disconnect()
        self.assertIsNone(self.action())
        state = self.exchange([START])
        self.assertNotEqual(self.epoch, state["epoch"])
        self.assertNotIn("event", state)
        self.assertIsNone(self.action())
        self.epoch = state["epoch"]
        self.exchange([START])
        self.assertEqual(self.action(), "start")
        self.clock.return_value += 2
        self.project()
        self.clock.return_value += 2
        self.project()
        self.clock.return_value += 2
        self.assertIsNone(self.action(line(TICKET, "start")))
        self.assertNotIn("event", self.exchange([START]))
        self.team = feed("working")
        self.assertIsNone(self.action(line(TICKET, "start")))

    def test_view_only_on_request_send_only_after_review(self):
        self.team = feed("working")
        self.project()
        self.exchange([REVIEW], review=VIEW)
        self.assertNotIn("review", self.project())
        self.assertEqual(self.action(line(TICKET, "review")), "loading")
        self.assertEqual(self.exchange([REVIEW])["event"]["action"], "review")
        self.assertNotIn("review", self.exchange([REVIEW], owner=SEND, review=VIEW))
        self.exchange([], owner=SEND)
        with self.assertRaises(ValueError):
            self.exchange([REVIEW], review={**VIEW, "answer": "x" * 4001})
        with self.assertRaises(ValueError):
            self.exchange([REVIEW], review={**VIEW, "source": "\u202e"})
        self.assertEqual(self.exchange([REVIEW], review=VIEW)["review"], SEND)
        self.assertEqual(self.project()["review"], VIEW)
        self.assertNotIn("review", self.team["feed"])
        self.project(line(TICKET, "send"))
        self.assertNotIn("event", self.exchange([REVIEW]))
        self.project(line(SEND, "close"))
        self.assertNotIn("review", self.project())
        self.project(line(SEND, "send"))
        self.assertNotIn("event", self.exchange([REVIEW]))

    def test_unplug_and_draft_change_clear_review(self):
        self.team = feed("working")
        self.project()
        for mode in ("replace", "unplug", "expired"):
            self.epoch = self.exchange([])["epoch"]
            self.exchange([REVIEW])
            self.project(line(TICKET, "review"))
            self.assertIn("event", self.exchange([REVIEW]))
            self.exchange([REVIEW], review=VIEW)
            self.assertIn("review", self.project())
            if mode == "replace":
                self.exchange([{**REVIEW, "ticket": "e" * 32}])
            elif mode == "unplug":
                self.relay.disconnect()
            else:
                self.clock.return_value += 20
            self.assertNotIn("review", self.project(line(SEND, "send")))
            self.assertNotIn("event", self.exchange([REVIEW]))

    def test_stale_send_tap_clears_on_replacement_before_delivery(self):
        self.team = feed("working")
        self.project()
        self.exchange([REVIEW])
        self.project(line(TICKET, "review"))
        self.assertIn("event", self.exchange([REVIEW]))
        self.exchange([REVIEW], review=VIEW)
        self.assertEqual(self.action(line(SEND, "send")), "sending")
        updated = {**REVIEW, "ticket": "e" * 32}
        self.assertNotIn("event", self.exchange([updated]))
        self.assertEqual(self.action(), "failed")
        for _ in range(2):
            self.clock.return_value += 2
            self.project()
        self.assertEqual(self.action(line(SEND, "send")), "review")
        self.assertNotIn("event", self.exchange([updated]))
        self.assertNotIn("event", self.exchange([REVIEW]))

    def test_busy_session_keeps_only_a_short_lived_exact_revision(self):
        self.exchange([START], busy=True)
        self.assertEqual(self.action(), "queue")
        self.assertEqual(self.action(line(TICKET, "start")), "queued")
        self.assertNotIn("event", self.exchange([START], busy=True))
        for _ in range(6):
            self.clock.return_value += 2
            self.assertEqual(self.action(), "queued")
            self.assertNotIn("event", self.exchange([START], busy=True))
        changed = {**START, "ticket": SEND, "stamp": "b" * 32}
        self.assertNotIn("event", self.exchange([changed]))
        self.assertNotIn("event", self.exchange([START], owner=SEND))
        self.exchange([], owner=SEND)
        fresh = {**START, "ticket": SEND}
        self.assertNotIn("event", self.exchange([fresh]))
        self.assertEqual(self.action(), "failed")
        for _ in range(2):
            self.clock.return_value += 2
            self.project()
        self.exchange([START], busy=True)
        self.assertEqual(self.action(line(TICKET, "start")), "queued")
        self.assertEqual(self.exchange([fresh])["event"], {"action": "start", "ticket": SEND})
        self.assertNotIn("event", self.exchange([fresh]))
        self.relay.disconnect()
        self.project()
        self.epoch = self.exchange([])["epoch"]
        self.exchange([START], busy=True)
        self.assertEqual(self.action(line(TICKET, "start")), "queued")
        for _ in range(61):
            self.clock.return_value += 2
            self.project()
            self.assertNotIn("event", self.exchange([START], busy=True))
        self.assertNotIn("event", self.exchange([fresh]))
        self.assertEqual(self.action(), "failed")

    def test_auth_is_scoped_signed_and_not_replayable(self):
        store = DeskStore()
        device = Mock(relay=self.relay)
        with DeskServer(("127.0.0.1", 0), store, device) as server:
            key = server.interaction_key = secrets.token_bytes(32)
            thread = threading.Thread(target=server.serve_forever, daemon=True)
            thread.start()
            try:
                def post(scope="team-request", stale=False, origin=False, nonce=None):
                    c = HTTPConnection("127.0.0.1", server.server_port, timeout=3)
                    n = nonce or secrets.token_hex(16)
                    raw = usb_json({"at": 1 if stale else int(time.time()), "stream": STREAM,
                                    "owner": OWNER, "epoch": self.epoch, "offers": [START]})
                    headers = {"X-Agent-Desk-Nonce": n, "X-Agent-Desk-MAC": interaction_mac(key, scope, n, raw)}
                    if origin:
                        headers["Origin"] = "https://example.org"
                    try:
                        c.request("POST", RELAY_PATH, raw, headers)
                        response = c.getresponse()
                        data = response.read()
                        if response.status == 200:
                            self.assertEqual(response.getheader("X-Agent-Desk-MAC"),
                                             interaction_mac(key, "team-result", n, data))
                            self.assertEqual(json.loads(data)["stream"], STREAM)
                            self.assertNotIn(b"Question", data)
                        return response.status
                    finally:
                        c.close()
                self.assertEqual(post("request"), 403)
                self.assertEqual(post("team-result"), 403)
                self.assertEqual(post(origin=True), 403)
                self.assertEqual(post(stale=True), 400)
                self.assertEqual(post(nonce=SEND), 200)
                self.assertEqual(post(nonce=SEND), 400)
            finally:
                server.shutdown()
                thread.join(timeout=3)

    def test_usb_capability_and_approval_priority(self):
        with patch("time.sleep"):
            device = DeskDevice("mock")
            device.link = Mock(is_open=True)
            device.link.write.side_effect = len
            device.relay = self.relay
            snapshot = {"team": self.team, "sessions": [], "generated_at_ms": 10}
            def wire(flags="TEAM_OPS=1"):
                device.link.write.reset_mock()
                device.link.read_all.return_value = (
                    b"DESK/1 PSRAM=1 LIVE=1 TEAM=1 TEAM_FEED=2 INTERACTION=1 TEAM_PEER=1 " +
                    flags.encode() + b"\n" + line(TICKET, "start") + b"\n")
                device.publish(snapshot)
                return json.loads(b"".join(c.args[0] for c in device.link.write.call_args_list).splitlines()[0])
            self.exchange([START])
            self.assertNotIn("op", wire("")["team"]["feed"]["in"][0])
            wire()
            self.epoch = self.exchange([])["epoch"]
            self.exchange([START])
            self.assertEqual(wire()["team"]["feed"]["in"][0]["op"]["action"], "starting")
            device.interactions = Mock()
            device.interactions.display_entries.return_value = [{"id": SEND}]
            wire_data = wire()
            self.assertNotIn("team", wire_data)
            self.assertNotIn("event", self.exchange([START]))
            self.assertTrue(wire_data["interactions"])
            self.assertEqual(snapshot["team"], feed())


if __name__ == "__main__":
    unittest.main()
