# Agent Desk

[中文](README.md) · English

Agent Desk is a small desk display for Codex and Claude Code. A local Windows bridge tracks sessions and sends their status over USB to a **JC4827W543C**. The device and the desktop simulator share a **480×272 LVGL interface**.

![Agent Desk desktop simulator preview](simulator/docs/preview.png)

**[Claude Code and TeamHub on the Desk](docs/team-hub.md)**　After pairing, run `/desk:control on` in each original interactive Claude Code session you want to use. Tap to start a question on the display, review every page of the local draft and its source, then tap to send. The feature is off by default.

**[Windows v0.7.0](https://github.com/JorgeZY/agent-buddy-esp32/releases/tag/windows-v0.7.0)**　[Download the Windows x64 bundle](https://github.com/JorgeZY/agent-buddy-esp32/releases/download/windows-v0.7.0/agent-desk-jc4827w543c-windows-x64.zip) · [SHA-256 checksums](https://github.com/JorgeZY/agent-buddy-esp32/releases/download/windows-v0.7.0/SHA256SUMS.txt). For touch controls, upgrade TeamHub, the plugin, the bridge and the firmware together. The v0.5.2 bridge still supports local session monitoring.

**Update the display**　Extract the bundle, close the bridge and run `AgentDeskFlasher.exe`. The flasher starts with no firmware. Click **选择固件** to open the original bundle ZIP or the [firmware ZIP](https://github.com/JorgeZY/agent-buddy-esp32/releases/download/windows-v0.7.0/agent-desk-jc4827w543c-firmware.zip). For a display with the same partition layout, choose **应用升级**, check the device and confirm the backup and upgrade. The [standalone flasher](https://github.com/JorgeZY/agent-buddy-esp32/releases/download/windows-v0.7.0/AgentDeskFlasher.exe) also supports manual BIN, ZIP and JSON imports and custom addresses. [Flashing, backups and recovery](docs/flasher-windows.md)

**Interaction mode in 0.8**　Use the 0.8 Bridge and `desk@agent-desk` 0.8.0 or later. The v0.7.0 bundle above contains an older Bridge and compatible firmware. [Build the Bridge](docs/bridge-windows.md#从源码打包) or use the matching ZIP. [Upgrade steps](docs/bridge-windows.md#从旧版本升级)

**Running from a fresh clone on Windows**　If the display already has the firmware you need, follow the [source bridge setup](docs/claude-code-live.md#从源码运行桥接). To update the display, [build the Agent Desk firmware](docs/claude-code-live.md#构建设备固件). The checked-in `firmware/app.bin` belongs to the original Agent Buddy.

## Read the display

- **Select a session.** Each page shows up to three session cards. Multiple sessions in the same project get separate cards. Tap a card to switch the main panel, then swipe across the cards or use the header arrows to change pages. The bridge retains up to 30 session records.
- **Follow progress.** The main panel shows the project, elapsed time and current state. On a quiet turn the Bridge checks whether the original Claude process is still running.
- **Review a request.** Tap **审批** or **回答**. Tool history, changed files and worker views remain available with legacy data and simulator examples.
- **Hide offline sessions.** Use the header filter to show online sessions only. Switch back to all sessions to see offline records and their last observed durations.
- **Hear session alerts.** With power disconnected, plug a compatible 8 Ω, 2 W two-pin passive speaker into `Speak`. Open **设置 → 声音** to preview the Codex and Claude chimes for requests, errors and completed turns. Volume starts at 25% and away mode mutes alerts by default. [Speaker setup](docs/使用手册.md#声音提醒)

## Using the Claude Code CLI

Swipe left or right on the main panel to cycle through sessions across pages. Swiping the bottom row changes pages while keeping the current session selected. Claude Code and Codex share the list. A four-character suffix distinguishes Claude terminals with the same name. Tap a running, waiting, or error count to cycle through matching sessions.

| Tool approval | Question |
| --- | --- |
| ![Review one request](simulator/docs/claude-approval.png) | ![Answer on the device](simulator/docs/claude-question.png) |
| **Away** | **While you were away** |
| ![Elapsed time and live counts](simulator/docs/desk-away.png) | ![Review grouped by terminal](simulator/docs/desk-review.png) |

Use `--claude-history` to enable local usage estimates. Tap **上下文** to see usage history. The default reference window is `1m` tokens and can be switched to `200k`. A percentage reported by Claude’s status line takes priority.

**设置 → 街景** changes with local time. [Morning, noon, afternoon and night](docs/使用手册.md#会话街景) start at 06:00, 11:00, 14:00 and 18:00. Each window shows the session name or, if unnamed, the project. Tap a lit window to switch sessions.

Select **设置 → 离席** to start a manual absence and **我回来了** to review it. For automatic detection, calibrate an LD2450 in **设置 → 雷达**. After a confirmed occupant leaves, a tracked exit takes about 5 seconds and a sustained loss of the target takes about 15 seconds. Returning to the seat opens the review. An empty seat at startup or a disconnected sensor cannot start an absence. **设置 → 回顾** reopens the review until you tap **完成**.

When usage statistics are enabled, tap **今日用量** or **TODAY** on the dashboard to open the 7-day or 30-day usage chart.

On a USB device with touch replies, **审批** and **回答** open the current request. **待处理** opens the queue. Use the original terminal for free text, unsupported requests and Codex approvals. [Claude Code setup and interaction](docs/claude-code-live.md#claude-code-待处理)

## Start the portable Windows bridge

You need a Windows x64 computer, a USB data cable, and a JC4827W543C running **Agent Desk firmware**. Use your existing Codex or Claude Code installation on the computer. [Device setup](docs/claude-code-live.md#jc4827w543c-真机)

1. Download and fully extract `agent-desk-bridge-windows-x64.zip`. Keep `AgentDeskBridge.exe`, `_internal/`, and the bundled `AgentDeskHook.exe` together. Older packages may only include the bridge and runtime. [Download the bridge](https://github.com/JorgeZY/agent-buddy-esp32/releases)
2. Connect the device over USB and double-click `AgentDeskBridge.exe`. The bridge selects a single recognized ESP USB serial device automatically. If it shows a list, select the port or enter `R` to rescan.
3. Install or update the user-scoped `desk@agent-desk` plugin. The Bridge checks for the installed plugin, backs up existing settings and removes only its legacy Claude hooks. Restart Claude Code and check `/desk:device`.
4. Keep the bridge window open. `Agent Desk USB connected on COM…` confirms that the device answered the bridge. Press `Ctrl+C` to exit.

To select a port explicitly, replace `COM5` with the port shown in Windows Device Manager.

```powershell
.\AgentDeskBridge.exe --serial-port COM5
```

## Hooks and data flow

```mermaid
flowchart LR
    Claude["Claude Code sessions"] --> Plugin["desk plugin"]
    Plugin -->|Signed loopback HTTP| Bridge["Agent Desk Bridge"]
    Approval["Codex approval events"] --> Hook["Codex hooks"]
    Hook -->|Local HTTP| Bridge
    Logs["Local Codex session logs"] --> Bridge
    Bridge -->|USB serial| Device["JC4827W543C"]
    Bridge -->|JSON snapshot| Sim["Desktop simulator"]
```

The Claude Code plugin owns all hooks. Existing status lines, permissions, third-party hooks and Codex settings survive migration. Only touch approvals and questions wait for a device decision. If the Bridge is offline, Claude handles them locally.

The default mode tracks sessions without collecting tool history, worker activity or compaction events. Use `--claude-history` to enable local transcript statistics and `--codex-auto` for optional Codex tracking. The portable Bridge writes `%LOCALAPPDATA%\AgentDesk\desk-live.json`. [Data scope](docs/claude-code-live.md#数据与范围)

## Troubleshooting

| Symptom | What to check |
| --- | --- |
| The serial port is missing or unavailable | Check the USB data cable, Device Manager, and the device firmware. Close any previous bridge or serial monitor using that port. |
| The bridge reports that its port is in use | Close the other Agent Desk bridge listening on local port `47824`. |
| Connected with no sessions visible | Switch the filter to all sessions, use `/hooks` in the client to check registration, then start a new turn. |
| Check session updates separately from USB connectivity | In PowerShell, use `Invoke-RestMethod` with `http://127.0.0.1:47824/status` and `http://127.0.0.1:47824/device`. |

See the [user manual](docs/使用手册.md) for more status details and troubleshooting.

## Repository layout

| Path | Contents |
| --- | --- |
| [`simulator/`](simulator/README.md) | Shared LVGL interface, session model, pixel animations, fonts, and desktop simulator |
| [`agent_desk_device/`](agent_desk_device/) | Agent Desk display, touch, and USB serial receiver for the device |
| [`bridge/`](bridge/) | Portable entry point in `desk_app.py`, state aggregation in `desk_bridge.py`, and client integration in `desk_hook.py` and `codex_desk.py` |
| [`tools/`](tools/) | Windows development setup and scripts to build the bridge package and device firmware |
| [`case/`](case/) | Printable JC4827W543C enclosures and fit gauges |
| [`agent_buddy/`](agent_buddy/) and [`firmware/`](firmware/) | Original Agent Buddy firmware source and binaries |

The optional [Quiet Desk V3.1 enclosure](case/jc4827-desk-v3.1/README.zh-CN.md) includes STL and STEP files, a PCB hole gauge, and a USB-C fit gauge. [Feature roadmap](docs/agent-desk-roadmap.md)

## Credits and license

Agent Desk builds on bruc3van's Agent Buddy project. This repository retains the original implementation alongside the extensions for the multi-session Agent Desk display. [Upstream project](https://github.com/bruc3van/agent-buddy-esp32) · [Reference commit `4617769`](https://github.com/bruc3van/agent-buddy-esp32/commit/461776971332713a48ac3b3c45f5f63cd35d6f75)

| Path | Reuse |
| --- | --- |
| `agent_buddy/`, `firmware/` | Original firmware source and binaries from the reference commit. Root `setup.cmd` and `setup.sh` still serve that firmware. |
| `bridge/agent_bridge.py`, `bridge/buddy.py` | Original computer-side bridge and management tools. The portable bridge uses `desk_bridge.py`, and the USB device runs the firmware built from `agent_desk_device/`. |
| `case/model.py`, `case/stl/` | Original enclosure. The Snap V2 and Quiet Desk V3 `base_model.py` files reuse upstream modeling code. Quiet Desk V3.1 iterates on the V3 design. |
| `docs/images/`, `promo/`, `tools/touch_test/` | Reference assets, promo sources, and the touch test. The README preview was rendered by the Agent Desk simulator. |
| `simulator/`, `agent_desk_device/`, `bridge/desk_*.py` | Agent Desk extensions for the shared LVGL interface, device receiver, and multi-session bridge. The device build reuses the Arduino board configuration in the original `firmware/manifest.json`. |

The upstream copyright notice is retained. The fonts and Windows bridge dependencies carry their respective licenses. [MIT license](LICENSE) · [Font license](simulator/fonts/OFL.txt) · [Bridge dependency licenses](bridge/licenses/)
