"""Exercise real esptool commands, replacing only the board / connection in memory."""
import hashlib
import tempfile
import unittest
import zlib
from pathlib import Path
from unittest.mock import Mock, patch

from esp_pylib.logger import EspLog
from esptool.targets.esp32s3 import ESP32S3ROM
from serial import SerialException

from flasher import engine as e
from flasher.esplink import EspLink, scan_ports
from flasher.images import OFFSET, Part, Plan
from flasher.tests.fixtures import sample_images


class RAMStub(ESP32S3ROM.STUB_CLASS):
    """Endpoint implementing the subset of the S3 stub used by cmds, with no OS port."""

    def __init__(self, initial):
        self.memory = bytearray(initial)
        self._port = Mock()
        self.secure_download_mode = False
        self.reset_count = 0
        self.writes = []
        self.fail = False
        self.baud = 115200

    def change_baud(self, baud):
        self.baud = baud

    def read_mac(self):
        return (2, 1, 2, 3, 4, 5)

    def run_stub(self, stub):
        assert stub.text and stub.entry
        return self

    def flash_id(self, cache=True):
        return ((len(self.memory).bit_length() - 1) << 16) | 0x40EF

    def read_spiflash_sfdp(self, *args):
        return 0x50444653

    def run_spiflash_command(self, op):
        assert op in (0x66, 0x99)

    def flash_set_parameters(self, size):
        assert size == len(self.memory)

    def get_chip_revision(self):
        return 2

    def get_major_chip_version(self):
        return 0

    def get_minor_chip_version(self):
        return 2

    def get_secure_boot_enabled(self):
        return False

    get_flash_encryption_enabled = get_secure_boot_v1_enabled = get_encrypted_download_disabled = get_secure_boot_enabled

    def read_flash(self, address, length, progress_fn=None):
        for n in range(0, length, 4096):
            if progress_fn:
                progress_fn(min(n + 4096, length), length, address)
        return bytes(self.memory[address:address+length])

    def flash_md5sum(self, address, length):
        return hashlib.md5(self.memory[address:address+length]).hexdigest()

    def flash_defl_begin(self, length, size, address, encrypted_write):
        assert not encrypted_write
        self.writes.append((address, length))
        self.position = address
        self.decoder = zlib.decompressobj()

    def flash_defl_block(self, block, seq, timeout):
        if self.fail:
            raise SerialException("Cable removed")
        chunk = self.decoder.decompress(block)
        self.memory[self.position:self.position+len(chunk)] = chunk
        self.position += len(chunk)

    def flash_defl_finish(self, reboot, timeout):
        assert not reboot and self.decoder.eof

    def hard_reset(self):
        self.reset_count += 1


class TestEspLink(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.events = []
        self.job = e.Job(lambda *event: self.events.append(event), Path(tmp.name))
        self.link = EspLink(self.job)
        self.app, self.full = sample_images()
        self.stub = RAMStub(self.full)
        self.stub.memory[OFFSET + 99] ^= 1
        self.plan = Plan("app", (Part(OFFSET, "app.bin", self.app),))
        self.layout = e.sha(self.full[e.TABLE:e.TABLE + e.TABLE_SIZE])
        self.expected = e.Device("COM4", "02:01:02:03:04:05", e.FLASH_SIZE, self.layout, self.plan.token)
        p = patch("flasher.esplink.cmds.connect_esp", return_value=self.stub)
        self.addCleanup(p.stop)
        self.connect = p.start()

    def test_upgrade_through_esptool(self):
        previous = EspLog.instance
        self.job.run(self.link, "COM4", "external", self.expected, plan=self.plan)
        self.connect.assert_called_once_with(port="COM4", chip="auto", initial_baud=115200,
                                             connect_attempts=3, before="default-reset")
        self.assertIs(EspLog.instance, previous)
        self.assertEqual(self.stub.writes, [(OFFSET, len(self.app))])
        self.assertEqual(self.stub.memory, self.full)
        self.assertEqual(self.stub.reset_count, 1)
        self.stub._port.close.assert_called_once()
        self.assertEqual(sum(1 for k, v in self.events if k == "progress" and v == 100), 3)
        self.assertTrue(any("digest matched" in v for k, v in self.events if k == "log"))

    def test_manual_install_through_esptool(self):
        plan = Plan("merged", (Part(0, "full.bin", self.full),))
        expected = e.Device("COM4", self.expected.mac, e.FLASH_SIZE, self.layout, plan.token)
        self.job.run(self.link, "COM4", "external", expected, manual=True, plan=plan)
        self.assertEqual(self.connect.call_args.kwargs["before"], "no-reset")
        self.assertEqual(self.stub.writes, [(0, e.FLASH_SIZE)])
        self.assertEqual(self.stub.memory, self.full)

    def test_no_automatic_resume_on_other_port(self):
        self.stub.fail = True
        with self.assertRaises(SerialException):
            self.job.run(self.link, "COM4", "external", self.expected, plan=self.plan)
        self.assertEqual(self.stub.WRITE_FLASH_ATTEMPTS, 1)
        self.assertEqual(self.stub.reset_count, 0)
        self.stub._port.open.assert_not_called()
        self.stub._port.close.assert_called_once()

    def test_incompatible_and_protected_devices(self):
        for prop, val in (("CHIP_NAME", "ESP32-C3"), ("secure_download_mode", True),
                          ("get_secure_boot_enabled", lambda: True),
                          ("get_flash_encryption_enabled", lambda: True),
                          ("read_mac", lambda: bytes(6)), ("flash_id", lambda cache: 0xffffff)):
            with self.subTest(prop=prop), patch.object(self.stub, prop, val):
                with self.assertRaises(e.Blocked):
                    self.job.run(EspLink(self.job), "COM4", "probe")
                self.assertEqual(self.stub.writes, [])

    def test_filtered_port_selection(self):
        def make(name, vid=None, pid=None):
            return Mock(device=name, description=f"USB ({name})", vid=vid, pid=pid)

        with patch("flasher.esplink.comports",
                   return_value=[make("COM12"), make("COM2"), make("COM4", 0x303A, 0x1001),
                                 make("COM0"), make("loop://")]):
            result = scan_ports()
        self.assertEqual([p.name for p in result], ["COM4", "COM2", "COM12"])
        self.assertTrue(result[0].native)
        self.assertEqual(result[1].description, "USB")
