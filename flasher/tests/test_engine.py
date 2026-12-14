"""Deterministic jobs with no serial I/O, user settings or real backups."""
import hashlib
import json
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from flasher import engine as e, packages
from flasher.images import OFFSET, Part, Plan
from flasher.tests.fixtures import sample_images


class MemoryPort:
    def __init__(self, contents):
        self.flash = bytearray(contents)
        self.actions = []
        self.mac = "02:22:33:44:55:66"
        self.capacity = e.FLASH_SIZE
        self.corrupt = False
        self.partial = False
        self.bad_digest = False
        self.broken_write = False
        self.broken_reset = False

    def connect(self, port, manual):
        self.actions.append(("connect", port, manual))
        return self.mac, self.capacity

    def read(self, address, size):
        self.actions.append(("read", address, size))
        if self.partial and size == e.FLASH_SIZE:
            size -= 1
        return bytes(self.flash[address:address+size])

    def digest(self, address, size):
        self.actions.append(("digest", address, size))
        return "broken" if self.bad_digest else hashlib.md5(self.flash[address:address+size]).hexdigest()

    def write(self, address, data):
        self.actions.append(("write", address, len(data)))
        if self.broken_write:
            raise OSError("USB disconnected")
        self.flash[address:address+len(data)] = data

    def verify(self, address, data):
        self.actions.append(("verify", address, len(data)))
        if self.corrupt:
            self.flash[address] ^= 0xff

    def close(self, reset):
        self.actions.append(("close", reset))
        if self.broken_reset:
            raise OSError("USB reset error")


class TestEngine(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app, cls.full = sample_images()
        cls.plan = Plan("app", (Part(OFFSET, "app.bin", cls.app),))
        cls.layout = e.sha(cls.full[e.TABLE:e.TABLE + e.TABLE_SIZE])
        cls.old = bytearray(cls.full)
        cls.old[OFFSET+300] ^= 1
        cls.old[0x9000:0x9010] = b"previous-setting"

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name) / "测试 桌面" / "备份"
        self.events = []
        self.port = MemoryPort(self.old)
        self.expected = e.Device("COM4", self.port.mac, self.port.capacity, self.layout, self.plan.token)
        self.job = self.new()

    def new(self):
        return e.Job(lambda *event: self.events.append(event), self.root)

    def writes(self):
        return [a for a in self.port.actions if a[0] == "write"]

    def run_upgrade(self):
        return self.job.run(self.port, "COM4", "external", self.expected, plan=self.plan)

    def test_probe_is_read_only(self):
        result = self.job.run(self.port, "COM4", "probe", manual=True, plan=self.plan)
        self.assertEqual(result.device, self.expected)
        self.assertEqual(self.port.actions, [("connect", "COM4", True),
                                           ("read", e.TABLE, e.TABLE_SIZE),
                                           ("digest", OFFSET, len(self.app)), ("close", True)])
        self.assertFalse(result.skipped)
        self.assertFalse(self.root.exists())

    def test_probe_without_plan_only_reads_identity_and_partition_table(self):
        detected = self.job.run(self.port, "COM4", "probe")
        self.assertEqual(detected.device.plan_token, "")
        self.assertFalse(detected.skipped)
        self.assertEqual(self.port.actions, [("connect", "COM4", False),
                                             ("read", e.TABLE, e.TABLE_SIZE), ("close", True)])
        with self.assertRaisesRegex(e.Blocked, "方案已变化"):
            self.new().run(self.port, "COM4", "external", detected.device, plan=self.plan)
        self.assertFalse(self.root.exists())

    def test_upgrade_preserves_settings_and_verifies(self):
        result = self.run_upgrade()
        self.assertFalse(result.skipped)
        self.assertTrue(self.job.verified)
        self.assertEqual(self.writes(), [("write", OFFSET, len(self.app))])
        self.assertEqual(self.port.flash[:OFFSET], self.old[:OFFSET])
        self.assertEqual(self.port.flash[OFFSET:], self.full[OFFSET:])
        self.assertEqual(self.port.actions[-3:], [("verify", OFFSET, len(self.app)),
                                                  ("read", OFFSET, len(self.app)), ("close", True)])
        self.assertEqual((self.job.backup / "flash-0x0.bin").read_bytes(), self.old)
        meta = json.loads((self.job.backup / "backup.json").read_text())
        self.assertEqual(meta["sha256"], e.sha(self.old))
        self.assertEqual(meta["mac"], self.expected.mac)
        self.assertEqual([data[0] for key, data in self.events if key == "phase"],
                         ["connect", "inspect", "backup", "write", "verify"])

    def test_idempotent_and_distinct_backups(self):
        self.run_upgrade()
        second = self.new()
        result = second.run(self.port, "COM4", "external", self.expected, plan=self.plan)
        self.assertTrue(result.skipped)
        self.assertNotEqual(self.job.backup, second.backup)
        self.assertTrue(second.verified)
        self.assertEqual(len(self.writes()), 1)

    def test_wrong_partition_allows_probe_never_automatic_install(self):
        self.port.flash[e.TABLE] ^= 1
        dev = self.new().run(self.port, "COM4", "probe").device
        self.assertNotEqual(dev.layout, self.layout)
        with self.assertRaisesRegex(e.Blocked, "分区表"):
            self.job.run(self.port, "COM4", "probe", plan=self.plan)
        self.assertFalse(self.writes())
        self.assertFalse(self.root.exists())

    def test_explicit_install_blank_board(self):
        self.port.flash[:] = b"\xff" * e.FLASH_SIZE
        plan = Plan("merged", (Part(0, "full.bin", self.full),))
        dev = self.new().run(self.port, "COM4", "probe", plan=plan).device
        self.job.run(self.port, "COM4", "external", dev, plan=plan)
        self.assertEqual(self.writes(), [("write", 0, e.FLASH_SIZE)])
        self.assertEqual(self.port.flash, self.full)
        self.assertEqual((self.job.backup / "flash-0x0.bin").read_bytes(), b"\xff" * e.FLASH_SIZE)

    def test_bad_ports_modes_and_absent_probe(self):
        for port, mode, target in [("COM4", "external", None), ("COM4", "backup", None),
                                    ("COM5", "external", self.expected), ("COM0", "probe", None),
                                    ("COM4", "force", self.expected), ("socket://host:1", "probe", None)]:
            with self.subTest(port=port, mode=mode):
                with self.assertRaises(e.Blocked):
                    self.job.run(self.port, port, mode, target, plan=self.plan)
        self.assertFalse(self.port.actions)

    def test_wrong_device_at_same_port(self):
        self.port.mac = "00:11:22:33:44:55"
        with self.assertRaisesRegex(e.Blocked, "变化"):
            self.run_upgrade()
        self.assertFalse(self.writes())
        self.assertFalse(self.root.exists())

    def test_unsupported_capacity(self):
        for size in (2, 6, 64):
            self.port.capacity = size * 1024 * 1024
            with self.subTest(size=size), self.assertRaisesRegex(e.Blocked, "容量"):
                self.job.run(self.port, "COM4", "probe")
        self.assertFalse(self.writes())

    def test_bad_firmware_prevents_port_open(self):
        self.root.mkdir(parents=True)
        path = self.root / "damaged.bin"
        path.write_bytes(self.app[:-1] + bytes([self.app[-1] ^ 1]))
        with self.assertRaisesRegex(e.Blocked, "SHA-256"):
            packages.load(path)
        self.assertFalse(self.port.actions)

    def test_writing_without_import_and_legacy_modes_are_rejected(self):
        for mode, plan in (("external", None), ("upgrade", None), ("install", None),
                           ("upgrade", self.plan), ("install", self.plan)):
            with self.subTest(mode=mode, plan=bool(plan)), self.assertRaisesRegex(e.Blocked, "导入"):
                self.job.run(self.port, "COM4", mode, self.expected, plan=plan)
        self.assertFalse(self.port.actions)
        self.assertFalse(self.root.exists())

    def test_local_backup_failure(self):
        with patch("flasher.engine.os.fsync", side_effect=OSError("Disk full")):
            with self.assertRaises(OSError):
                self.run_upgrade()
        self.assertFalse(self.writes())
        self.assertIsNone(self.job.backup)
        self.assertEqual(self.port.actions[-1], ("close", True))

    def test_invalid_backup_readback(self):
        original = Path.read_bytes
        with patch.object(Path, "read_bytes",
                          lambda p: b"x" if p.name == "flash-0x0.bin" else original(p)):
            with self.assertRaisesRegex(e.Blocked, "备份文件回读"):
                self.run_upgrade()
        self.assertFalse(self.writes())

    def test_partial_backup(self):
        self.port.partial = True
        with self.assertRaisesRegex(e.Blocked, "长度"):
            self.run_upgrade()
        self.assertFalse(self.writes())

    def test_bad_device_digest(self):
        self.port.bad_digest = True
        with self.assertRaisesRegex(e.Blocked, "摘要"):
            self.run_upgrade()
        self.assertFalse(self.writes())

    def test_write_disconnect_preserves_original_backup_no_boot(self):
        self.port.broken_write = True
        with self.assertRaises(OSError):
            self.run_upgrade()
        self.assertEqual((self.job.backup / "flash-0x0.bin").read_bytes(), self.old)
        self.assertEqual(self.port.actions[-1], ("close", False))
        self.assertIn("写入中断", e.describe_failure(self.job, OSError()))

    def test_corrupt_read_after_verify_prevents_success(self):
        self.port.corrupt = True
        with self.assertRaisesRegex(e.Blocked, "回读"):
            self.run_upgrade()
        self.assertFalse(self.job.verified)
        self.assertEqual(self.port.actions[-1], ("close", False))

    def test_reset_failure_is_distinct_from_verify_failure(self):
        self.port.broken_reset = True
        result = self.run_upgrade()
        self.assertTrue(self.job.verified)
        self.assertFalse(result.reset_ok)
        self.assertTrue(any("手动按 RST" in v for k, v in self.events if k == "log"))

    def test_access_denied(self):
        self.assertIn("拒绝", e.describe_failure(self.job, PermissionError("Access is denied")))
        self.assertIn("串口", e.describe_failure(self.job, OSError("could not open port COM4")))

    def test_progress_throttling(self):
        self.job.stage = "backup"
        for i in range(10001):
            self.job.progress(i, 10000)
        self.assertEqual([v for k,v in self.events if k == "progress"], list(range(101)))
