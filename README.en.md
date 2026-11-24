# Agent Desk

[中文](README.md) · English

A small desk display for Codex and Claude Code. A local bridge on Windows collects events by session, and the desktop simulator and JC4827W543C touchscreen share a 480×272 LVGL interface.

![Agent Desk desktop simulator preview](simulator/docs/preview.png)

## Read the display

- Select a session card to see its project, current turn duration, and latest action. Pixel characters change with the provider and session state.
- Each page shows three cards, with up to 30 session records retained. Swipe across the cards or use the header arrows to page through them. Switch between all sessions and online sessions from the header.
- Select the task area to inspect the latest available tool call. Handle approvals and questions in the Codex window or Claude Code terminal that raised them.

A completed turn marks the end of the current reply. The elapsed time reflects observed activity and freezes when a session stops sending updates for an extended period. See the [user guide](docs/使用手册.md) for status details and troubleshooting.

## Run the demo

Run these commands from the repository root. For a fresh Windows setup, install uv first, then use the setup script to install the build tools and Python dependencies. The demo uses built-in sessions.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\setup-dev.ps1
.\start-simulator.cmd
```

Build requirements, keyboard shortcuts, and headless rendering are covered in the [simulator guide](simulator/README.md) and [Windows development guide](docs/windows-dev.md).

## Connect live sessions

### Portable Windows bridge

For a device running Agent Desk firmware, download and fully extract `agent-desk-bridge-windows-x64.zip`, then double-click `AgentDeskBridge.exe`. The bridge detects serial ports and prompts for port selection and hook setup when needed. The package includes its runtime. [Download the bridge](https://github.com/JorgeZY/agent-buddy-esp32/releases) · [User guide](docs/bridge-windows.md)

### Run from source

Follow the [live setup guide](docs/claude-code-live.md) to install the user hooks. Both launchers discover active local Codex sessions, and approved Codex hooks enable permission prompts on the display. Claude Code reports events through its user hooks.

| Where to display sessions | Windows command |
| --- | --- |
| Desktop window | `.\start-agent-desk-live.cmd` |
| JC4827W543C running Agent Desk firmware | `.\start-agent-desk-usb.cmd --serial-port COM3` |

For USB, replace `COM3` with the port shown in Windows Device Manager. See the [device setup guide](docs/claude-code-live.md#jc4827w543c-真机) for firmware builds and USB checks.

The local bridge records session metadata and sends filtered tool-call previews to the display. See the [snapshot and redaction details](docs/claude-code-live.md#数据与范围).

## Repository layout

| Path | Contents |
| --- | --- |
| `simulator/` | Shared LVGL interface, desktop runner, fonts, and tests |
| `agent_desk_device/` | Display, touch, and USB serial input for the JC4827W543C |
| `bridge/` | Local hooks, the Codex session adapter, and the state bridge |
| `tools/` | Windows development setup, bridge packaging, firmware build, and touch test |
| `case/` | Printable enclosure models and assembly notes |
| `agent_buddy/`, `firmware/` | Reference firmware source and binaries |

For an optional enclosure, see the [Quiet Desk V3.1 fit checks and assembly notes](case/jc4827-desk-v3.1/README.zh-CN.md). The [roadmap](docs/agent-desk-roadmap.md) records ideas under consideration for Agent Desk.

## Credits and license

This repository retains reference firmware and assets from bruc3van’s Agent Buddy project. Agent Desk adds its session bridge, LVGL interface, and JC4827W543C device build. [Reference project](https://github.com/bruc3van/agent-buddy-esp32) · [MIT license](LICENSE)
