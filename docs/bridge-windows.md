# Windows Agent Desk 桥接包

这个 Windows x64 便携包自带 Python 运行环境，把本机 Codex 和 Claude Code 会话状态通过 USB 发送到 JC4827W543C。请先准备已刷入 Agent Desk 固件的设备、USB 数据线，以及平时使用的 Codex 或 Claude Code。桌面预览见[模拟器文档](../simulator/README.md)，设备固件见[真机接入说明](claude-code-live.md#jc4827w543c-真机)。

## 首次启动

1. 将 `agent-desk-bridge-windows-x64.zip` 完整解压到日常使用的目录。`AgentDeskBridge.exe` 和 `_internal/` 须放在一起。
2. 接上设备，双击 `AgentDeskBridge.exe`。仅发现一个可识别的 ESP USB 串口设备时会自动选择该端口。其他情况下，可以在列表中选择端口，输入 `R` 重新扫描，或输入 `0` 仅启动本机桥接。
3. 如果当前用户的钩子尚未配置，窗口会提示安装。输入 `y` 安装，然后重启 Claude Code 以加载钩子。要显示 Codex 的审批提示，请在桌面版 **Settings → Hooks** 或 CLI 的 `/hooks` 中审阅并信任钩子。
4. 保持桥接窗口打开，然后照常使用 Codex 或 Claude Code。审批和提问在发出请求的窗口处理。需要退出桥接时按 `Ctrl+C`。

钩子引用解压目录里的程序。移动目录后，在新位置重新安装钩子。可以在解压目录打开 PowerShell，用 `--install-user-hooks` 安装钩子后退出，用 `--serial-port` 指定端口并直接启动。

```powershell
.\AgentDeskBridge.exe --install-user-hooks
.\AgentDeskBridge.exe --serial-port COM3
```

将 `COM3` 换成实际端口。会话快照默认写入 `%LOCALAPPDATA%\AgentDesk\desk-live.json`。

## 排查连接

- **串口不可用**。在 Windows 设备管理器查看端口，检查 USB 数据线，并关闭占用该串口的其他程序。
- **桥接无法启动**。确认整个 ZIP 已解压，并关闭占用 `47824` 端口的其他 Agent Desk 桥接进程。
- **会话或审批提示未显示**。启动桥接后触发一个新事件。Claude Code 用 `/hooks` 检查用户钩子，Codex 用 **Settings → Hooks** 或 `/hooks` 检查审批钩子的信任状态。

桥接运行后，可以在 PowerShell 中查看会话快照和设备回报。

```powershell
Invoke-RestMethod http://127.0.0.1:47824/status
Invoke-RestMethod http://127.0.0.1:47824/device
```

## 从源码打包

在仓库根目录运行[打包脚本](../tools/build-agent-desk-bridge.ps1)。

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\build-agent-desk-bridge.ps1
```
