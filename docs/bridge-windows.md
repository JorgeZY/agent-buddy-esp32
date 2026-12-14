# Windows Agent Desk 桥接包

这个 Windows x64 便携包自带 Python 运行环境，把本机 Codex 和 Claude Code 会话状态通过 USB 发送到 JC4827W543C。请先准备已刷入 Agent Desk 固件的设备、USB 数据线，以及平时使用的 Codex 或 Claude Code。桌面预览见[模拟器文档](../simulator/README.md)，设备固件见[真机接入说明](claude-code-live.md#jc4827w543c-真机)。

## 首次启动

1. 将 `agent-desk-bridge-windows-x64.zip` 完整解压到日常使用的目录。`AgentDeskBridge.exe` 和 `_internal/` 须放在一起。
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

- 在主卡上左右滑动切换会话，在底部卡片区滑动翻页。Claude Code 与 Codex 共用会话列表。
- 点「详情」查看本轮最近五次工具调用、已确认的执行结果和可用的耗时。点「改动文件」查看最近五个成功写入的路径。新一轮开始后清空这两份记录。
- 看到「小队」时，点角色选择子代理查看工具。右上角「上下文」来自 Claude 的状态栏。首次注册或升级时会添加子代理钩子，没有状态栏才会添加上下文显示。已有自定义状态栏时可[单独转发百分比](claude-code-live.md#上下文状态栏)。
- 「设置 → 夜景」可点亮窗切换会话。「设置 → 离席」手动开始记录，回来点「我回来了」看回顾。「今日用量」或「TODAY」仍可查看两种客户端的历史统计。
- 支持交互的固件可从「审批」「回答」或「待处理」进入请求。先核对会话和完整内容，再决定是否允许一次。超时、断开或选择「交给电脑」时，回到原终端继续。

旧版固件仍可读取状态。像素小队、上下文、夜景和离席回顾需要配套的新固件。更新桥接包不会自动烧录设备。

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

默认输出到 `output`。给脚本加 `-OutputSubfolder claude-code` 可将便携版输出到 `output\claude-code`，与原有版本分开存放。
