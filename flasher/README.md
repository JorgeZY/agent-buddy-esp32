# Building Agent Desk Flasher

Windows x64, CPython 3.12.14, Tk, esptool 5.6.0 and PyInstaller. See the [Windows user guide](../docs/flasher-windows.md) for flashing and recovery. The updater has no command-line write mode, no remote update service and no automatic flash on device arrival.

## Build from the matching release

1. Install [uv](https://docs.astral.sh/uv/) and download the [pinned firmware ZIP](https://github.com/JorgeZY/agent-buddy-esp32/releases/download/windows-v0.3.1/agent-desk-jc4827w543c-firmware.zip).
2. From the project root, run the following PowerShell command with the actual archive path.

```powershell
.\tools\build-agent-desk-flasher.ps1 -FirmwareZip .\agent-desk-jc4827w543c-firmware.zip
```

The script builds an isolated environment, verifies the embedded image hashes, runs the offline tests and builds both distributions under a new `output/flasher-*` directory. The root `AgentDeskFlasher.exe` runs by itself. Distribute the whole `portable` directory for the version that uses adjacent libraries. Both EXEs support `--self-test` for an offline resources and UI check. Exit code zero indicates success. The test never opens a serial port.

For source development, place the two matching images in `.tools/arduino/desk-binaries` or set `AGENT_DESK_BUILD_IMAGES` to a directory containing both BIN files. The packaged application always reads its own resources. A firmware change requires checking the application offset and size, the partition table digest, and updating the version and image digests in `engine.py`.

```powershell
$python = '.\.tools\flasher-packaging\venv\Scripts\python.exe'
& $python -m unittest discover -s flasher/tests -v
& $python -m flasher.tests.render output/flasher-preview
& $python -m flasher.main
```

The tests use a memory-backed ESP32-S3 stub to exercise the real esptool read, compressed write and verify functions. GUI tests use simulated port lists and temporary backup directories. They do not establish hardware compatibility or verify that a particular screen boots.

## Distribution

Original project files use the repository MIT license. The Windows flasher includes esptool, so the combined executable is distributed under GPL-3.0-or-later. See [NOTICE.txt](NOTICE.txt) and [COPYING](COPYING). The separate firmware and bridge retain their original licenses.
