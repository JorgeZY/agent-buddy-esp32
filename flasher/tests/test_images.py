"""All binary fixtures are in memory or in an isolated temporary directory."""
import hashlib
import json
import struct
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest.mock import patch

from flasher import engine, packages
from flasher.tests.fixtures import sample_images
from flasher.images import (FLASH_SIZE, MAX_FLASH, OFFSET, SECTOR, TABLE, TABLE_SIZE,
                            Blocked, Part, Plan, address, inspect_image, partitions, sha)


def change_app(original: bytes) -> bytes:
    # Different valid image made by changing segment data, its XOR and the appended hash.
    data = bytearray(original)
    data[120] ^= 0x40
    data[-33] ^= 0x40
    data[-32:] = hashlib.sha256(data[:-32]).digest()
    return bytes(data)


def layout_with(table, index, *, start=None, size=None, flags=None):
    data = bytearray(table)
    for pos, value in ((4, start), (8, size), (28, flags)):
        if value is not None:
            struct.pack_into("<I", data, index * 32 + pos, value)
    digest_at = data.index(b"\xeb\xeb" + b"\xff" * 14)
    data[digest_at+16:digest_at+32] = hashlib.md5(data[:digest_at]).digest()
    return bytes(data)


class TestImages(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app, cls.full = sample_images()
        cls.table = cls.full[TABLE:TABLE+TABLE_SIZE]
        cls.boot = cls.full[:inspect_image(cls.full).length]
        cls.new = change_app(cls.app)
        cls.mac = "02:01:02:03:04:05"

    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name) / "固件 文件"
        self.root.mkdir()

    def file(self, name, data):
        path = self.root / name
        path.write_bytes(data)
        return path

    def check(self, plan, table=None, size=FLASH_SIZE):
        plan.check(self.table if table is None else table, size, self.mac, 2)

    def test_hex_address_and_limits(self):
        for text in ("0x10000", "10000", "  0X10000 "):
            self.assertEqual(address(text), OFFSET)
        for text in ("", "-0x1", "xyz", "0x10001", "0x2000000", "0x0,1"):
            with self.subTest(text=text), self.assertRaises(Blocked):
                address(text)

    def test_multiple_local_applications_can_be_imported(self):
        for binary in (self.app, self.new):
            selected, = packages.load(self.file("新版本应用.bin", binary))
            self.assertEqual(selected.kind, "app")
            self.assertEqual(selected.parts[0].address, OFFSET)
            self.assertEqual(selected.parts[0].data, binary)
            self.check(selected)
        self.assertNotEqual(sha(self.new), sha(self.app))

    def test_snapshot_is_not_replaced_after_selection(self):
        p = self.file("app.bin", self.new)
        selected, = packages.load(p)
        p.write_bytes(self.app)
        self.assertEqual(selected.parts[0].data, self.new)
        self.assertNotEqual(selected.token, packages.load(p)[0].token)

    def test_malformed_app_images(self):
        for n in (0, 1, 12, 23, 125, -33, -1):
            data = bytearray(self.app)
            data[n] ^= 0xff
            with self.subTest(byte=n), self.assertRaises(Blocked):
                packages.load(self.file("broken.bin", bytes(data)))
        for data in [b"", b"\xe9", b"corrupt", self.app[:-4], self.app + b"unrecognized trailer"]:
            with self.assertRaises(Blocked):
                packages.load(self.file("bad.bin", data))

    def test_merged_and_app_cannot_be_swapped(self):
        plan, = packages.load(self.file("combined.bin", self.full))
        self.assertEqual(plan.kind, "merged")
        self.check(plan, bytes(TABLE_SIZE))
        with self.assertRaises(Blocked):
            Plan("merged", (Part(0, "app.bin", self.app),))
        with self.assertRaises(Blocked):
            Plan("app", (Part(OFFSET, "combined.bin", self.full),))
        with self.assertRaises(Blocked):
            Plan("custom", (Part(0, "combined.bin", self.full),))
        with self.assertRaises(Blocked):
            Plan("custom", (Part(0, "app.bin", self.app),))

    def test_short_merged_and_corrupt_embedded_app(self):
        raw = self.full[:OFFSET+len(self.app)]
        self.check(Plan("merged", (Part(0, "short.bin", raw),)))
        with self.assertRaises(Blocked):
            Plan("merged", (Part(0, "bad.bin", raw[:-10]),))
        with self.assertRaises(Blocked):
            Plan("merged", (Part(0, "empty.bin", raw[:OFFSET] + bytes([255])*4096),))

    def test_unaligned_and_overlapping_writes(self):
        with self.assertRaises(Blocked):
            Part(0x10001, "app.bin", self.app)
        with self.assertRaises(Blocked):
            Part(MAX_FLASH, "out.bin", b"x")
        with self.assertRaisesRegex(Blocked, "重叠"):
            Plan("custom", (Part(0x310000, "first.bin", b"A"*4097), Part(0x311000, "second.bin", b"B")))
        with self.assertRaises(Blocked):
            Plan("custom", (Part(0x1000, "bad.bin", b"A"),))
        with self.assertRaises(Blocked):
            Plan("custom", (Part(0x9000, "bad.bin", self.table),))

    def test_layout_validation_and_different_valid_layout(self):
        app = Plan("app", (Part(OFFSET, "app.bin", self.new),))
        changed = layout_with(self.table, 2, size=0x200000)
        self.assertNotEqual(sha(changed), sha(self.table))
        self.check(app, changed)
        for bad in (bytes(TABLE_SIZE), self.table[:66], self.table[:-1].replace(b"app0", b"app1"),
                    layout_with(self.table, 2, size=0x100000), layout_with(self.table, 2, flags=1),
                    layout_with(self.table, 3, start=0x300000), layout_with(self.table, 3, start=0x320000, size=0x100000),
                    layout_with(self.table, 2, start=0x11000)):
            with self.assertRaises(Blocked):
                self.check(app, bad)

    def test_data_writes_must_fit_one_partition(self):
        for start, data in ((OFFSET, b"text"), (OFFSET+SECTOR, self.new), (0x310000, self.boot),
                            (0xdf0000, b"data"), (0xD000, bytes(5000))):
            with self.subTest(start=start), self.assertRaises(Blocked):
                self.check(Plan("custom", (Part(start, "test.bin", data),)))
        self.check(Plan("custom", (Part(0x310000, "data.bin", b"xyz"),)))

    def test_multifile_uses_incoming_table_on_blank_chip(self):
        mixed = Plan("custom", (Part(OFFSET, "app.bin", self.new), Part(TABLE, "pt.bin", self.table),
                                Part(0, "boot.bin", self.boot), Part(0xe000, "ota.bin", self.full[0xe000:OFFSET])))
        self.check(mixed, b"\xff" * TABLE_SIZE)
        self.assertEqual([p.address for p in mixed.parts], [0, TABLE, 0xe000, OFFSET])
        broken = layout_with(self.table, 2, size=0x100000)
        with self.assertRaises(Blocked):
            self.check(Plan("custom", (Part(TABLE, "pt.bin", broken), Part(OFFSET, "app.bin", self.app))))

    def test_revision_check(self):
        bad = bytearray(self.app)
        struct.pack_into("<H", bad, 15, 101)
        bad[-32:] = hashlib.sha256(bad[:-32]).digest()
        with self.assertRaisesRegex(Blocked, "修订版本"):
            self.check(Plan("app", (Part(OFFSET, "future.bin", bytes(bad)),)))

    def test_idf_and_legacy_manifest(self):
        files = {"0x0": "boot.bin", "0x8000": "pt.bin", "0x10000": "app.bin"}
        for n, b in zip(files.values(), (self.boot, self.table, self.new)):
            self.file(n, b)
        for meta in [{"flash_files": files, "extra_esptool_args": {"chip": "esp32s3"}},
                     {"parts": list(files.items()), "chip": "ESP32-S3"}]:
            plan, = packages.load(self.file("flasher_args.json", json.dumps(meta).encode()))
            self.check(plan)
            self.assertEqual(len(plan.parts), 3)

    def test_reject_partial_tables_and_encrypted_inputs(self):
        for data in (self.table[:96], self.table[:160], self.table[:-1]):
            with self.assertRaises(Blocked):
                Plan("custom", (Part(TABLE, "pt.bin", data),))
        for keys in ({"app": {"encrypted": "true"}}, {"encrypted_files": {"0x10000": "x.bin"}},
                     {"write_flash_args": ["--encrypt"]}):
            with self.assertRaisesRegex(Blocked, "加密"):
                packages.from_manifest({"flash_files": {"0x10000": "app.bin"}, **keys}, packages._read)
        for data in (self.boot+b"other", self.boot+b"\x01"):
            with self.assertRaises(Blocked):
                Plan("custom", (Part(0, "boot.bin", data),))

    def test_json_recipe_uses_new_build_on_explicit_reload_only(self):
        (self.root / "build").mkdir()
        binary = self.file("build/主程序.bin", self.app)
        table = self.file("table.bin", self.table)
        recipe = self.root / "本地编译.json"
        fixed = self.root / "固定版本.zip"
        original = Plan("custom", (Part(TABLE, table.name, self.table, table),
                                   Part(OFFSET, binary.name, self.app, binary)))
        packages.save(recipe, original)
        packages.save(fixed, original)
        text = recipe.read_text("utf8")
        self.assertIn("build/主程序.bin", text)
        self.assertNotIn(str(self.root), text)
        self.assertNotIn("sha256", text)
        pending, = packages.load(recipe)
        self.assertEqual(pending, original)
        binary.write_bytes(self.new)
        changed, = packages.load(recipe)
        self.assertEqual(pending.parts[1].data, self.app)
        self.assertNotEqual(changed.token, pending.token)
        self.assertEqual(changed.parts[1].data, self.new)
        self.assertEqual(changed.parts[1].address, OFFSET)
        self.assertEqual(packages.load(fixed)[0], original)
        with self.assertRaises(Blocked):
            packages.save(recipe, original)
        self.assertEqual(recipe.read_text("utf8"), text)
        binary.unlink()
        with self.assertRaises(Blocked):
            packages.load(recipe)

    def test_link_recipe_paths_and_reserved_names(self):
        path = self.file("本地.bin", self.app)
        plan, = packages.load(path)
        other = self.root / "other"
        other.mkdir()
        for name in ("backup.json", "a.bin", "other/sibling.json"):
            with self.assertRaises(Blocked):
                packages.save(self.root / name, plan)
        packages.save(self.root / "fixed.zip", plan)
        with self.assertRaises(Blocked):
            packages.save(self.root / "links.json", packages.load(self.root / "fixed.zip")[0])
        self.assertEqual(list(other.iterdir()), [])

    def test_manifest_does_not_leave_its_directory(self):
        for bad in ("../some.bin", r"D:\dir\bad.bin", r"\\path\bad.bin", "bad.bin:file", "README.md"):
            with self.assertRaises(Blocked), patch("flasher.packages._read", side_effect=AssertionError):
                packages.from_manifest({"flash_files":{"0x10000": bad}}, packages._read)
        for raw in [b'{"flash_files":{},"flash_files":{}}', b'[1]', b'{"chip":"ESP32-C3"}', b'bad']:
            with self.assertRaises(Blocked):
                packages.load(self.file("bad.json", raw))

    def test_portable_plan_has_only_selected_bins_and_index(self):
        plan = Plan("custom", (Part(OFFSET, "更新固件.bin", self.new), Part(0x310000, "使用数据.bin", b"test")))
        path = self.root / "我的方案.zip"
        packages.save(path, plan)
        self.assertEqual(packages.load(path), [plan])
        with zipfile.ZipFile(path) as z:
            self.assertEqual(len(z.namelist()), 3)
            self.assertNotIn(str(self.root), z.read(packages.MANIFEST).decode())
            index = json.loads(z.read(packages.MANIFEST))
            blobs = {i["file"]:z.read(i["file"]) for i in index["files"]}
        for alter_address in (True, False):
            with zipfile.ZipFile(path, "w") as z:
                index["files"][0]["address"] = "0x20000" if alter_address else "0x10000"
                z.writestr(packages.MANIFEST, json.dumps(index))
                for k, v in blobs.items():
                    z.writestr(k, v if alter_address else b"broken")
            with self.assertRaises(Blocked):
                packages.load(path)

    def test_release_zip_ignores_unrelated_binaries_and_checks_hashes(self):
        path = self.root / "release.zip"
        data = {"firmware/upgrade_0x10000/a.bin": self.new, "firmware/full_0x0/m.bin": self.full}
        for bad in (False, True):
            with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
                z.writestr("some.exe", b"ignore")
                z.writestr("other/app.bin", b"ignore")
                z.writestr("SHA256SUMS.txt", "".join(f"{sha(b)}  {n}\n" for n,b in data.items()))
                for n, b in data.items():
                    z.writestr(n, b"corrupt" if bad else b)
            if bad:
                with self.assertRaises(Blocked):
                    packages.load(path)
            else:
                self.assertEqual([x.kind for x in packages.load(path)], ["app", "merged"])

    def test_invalid_backup_and_other_mac(self):
        device = engine.Device("COM4", self.mac, FLASH_SIZE, sha(self.table))
        backup = engine.save_backup(self.root, device, self.full)
        plan, = packages.load(backup / "backup.json")
        self.assertEqual(plan.kind, "restore")
        self.assertEqual(packages.load(backup / "flash-0x0.bin"), [plan])
        self.check(plan)
        with self.assertRaisesRegex(Blocked, "原设备"):
            plan.check(self.table, FLASH_SIZE, "00:11:22:33:44:55")
        with self.assertRaises(Blocked):
            packages.save(self.root / "bad.zip", plan)
        (backup / "flash-0x0.bin").write_bytes(self.new)
        with self.assertRaises(Blocked):
            packages.load(backup / "backup.json")
