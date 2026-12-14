"""End-to-end firmware plans through esptool, using an in-memory S3 endpoint."""
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from flasher import engine, packages
from flasher.esplink import EspLink
from flasher.images import (FLASH_SIZE, OFFSET, SECTOR, TABLE, TABLE_SIZE, Blocked, Part, Plan,
                            inspect_image, sha)
from flasher.tests.test_esplink import RAMStub
from flasher.tests.test_images import change_app


class TestWorkflows(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app, cls.full = engine.load_firmware()
        cls.new = change_app(cls.app)
        cls.updated = cls.full[:OFFSET] + cls.new + cls.full[OFFSET+len(cls.new):]
        cls.upgrade = Plan("app", (Part(OFFSET, "update.bin", cls.new),))

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.stub = RAMStub(self.full)
        self.connect = self.enterContext(patch("flasher.esplink.cmds.connect_esp", return_value=self.stub))
        self.events = []

    def execute(self, plan, mode="probe", expected=None, **options):
        job = engine.Job(lambda *event: self.events.append(event), self.root)
        return job.run(EspLink(job), "COM4", mode, expected, plan=plan, **options)

    def apply(self, plan, **options):
        detected = self.execute(plan, **options)
        self.assertFalse(detected.skipped)
        return self.execute(plan, "external", detected.device, **options)

    def test_future_app_no_builtin_dependency_and_unchanged_skip(self):
        with patch("flasher.engine.load_firmware", side_effect=AssertionError):
            self.apply(self.upgrade, baud=460800)
            self.assertEqual(self.stub.memory, self.updated)
            self.assertEqual(self.stub.baud, 460800)
            same = self.execute(self.upgrade)
            self.assertTrue(same.skipped)
            self.assertTrue(self.execute(self.upgrade, "external", same.device).skipped)
        self.assertEqual(self.stub.writes, [(OFFSET, self.upgrade.parts[0].end - OFFSET)])
        self.assertEqual(self.stub.reset_count, 4)
        self.assertEqual(len(list(self.root.glob("*/backup.json"))), 2)

    def test_merged_on_blank_chip(self):
        self.stub.memory[:] = b"\xff" * FLASH_SIZE
        plan = Plan("merged", (Part(0, "full.bin", self.updated),))
        self.apply(plan)
        self.assertEqual(self.stub.memory, self.updated)
        self.assertEqual(self.stub.writes, [(0, FLASH_SIZE)])

    def test_multifile_flash_does_not_change_unselected_data(self):
        self.stub.memory[:] = b"\xff" * FLASH_SIZE
        self.stub.memory[0x9000:0x9004] = b"user"
        parts = (Part(0, "boot.bin", self.full[:inspect_image(self.full).length]),
                 Part(TABLE, "table.bin", self.full[TABLE:TABLE+TABLE_SIZE]),
                 Part(0xE000, "ota.bin", self.full[0xe000:OFFSET]),
                 *self.upgrade.parts)
        plan = Plan("custom", parts)
        expected = self.stub.memory.copy()
        writes = []
        for part in parts:
            if expected[part.address:part.address + len(part.data)] != part.data:
                writes.append((part.address, part.end - part.address))
            expected[part.address:part.address + len(part.data)] = part.data
        self.apply(plan)
        self.assertEqual(self.stub.memory, expected)
        self.assertEqual(self.stub.writes, writes)
        progress = {}
        for kind, event in self.events:
            if kind == "phase":
                phase = event[0]
            if kind == "progress":
                progress.setdefault(phase, []).append(event)
        for phase in ("backup", "write", "verify"):
            self.assertEqual(progress[phase], sorted(set(progress[phase])))
            self.assertEqual(progress[phase][-1], 100)

    def test_short_data_write_preserves_last_sector(self):
        self.stub.memory[0x310000:0x311000] = b"Z" * SECTOR
        expected = self.stub.memory.copy()
        expected[0x310000:0x310003] = b"new"
        self.apply(Plan("custom", (Part(0x310000, "three.bin", b"new"),)))
        self.assertEqual(self.stub.memory, expected)
        self.assertEqual(self.stub.writes, [(0x310000, SECTOR)])

    def test_plan_change_stops_before_reconnect(self):
        detected = self.execute(self.upgrade)
        for plan in (None, Plan("custom", self.upgrade.parts), Plan("app", (Part(OFFSET, "old.bin", self.app),))):
            with self.assertRaises(Blocked):
                self.execute(plan, "external", detected.device)
        with self.assertRaises(Blocked):
            self.execute(self.upgrade, baud=100000)
        self.connect.assert_called_once()
        self.assertFalse(self.stub.writes)

    def test_device_or_table_change_stops_before_backup(self):
        detected = self.execute(self.upgrade)
        with patch.object(self.stub, "read_mac", return_value=bytes([1, 2, 3, 4, 5, 6])):
            with self.assertRaises(Blocked):
                self.execute(self.upgrade, "external", detected.device)
        self.stub.memory[TABLE+21] ^= 1
        with self.assertRaises(Blocked):
            self.execute(self.upgrade, "external", detected.device)
        self.assertEqual(list(self.root.iterdir()), [])
        self.assertFalse(self.stub.writes)

    def test_only_backup_then_restore_and_preserve_second_backup(self):
        self.stub.memory.extend(b"x" * FLASH_SIZE)
        first = bytes(self.stub.memory)
        detected = self.execute(None)
        self.execute(None, "backup", detected.device)
        self.assertFalse(self.stub.writes)
        file = next(self.root.glob("*/backup.json"))
        restore, = packages.load(file)
        self.assertEqual(restore.parts[0].digest, sha(first))
        self.stub.memory[FLASH_SIZE + 4] ^= 1
        second = bytes(self.stub.memory)
        self.apply(restore)
        self.assertEqual(self.stub.memory, first)
        self.assertEqual(self.stub.writes, [(0, 2 * FLASH_SIZE)])
        saved = [f for f in self.root.glob("*/backup.json") if f != file]
        self.assertEqual(len(saved), 1)
        self.assertEqual(packages.load(saved[0])[0].parts[0].digest, sha(second))

    def test_old_four_mb_backup_on_larger_device_is_range_limited(self):
        self.stub.memory.extend(b"y" * FLASH_SIZE)
        plan = Plan("restore", (Part(0, "flash-0x0.bin", self.updated),), "02:01:02:03:04:05", FLASH_SIZE*2)
        self.apply(plan)
        self.assertEqual(self.stub.writes, [(0, FLASH_SIZE)])
        self.assertEqual(self.stub.memory, self.updated + b"y" * FLASH_SIZE)

    def test_probe_supported_capacities_and_speeds(self):
        for size, baud in zip((4, 8, 16, 32), (115200, 230400, 460800, 921600)):
            with self.subTest(size=size):
                capacity = size * 1024 * 1024
                self.stub.memory.extend(b"\xff" * (capacity - len(self.stub.memory)))
                detected = self.execute(self.upgrade, baud=baud)
                self.assertEqual(detected.device.capacity, capacity)
                self.assertEqual(self.stub.baud, baud)
                self.assertFalse(self.stub.writes)
