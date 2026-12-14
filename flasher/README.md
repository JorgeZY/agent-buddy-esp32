# Building Agent Desk Flasher

Windows x64, CPython 3.12.14, Tk, esptool 5.6.0 and PyInstaller. See the [Windows user guide](../docs/flasher-windows.md) for flashing and recovery. The updater has no command-line write mode, no remote update service and no automatic flash on device arrival.

## Build on Windows

Install [uv](https://docs.astral.sh/uv/) and run the build from the project root in PowerShell. No device firmware is needed.

```powershell
.\tools\build-agent-desk-flasher.ps1
```

The script creates an isolated environment, runs offline tests with synthetic images and builds two distributions under a new `output/flasher-*` directory. The root `AgentDeskFlasher.exe` runs by itself. Distribute the whole `portable` directory for the version that uses adjacent libraries. Neither build includes device firmware. The version identifies the tool only.

Both builds start with an empty selection. Without an import, users can inspect a device and back up its flash. Select a BIN, ZIP or JSON, drop it on the EXE or build a custom plan to prepare a write. Every new plan requires a fresh device check and confirmation. Files alongside the EXE are never selected automatically.

Run either EXE with `--self-test` to check the empty initial state, UI and runtime resources without opening a serial port. Pass file paths after `--self-test` to check imports as well. Exit code zero indicates success.

## Develop and test

```powershell
$python = '.\.tools\flasher-packaging\venv\Scripts\python.exe'
& $python -m unittest discover -s flasher/tests -v
& $python -m flasher.tests.render output/flasher-preview
& $python -m flasher.main
```

The tests use a memory-backed ESP32-S3 stub to exercise the real esptool read, compressed write and verify functions. GUI tests use simulated port lists and temporary backup directories. They do not establish hardware compatibility or verify that a particular screen boots.

## Reusable flash plans

`packages.py` reads files as data. It ignores command strings in ESP-IDF manifests. No script, installer or executable from a ZIP is launched. An Agent Desk release ZIP can contain one BIN in each of `firmware/upgrade_0x10000/` and `firmware/full_0x0/`. Include those paths in a root `SHA256SUMS.txt` when shipping checksums. Keep the directory names stable so older tools can open future firmware releases.

The editor exports two formats. A ZIP contains `agent-desk-flash.json` with format `agent-desk-flash/1`, embedded images, SHA-256 for each image and a digest over the mode, addresses and contents. A local recipe uses `agent-desk-links/1`, resolves only relative paths under the recipe directory and reads the current files on explicit reload. The mode is `app`, `merged` or `custom`. Addresses are hexadecimal strings. For example, save the following file next to a build directory.

```json
{
  "format": "agent-desk-links/1",
  "chip": "ESP32-S3",
  "mode": "app",
  "files": [{"address": "0x10000", "file": "build/agent_desk_device.ino.bin"}]
}
```

`images.py` validates the selected data and checks target partitions. `engine.py` binds the probe to the plan digest, device and partition layout. The worker writes an immutable snapshot after a verified backup, then compares each target with a fresh read. A backup is scoped to the original chip MAC and capacity and cannot be exported as a general plan.

## Distribution

Original project files use the repository MIT license. The Windows flasher includes esptool, so the combined executable is distributed under GPL-3.0-or-later. See [NOTICE.txt](NOTICE.txt) and [COPYING](COPYING). The separate firmware and bridge retain their original licenses.
