# Agent Desk

[中文](README.md) · English

Agent Desk is a small desk display for Codex and Claude Code. A local Windows bridge tracks sessions and sends their status over USB to a **JC4827W543C**. The device and the desktop simulator share a **480×272 LVGL interface**.

![Agent Desk desktop simulator preview](simulator/docs/preview.png)

**Windows USB flasher**　[Download the standalone EXE](https://github.com/JorgeZY/agent-buddy-esp32/releases/download/windows-v0.5.0/AgentDeskFlasher.exe) or [get the x64 bundle with firmware and bridge](https://github.com/JorgeZY/agent-buddy-esp32/releases/download/windows-v0.5.0/agent-desk-jc4827w543c-windows-x64.zip). Extract the bundle before launching `AgentDeskFlasher.exe`. Use **选择固件** to open an ESP32-S3 BIN or an Agent Desk release ZIP, or use the embedded v0.3.0 images. Save custom address maps as portable ZIPs or reusable JSON files. Select the port, click **检测设备** and review the plan before flashing. [Screenshots, backup and recovery](docs/flasher-windows.md)

**Bridge update for existing displays**　[Download the Windows x64 bridge v0.5.0](https://github.com/JorgeZY/agent-buddy-esp32/releases/download/windows-v0.5.0/agent-desk-bridge-windows-x64.zip). Claude status updates run in the background. USB updates continue when the snapshot file is locked. Close the old bridge and replace the entire `agent-desk-bridge` folder. If you use Claude Code, run `.\AgentDeskBridge.exe --install-claude-hooks` in the new folder and restart Claude Code, even if the path is unchanged. Displays running v0.3.0 need no firmware update. [Upgrade and troubleshooting](docs/bridge-windows.md#主要使用-claude-code-cli)

**Running from a fresh clone on Windows**　If the display already has the firmware you need, follow the [source bridge setup](docs/claude-code-live.md#从源码运行桥接). To update the display, [build the Agent Desk firmware](docs/claude-code-live.md#构建设备固件). The checked-in `firmware/app.bin` belongs to the original Agent Buddy.

## Read the display

- **Select a session.** Each page shows up to three session cards. Multiple sessions in the same project get separate cards. Tap a card to switch the main panel, then swipe across the cards or use the header arrows to change pages. The bridge retains up to 30 session records.
- **Follow progress.** The main panel shows the session name, elapsed time for the current turn, and current action. Unnamed sessions show their directory name. Pixel characters change with the client and state. A completed turn marks the end of the current reply. The timer freezes when the session stops sending updates for an extended period.
- **Inspect tool calls.** Tap the details link. The updated bridge retains the five most recent Claude Code tool calls for the current turn. A new turn clears the list.
- **Hide offline sessions.** Use the header filter to show online sessions only. Switch back to all sessions to see offline records and their last observed durations.

## Using the Claude Code CLI

Swipe left or right on the main panel to cycle through sessions across pages. Swiping the bottom row changes pages while keeping the current session selected. Claude Code and Codex share the list. A four-character suffix distinguishes Claude terminals with the same name. Tap a running, waiting, or error count to cycle through matching sessions.

| Current session | Context and compaction |
| --- | --- |
| ![Claude dashboard](simulator/docs/claude-dashboard.png) | ![Recent context percentages](simulator/docs/claude-usage.png) |
| **Pixel team** | **Session skyline** |
| ![Agent tools and return states](simulator/docs/claude-squad.png) | ![Claude and Codex windows](simulator/docs/session-night.png) |
| **Away** | **While you were away** |
| ![Elapsed time and live counts](simulator/docs/desk-away.png) | ![Review grouped by terminal](simulator/docs/desk-review.png) |

Tap the character marked **小队** to inspect up to eight Claude subagents. **上下文** shows the CLI's context percentage and changes across compaction. Open **设置 → 夜景** and tap a lit window to select its terminal. Choose **设置 → 离席** before stepping away. Tap **我回来了** to review pending requests, unresolved errors and completed turns. Selecting a row never approves a request. **设置 → 回顾** reopens the review until you tap **完成**.

| Tool results and durations | Files written this turn |
| --- | --- |
| ![Results matched to tool calls](simulator/docs/claude-tools.png) | ![Recent file writes](simulator/docs/claude-files.png) |

Tap **详情** or **工具记录** to see tool results and any reported durations. **改动文件** shows up to five distinct paths from successful Claude Code writes this turn. When one session is visible, use the shortcut at the lower left. Tap **今日用量** or **TODAY** on the dashboard to open the 7-day or 30-day usage chart.

On a USB device with touch replies, **审批** and **回答** open the current request. **待处理** opens the queue. Use the original terminal for free text, unsupported requests and Codex approvals. [Claude Code setup and interaction](docs/claude-code-live.md#claude-code-待处理)

## Start the portable Windows bridge

You need a Windows x64 computer, a USB data cable, and a JC4827W543C running **Agent Desk firmware**. Use your existing Codex or Claude Code installation on the computer. [Device setup](docs/claude-code-live.md#jc4827w543c-真机)

1. Download and fully extract `agent-desk-bridge-windows-x64.zip`. Keep `AgentDeskBridge.exe`, `_internal/`, and the bundled `AgentDeskHook.exe` together. Older packages may only include the bridge and runtime. [Download the bridge](https://github.com/JorgeZY/agent-buddy-esp32/releases)
2. Connect the device over USB and double-click `AgentDeskBridge.exe`. The bridge selects a single recognized ESP USB serial device automatically. If it shows a list, select the port or enter `R` to rescan.
3. Enter `y` when prompted to install or refresh the user hooks. Setup adds a context percentage if Claude has no configured status line. Existing status lines are preserved. [Forward context from a custom status line](docs/claude-code-live.md#上下文状态栏) Restart Claude Code, then open a session in any project to send events. To see Codex approval prompts, review and trust the hooks in desktop **Settings → Hooks** or CLI `/hooks`.
4. Keep the bridge window open. `Agent Desk USB connected on COM…` confirms that the device answered the bridge. Press `Ctrl+C` to exit.

To select a port explicitly, run the command below from the extracted folder and replace `COM5` with the port shown in Windows Device Manager. On first use, you can run `--install-user-hooks` separately to register the hooks. Changing COM ports only requires a bridge restart. [Portable bridge guide](docs/bridge-windows.md)

```powershell
.\AgentDeskBridge.exe --serial-port COM5
```

## Hooks and data flow

```mermaid
flowchart LR
    Claude["Claude Code session events"] --> Native["AgentDeskHook.exe"]
    Native -->|Local named pipe| Bridge["Agent Desk bridge"]
    Approval["Codex approval events"] --> Hook["Codex hooks"]
    Hook -->|Local HTTP| Bridge
    Logs["Local Codex session logs"] --> Bridge
    Bridge -->|USB serial| Device["JC4827W543C"]
    Bridge -->|JSON snapshot| Sim["Desktop simulator"]
```

Claude Code hooks are merged into `~/.claude/settings.json`. Codex approval hooks are merged into `~/.codex/hooks.json`. Setup preserves other hooks and creates a `*.agent-desk.bak` backup the first time it changes an existing file. The user-level setup covers that user's local projects. Hooks store the executable's absolute path, so register them again if you move the extracted folder. [Hook configuration](docs/claude-code-live.md#windows-首次接入)

The Windows native client reports Claude status in the background. Only supported tool approvals and multiple-choice questions wait for a response. When the bridge is offline, the client exits immediately. After upgrading, run `.\AgentDeskBridge.exe --install-claude-hooks` and restart Claude Code.

Regular Codex activity comes from local session logs. Codex hooks and the Python fallback use `127.0.0.1:47824`. The bridge uses hashed session identifiers, reads session names from locally saved titles, and limits and redacts tool-call previews. The portable bridge writes its snapshot to `%LOCALAPPDATA%\AgentDesk\desk-live.json` by default. [Snapshot fields and redaction](docs/claude-code-live.md#数据与范围)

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
