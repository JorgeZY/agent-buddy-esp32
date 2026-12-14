# SPDX-License-Identifier: MIT
"""Local BINs, portable ZIPs and relative JSON recipes. No scripts or command execution."""
from __future__ import annotations

import json
import os
import re
import tempfile
import zipfile
import zlib
from pathlib import Path, PurePosixPath
from typing import Callable

from flasher.images import (MAX_FLASH, MAX_PARTS, OFFSET, TABLE, TABLE_SIZE, Blocked,
                            Part, Plan, address, inspect_image, sha)

MANIFEST = "agent-desk-flash.json"
MAX_JSON = 128 * 1024
MAX_ZIP = 256 * 1024 * 1024


def _read(path: Path, limit: int) -> bytes:
    if not path.is_file() or not 0 < path.stat().st_size <= limit:
        raise Blocked(f"{path.name} 不存在、为空或过大。")
    with path.open("rb") as fp:
        data = fp.read(limit + 1)
    if not 0 < len(data) <= limit:
        raise Blocked(f"{path.name} 长度异常。")
    return data


def _safe_name(value: str) -> str:
    if not isinstance(value, str) or not value or len(value) > 512:
        raise Blocked("方案内的文件名无效。")
    parts = value.replace("\\", "/").split("/")
    if any(not p or p in (".", "..") or ":" in p or p[-1] in " ."
           or any(ord(c) < 32 for c in p) for p in parts):
        raise Blocked("方案只能引用同目录或子目录下的 BIN。")
    return "/".join(parts)


def _manifest(data: bytes) -> dict:
    def unique(pairs):
        obj = dict(pairs)
        if len(obj) != len(pairs):
            raise Blocked("清单存在重复的键。")
        return obj
    try:
        obj = json.loads(data.decode("utf-8-sig"), object_pairs_hook=unique)
    except (ValueError, RecursionError) as exc:
        raise Blocked("无法读取 JSON 清单。") from exc
    if not isinstance(obj, dict):
        raise Blocked("JSON 清单结构无效。")
    return obj


def _backup(meta: dict, read: Callable[[str, int], bytes]) -> Plan:
    data = read("flash-0x0.bin", MAX_FLASH)
    if (meta.get("chip") != "ESP32-S3" or meta.get("offset") != 0
            or type(meta.get("capacity")) is not int or not isinstance(meta.get("mac"), str)
            or meta.get("length") != len(data) or meta.get("sha256") != sha(data)
            or meta.get("partition_sha256") != sha(data[TABLE:TABLE + TABLE_SIZE])):
        raise Blocked("备份的设备信息、长度、分区或 SHA-256 不符。请选择原目录的 backup.json。")
    return Plan("restore", (Part(0, "flash-0x0.bin", data),), meta["mac"].upper(), meta["capacity"])


def from_manifest(meta: dict, read: Callable[[str, int], bytes], directory: Path | None = None) -> Plan:
    """Accept a checksummed plan, ESP-IDF flasher_args or the legacy project manifest."""
    options = meta.get("extra_esptool_args", {})
    if not isinstance(options, dict):
        raise Blocked("清单芯片参数无效。")
    for chip in (options.get("chip", "esp32s3"), meta.get("chip", "esp32s3")):
        if not isinstance(chip, str) or chip.lower().replace("-", "") != "esp32s3":
            raise Blocked("清单不是 ESP32-S3 固件。")
    if (meta.get("encrypted_files") or meta.get("encrypt_files")
            or any(isinstance(row, dict) and str(row.get("encrypted", "false")).lower() not in ("false", "0")
                   for row in (meta, *meta.values()))
            or "--encrypt" in str(meta.get("write_flash_args", []))):
        raise Blocked("此清单要求加密写入，请使用原厂授权的固件流程。")
    kind = "custom"
    indexed = meta.get("format") == "agent-desk-flash/1"
    if "format" in meta:
        kind = meta.get("mode")
        linked = directory is not None and meta["format"] == "agent-desk-links/1"
        if not (indexed or linked) or kind not in ("app", "custom", "merged"):
            raise Blocked("不支持此方案格式或模式。")
        rows = meta.get("files")
    elif "flash_files" in meta and isinstance(meta["flash_files"], dict):
        rows = [{"address": k, "file": v} for k, v in meta["flash_files"].items()]
    elif "parts" in meta and isinstance(meta["parts"], list):
        rows = []
        for row in meta["parts"]:
            if not isinstance(row, list) or len(row) != 2:
                raise Blocked("清单中的文件和地址必须成对出现。")
            rows.append({"address": row[0], "file": row[1]})
    else:
        raise Blocked("不支持此清单，请使用方案包、flasher_args.json 或 backup.json。")
    if not isinstance(rows, list) or not 1 <= len(rows) <= MAX_PARTS:
        raise Blocked("方案中应包含 1 至 32 个文件。")
    parts, remaining = [], MAX_FLASH
    for item in rows:
        if not isinstance(item, dict) or not isinstance(item.get("address"), str):
            raise Blocked("清单地址应为十六进制字符串。")
        if str(item.get("encrypted", "false")).lower() not in ("false", "0"):
            raise Blocked("不支持加密写入。")
        name = _safe_name(item.get("file"))
        if not name.lower().endswith(".bin") or PurePosixPath(name).name.lower() == "flash-0x0.bin":
            raise Blocked("方案只能选择固件 BIN。恢复备份请单独导入 backup.json。")
        part = Part(address(item["address"]), PurePosixPath(name).name, read(name, remaining),
                    directory / name if directory else None)
        if (indexed or "sha256" in item) and item.get("sha256") != part.digest:
            raise Blocked(f"{part.name} 与清单中的 SHA-256 不符。")
        remaining -= len(part.data)
        parts.append(part)
    result = Plan(kind, tuple(parts))
    if indexed and meta.get("plan_sha256") != result.token:
        raise Blocked("方案的刷写方式或地址发生了变化，请核对原包。")
    return result


def _zip(path: Path) -> list[Plan]:
    if path.stat().st_size > MAX_ZIP:
        raise Blocked("ZIP 超过 256 MiB。请直接选择需要的 BIN。")
    with zipfile.ZipFile(path) as archive:
        names = [info.filename for info in archive.infolist() if not info.is_dir()]
        if len(names) > 5000 or len(set(n.casefold() for n in names)) != len(names):
            raise Blocked("ZIP 文件数过多或包含重名条目。")

        def read(name, limit):
            if name not in names:
                raise Blocked(f"ZIP 缺少 {name}。")
            info = archive.getinfo(name)
            if (not 0 < info.file_size <= limit or info.flag_bits & 1
                    or info.compress_type not in (zipfile.ZIP_DEFLATED, zipfile.ZIP_STORED)):
                raise Blocked("ZIP 中的文件为空、过大、加密或使用了不支持的压缩格式。")
            with archive.open(info) as fp:
                return fp.read(limit + 1)

        if MANIFEST in names:
            index = _manifest(read(MANIFEST, MAX_JSON))
            if index.get("format") != "agent-desk-flash/1":
                raise Blocked("ZIP 方案必须包含文件与地址的校验值。")
            return [from_manifest(index, read)]
        # Only open recognized firmware entries. A full Windows release also contains EXEs.
        choices = []
        sums = {}
        if "SHA256SUMS.txt" in names:
            for line in read("SHA256SUMS.txt", 2 * 1024 * 1024).decode("utf-8-sig").splitlines():
                pieces = line.split(maxsplit=1)
                if len(pieces) == 2:
                    sums[pieces[1].lstrip("*").replace("\\", "/")] = pieces[0].lower()
        for mode, folder, start in (("app", "upgrade_0x10000", OFFSET), ("merged", "full_0x0", 0)):
            candidates = [n for n in names if n.lower().startswith(f"firmware/{folder}/")
                          and n.lower().endswith(".bin")]
            if len(candidates) > 1:
                raise Blocked(f"{folder} 下存在多个镜像，请单独选择 BIN。")
            if not candidates:
                continue
            name = _safe_name(candidates[0])
            part = Part(start, PurePosixPath(name).name, read(name, MAX_FLASH))
            if "SHA256SUMS.txt" in names and sums.get(name) != part.digest:
                raise Blocked(f"发行包中 {part.name} 的 SHA-256 不符。")
            choices.append(Plan(mode, (part,)))
        if not choices:
            raise Blocked("ZIP 中没有发现刷写方案或 Agent Desk 发行固件，请解压后选择 BIN。")
        return choices


def read_bin(path: Path) -> bytes:
    if path.suffix.lower() != ".bin" or path.name.lower() == "flash-0x0.bin":
        raise Blocked("请选择固件 BIN。原始备份请通过 backup.json 恢复。")
    return _read(path, MAX_FLASH)


def suggest(name: str, data: bytes) -> int | None:
    if data[:2] == b"\xaa\x50":
        return TABLE
    if data[:1] == b"\xe9":
        return OFFSET if inspect_image(data).is_app else 0
    if name.lower() in ("boot_app0.bin", "ota_data_initial.bin"):
        return 0xE000
    return None


def load(path: Path) -> list[Plan]:
    """Snapshot a selected file. Later substitutions on disk cannot change a pending write."""
    path = path.resolve()
    if path.suffix.lower() == ".zip":
        try:
            return _zip(path)
        except (zipfile.BadZipFile, UnicodeError, RuntimeError, EOFError, zlib.error) as exc:
            raise Blocked("无法校验 ZIP，请检查文件是否完整或已加密。") from exc
    if path.name.lower() == "flash-0x0.bin":
        path = path.with_name("backup.json")
    if path.suffix.lower() == ".json":
        meta = _manifest(_read(path, MAX_JSON))

        def read(name, limit):
            target = (path.parent / _safe_name(name)).resolve()
            if not target.is_relative_to(path.parent):
                raise Blocked("清单引用的文件位于方案目录以外。")
            return _read(target, limit)

        if path.name.lower() == "backup.json":
            return [_backup(meta, read)]
        return [from_manifest(meta, read, path.parent)]
    data = read_bin(path)
    start = suggest(path.name, data)
    if start is None:
        raise Blocked("未识别到应用或合并镜像。写入数据 BIN 请在「自定义地址」中指定分区。")
    part = Part(start, path.name, data, path)
    kind = "app" if start == OFFSET else ("merged" if start == 0 and len(data) > TABLE else "custom")
    return [Plan(kind, (part,))]


def _links(path: Path, plan: Plan) -> dict:
    # A recipe follows the files on the next explicit load, never during an active job.
    entries = []
    for part in plan.parts:
        if part.source is None:
            raise Blocked("此方案的 BIN 在 ZIP 内。请保存 ZIP，或先解压并选择本地 BIN。")
        source = part.source.resolve()
        if not source.is_relative_to(path.parent.resolve()):
            raise Blocked("请将 JSON 保存到所有 BIN 的共同上级目录，或选择 ZIP。")
        if sha(read_bin(source)) != part.digest:
            raise Blocked(f"{source.name} 已被替换，请重新导入后再保存。")
        entries.append({"address": f"0x{part.address:X}", "file": source.relative_to(path.parent.resolve()).as_posix()})
    return {"format": "agent-desk-links/1", "mode": plan.kind, "chip": "ESP32-S3", "files": entries}


def save(path: Path, plan: Plan) -> None:
    """Save a fixed snapshot or a relative-path recipe. Verify before replacing any destination."""
    if plan.kind == "restore" or any(p.name.lower() == "flash-0x0.bin" for p in plan.parts):
        raise Blocked("设备备份可能包含私密设置，请保留原始目录，不导出为通用方案。")
    suffix = path.suffix.lower()
    if suffix not in (".json", ".zip") or path.name.lower() == "backup.json":
        raise Blocked("请使用 .zip 或 .json 扩展名，不能覆盖 backup.json。")
    index = {"format": "agent-desk-flash/1", "mode": plan.kind, "chip": "ESP32-S3",
             "plan_sha256": plan.token, "files": []}
    with tempfile.NamedTemporaryFile(dir=path.parent, suffix=suffix, delete=False) as f:
        temp = Path(f.name)
    try:
        if suffix == ".json":
            temp.write_text(json.dumps(_links(path, plan), indent=2, ensure_ascii=False), "utf-8")
        else:
            with zipfile.ZipFile(temp, "w", zipfile.ZIP_DEFLATED, compresslevel=3) as archive:
                for number, part in enumerate(plan.parts):
                    name = f"images/{number:02d}/{part.name}"
                    index["files"].append({"file": name, "address": f"0x{part.address:X}",
                                           "sha256": part.digest})
                    archive.writestr(name, part.data)
                archive.writestr(MANIFEST, json.dumps(index, indent=2, ensure_ascii=False))
        if load(temp)[0].token != plan.token:
            raise Blocked("保存的方案校验失败。")
        os.replace(temp, path)
    finally:
        temp.unlink(missing_ok=True)
