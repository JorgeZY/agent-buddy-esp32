# Windows Agent Desk 桥接包 v0.5.0

这个 Windows x64 便携包自带 Python 运行环境，把本机 Codex 和 Claude Code 会话状态通过 USB 发送到 JC4827W543C。请先准备已刷入 Agent Desk 固件的设备、USB 数据线，以及平时使用的 Codex 或 Claude Code。桌面预览见[模拟器文档](../simulator/README.md)，设备固件见[真机接入说明](claude-code-live.md#jc4827w543c-真机)。

## 首次启动

1. 将 `agent-desk-bridge-windows-x64.zip` 完整解压到日常使用的目录。将 `AgentDeskBridge.exe`、`AgentDeskHook.exe` 和 `_internal/` 放在一起。
2. 接上设备，双击 `AgentDeskBridge.exe`。仅发现一个可识别的 ESP USB 串口设备时会自动选择该端口。其他情况下，可以在列表中选择端口，输入 `R` 重新扫描，或输入 `0` 仅启动本机桥接。
3. 如果当前用户的钩子尚未配置，窗口会提示安装。输入 `y` 安装，然后重启 Claude Code 以加载钩子。要显示 Codex 的审批提示，请在桌面版 **Settings → Hooks** 或 CLI 的 `/hooks` 中审阅并信任钩子。
4. 保持桥接窗口打开，然后照常使用 Codex 或 Claude Code。需要退出桥接时按 `Ctrl+C`。

钩子引用解压目录里的程序。移动目录后，在新位置重新安装钩子。可以在解压目录打开 PowerShell，用 `--install-user-hooks` 安装钩子后退出，用 `--serial-port` 指定端口并直接启动。

```powershell
.\AgentDeskBridge.exe --install-user-hooks
.\AgentDeskBridge.exe --serial-port COM3
```

将 `COM3` 换成实际端口。会话快照默认写入 `%LOCALAPPDATA%\AgentDesk\desk-live.json`。

## 主要使用 Claude Code CLI

如果只需要配置 Claude Code，执行 `.\AgentDeskBridge.exe --install-claude-hooks`，然后重启 Claude Code。用户级钩子覆盖所有项目，无需逐个配置。启动桥接后，直接在日常终端运行 `claude`。

**从旧版升级时，即使路径不变，也要重新注册一次。** 退出旧桥接，替换整个 `agent-desk-bridge` 文件夹，再在新文件夹里执行上面的命令。如果同时移动了 Codex 用的桥接程序，请改用 `--install-user-hooks` 更新两边的路径。屏幕已运行 v0.3.0 固件时无需重刷。

`AgentDeskHook.exe` 由 Claude 自动启动。普通状态在后台上报，只有支持的工具审批和选择题会等待屏幕操作。关闭桥接后，客户端会跳过上报，审批和问答交回终端。再次启动桥接后，下一个事件会自动接入。请将新版桥接和原生程序配套使用。

- 在主卡上左右滑动切换会话，在底部卡片区滑动翻页。Claude Code 与 Codex 共用会话列表。
- 点「详情」查看本轮最近五次工具调用、已确认的执行结果和可用的耗时。点「改动文件」查看最近五个成功写入的路径。新一轮开始后清空这两份记录。
- 看到「小队」时，点角色选择子代理查看工具。右上角「上下文」来自 Claude 的状态栏。首次注册或升级时会添加子代理钩子，没有状态栏才会添加上下文显示。已有自定义状态栏时可[单独转发百分比](claude-code-live.md#上下文状态栏)。
- 「设置 → 夜景」可点亮窗切换会话。「设置 → 离席」手动开始记录，回来点「我回来了」看回顾。「今日用量」或「TODAY」仍可查看两种客户端的历史统计。
- 支持交互的固件可从「审批」「回答」或「待处理」进入请求。先核对会话和完整内容，再决定是否允许一次。超时、断开或选择「交给电脑」时，回到原终端继续。

旧版固件仍可读取状态。像素小队、上下文、夜景和离席回顾需要配套的新固件。更新桥接包不会自动烧录设备。

## 排查连接

执行工具时若出现「暂无在线会话」，先切回「全部」查看离线卡片。普通事件默认等 120 秒，尚未完成的 Claude 工具从开始起默认等 15 分钟。遇到无法显示的命令预览，卡片仍会显示工具名。屏幕报告数据过期时，桥接会先恢复基本状态，再恢复详情。审批内容必须完整显示，否则回到终端处理。[查看模拟器复现截图](claude-code-live.md#工具执行时的会话连接)

出现问题后，在关闭桥接前打开 [本机诊断](http://127.0.0.1:47824/diagnostics)，或在 PowerShell 执行以下命令。诊断只在内存保留最近 24 条状态变化和异常，包含相对时间、来源、状态和原因，不包含项目、路径、会话 ID、命令或聊天正文。使用自定义端口时替换 `47824`。

```powershell
Invoke-RestMethod http://127.0.0.1:47824/diagnostics | ConvertTo-Json -Depth 5
```

| 诊断项 | 含义 |
| --- | --- |
| `online` | 桥接当前判断在线的会话数 |
| `native_hooks` | 本机 Claude 原生钩子接收通道是否就绪。没有此项时，请确认已启动配套的新版桥接。 |
| `session_end` / `event_timeout` | 终端报告结束 / 事件超时 |
| `old_turn_ignored` | 忽略了已被新一轮取代的旧结束事件 |
| `preview_omitted` | 跳过了无法安全显示的预览 |
| `snapshot.write_failed` / `snapshot.write_errors` | 最近一次快照写入是否失败 / 本次启动后写入失败的快照数 |
| `usb.live` / `usb.report_received` | 屏幕是否收到了有效状态 / 近 3 秒内是否收到设备回报 |
| `usb.filter` | `online` 表示「仅在线」，`all` 表示「全部」，`null` 表示未收到筛选状态 |
| `usb.recoveries` / `usb.io_errors` | 本次启动后进入精简状态重发的次数 / 已连接串口的读写异常次数 |

只有桥接监听本机且使用 USB 时才有设备回报。诊断显示 `online` 大于零、`usb.live` 为 false 时，请先检查 USB 数据线和端口。只分享上述诊断结果即可，完整会话快照可能含有命令和文件路径。

- **串口不可用**。在 Windows 设备管理器查看端口，检查 USB 数据线，并关闭占用该串口的其他程序。
- **桥接无法启动**。确认整个 ZIP 已解压，并关闭占用 `47824` 端口的其他 Agent Desk 桥接进程。
- **快照写入失败（WinError 5）**。桥接会保留上次写好的 `desk-live.json`，继续处理事件、更新 `/status` 并发送 USB 状态。关闭占用文件的程序，或检查快照目录的写入权限。恢复后桥接会自动写入最新状态，无需重启。
- **会话或审批提示未显示**。启动桥接后触发一个新事件。Claude Code 用 `/hooks` 检查用户钩子，Codex 用 **Settings → Hooks** 或 `/hooks` 检查审批钩子的信任状态。

桥接运行后，可以在 PowerShell 中查看会话快照和设备回报。

```powershell
Invoke-RestMethod http://127.0.0.1:47824/status
Invoke-RestMethod http://127.0.0.1:47824/device
```

## 从源码打包

在仓库根目录先运行一次 `tools\setup-dev.ps1` 准备 LLVM-MinGW，再运行[打包脚本](../tools/build-agent-desk-bridge.ps1)。脚本会同时编译 `AgentDeskHook.exe`。

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\build-agent-desk-bridge.ps1
```

默认输出到 `output`。给脚本加 `-OutputSubfolder claude-code` 可将便携版输出到 `output\claude-code`，与原有版本分开存放。
