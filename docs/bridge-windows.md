# Windows Agent Desk 桥接包

0.8 默认开启 Claude Code 交互模式。安装一次用户级 `desk@agent-desk` 插件，所有项目都能显示主会话、收到审批和选择题。只用本地交互，无需配对小镇，也无需安装 Python。小镇的原会话唤醒、预览和发送仍需单独授权，见 [TeamHub 个人 API 与问答](team-hub.md)。

## 首次启动

1. 准备 Node.js 20+、支持插件 Hook 的 Claude Code 和完整解压的 Windows x64 桥接包。保留 `_internal`。不要在 ZIP 内直接运行。
2. 在终端执行以下命令。使用离线市场包时先解压到固定目录，将首行的网址换成该目录的绝对路径。

```powershell
claude plugin marketplace add https://github.com/JorgeZY/agent-desk-team-hub.git
claude plugin install desk@agent-desk --scope user
claude plugin list
```

3. 确认列表中的插件为 0.8.0 或更新版本并已启用。用 USB 数据线接上设备，双击 `AgentDeskBridge.exe`。只有一个可识别的 ESP 串口时自动连接。也可选串口、输入 `R` 重新扫描，或输入 `0` 只运行本机服务。
4. 重启 Claude Code。在任意项目执行 `/desk:device`。确认 `session_mode` 为 `interaction`，支持触屏审批的设备还会显示 `touch_approvals: true`。退出 Bridge 用 `Ctrl+C`。

指定串口直接启动可使用下面的命令。

```powershell
.\AgentDeskBridge.exe --serial-port COM3
```

将 `COM3` 换成实际端口。会话快照默认写入 `%LOCALAPPDATA%\AgentDesk\desk-live.json`。

## 主要使用 Claude Code CLI

### 从旧版本升级

1. 保存工作并关闭旧版 Bridge。用完整的新目录替换旧目录。已运行 0.7.0 固件的设备无需重刷，配对记录和原会话绑定可继续使用。
2. 已有市场的用户执行以下命令。离线市场请先把新市场包解压覆盖原市场目录。若此前只装过 Bridge，按上面的首次安装步骤添加用户级插件。

```powershell
claude plugin marketplace update agent-desk
claude plugin update desk@agent-desk --scope user
claude plugin list
```

3. 运行新 Bridge。它会检查当前 `CLAUDE_CONFIG_DIR`（默认 `~/.claude`）中已启用的用户级插件、安装记录及 Hook 文件。校验通过后自动清理 Agent Desk 旧版 Python、便携版和原生 EXE 的注册。清理前按原始字节备份到同目录的 `settings.json.agent-desk-pre-plugin.bak`，重名时加数字后缀。控制台显示清理数量与备份位置。已清理的配置不会重复写入。
4. **重启已有 Claude Code 会话**，让旧进程卸载原全局 Hooks。在 `/hooks` 确认来源为 desk 插件。无需在每个项目配置，之后移动 Bridge 也无需重装 Claude Hooks。

**升级顺序和恢复。** 若先启动 Bridge，插件缺失、停用、版本过旧、只装在某个项目或临时用 `--plugin-dir` 加载时，旧配置会保留。安装用户级插件后，Bridge 收到插件的新会话事件会再次检查，也可重启 Bridge。只检查并执行迁移可运行 `.\AgentDeskBridge.exe --migrate-claude-hooks`。配置损坏、设置冲突或被锁定时先解决占用再试。迁移保留个人命令、`statusLine`、权限、第三方 Hooks 和 Codex 配置。回退请先关闭 Bridge，在备份中找回旧 Agent Desk 条目，并停用新版插件的本地交互，避免覆盖后来的个人修改。备份可能包含隐私信息，请留在本机。

### 默认行为

- 保留主会话、项目名、处理状态、审批和多选题。只有设备能完整显示的请求才允许触屏答复。电脑已处理、USB 断开、等待 25 秒或交给电脑时，继续使用 Claude 自身的权限流程。
- 默认不展示逐工具历史、文件变化、子代理和压缩过程，不扫描 Claude 会话日志。需要本地会话名称、用量统计和上下文估算时，加 `--claude-history`。需要原有 Codex 日志接入时显式加 `--codex-auto`，两项均不会注册 Hooks。
- 需要保留团队协作、关闭插件本地会话上报与审批时，在启动 Claude Code 前设置 `$env:AGENT_DESK_SESSION = 'off'`。清除该变量后重新启动 Claude Code 即可恢复。这个开关独立于 `/desk:control on` 的原会话触屏授权。
- 自定义端口须在 Bridge 使用 `--port`，并在启动 Claude Code 前将 `AGENT_DESK_PORT` 设置为同一个端口。默认只监听 `127.0.0.1:47824`。
- 「设置 → 街景」按同步的本地时间显示早上、中午、下午和夜晚的街道。亮窗下方优先显示会话名，点亮窗切换会话。「设置 → 离席」手动开始记录，回来点「我回来了」看回顾。使用 LD2450 时还可在「设置 → 雷达」标定座位，自动离席后回座会打开回顾。
- 支持交互的固件可从「审批」「回答」或「待处理」进入请求。先核对会话和完整内容，再决定是否允许一次。超时、断开或选择「交给电脑」时，回到原终端继续。

升级桥接包不会自动烧录设备。

## 保留自己的 statusline.js

**查看估算进度无需修改脚本。** 使用 `--claude-history` 启动 Bridge。发起一轮对话后，主卡可按最近一次请求的输入量（含缓存读写）估算已用比例。首次发现日志通常要几秒。

点进度条可在 `1m`（默认）和 `200k` 间切换。例如，`70.2k` 分别显示为 `7%` 和 `35%`。设备会记住选择，只用于 Claude 日志估算。下方趋势图按最近最多 12 次采样的峰值缩放。没有保存会话日志时，可使用下面的状态栏方式。

**要与 Claude 状态栏的百分比保持一致时**，把随包的 `agent-desk-context.cjs` 复制到 `statusline.js` 同一目录。安装器不改已有的自定义 `statusLine`，也不会在空配置中新增状态栏程序。保留原来的标准输入读取和输出，假设 `data` 是已经解析的完整 JSON 对象。

**CommonJS** 在 `JSON.parse` 后添加一行。

```js
require('./agent-desk-context.cjs')(data)
```

**ES 模块** 在文件顶部导入，在拿到 `data` 后调用。

```js
import reportContext from './agent-desk-context.cjs'
// 原有代码读取并解析 data
reportContext(data)
```

两种写法选一种即可。脚本如果调用 `process.exit()`，请改成自然退出，或在异步函数内先等待上报完成。自定义桥接端口可作为第二个参数传入。该文件仅向本机 `127.0.0.1:47824/context` 发送匿名会话标识和已用百分比，不读标准输入、不输出文字。未获得百分比或桥接未运行时会静默跳过，超时为 150 毫秒。

在同一台电脑启动桥接并启用 desk 插件。上报本身不会创建会话。重启 Claude Code 并发起一轮对话后，点会话右上角「上下文」检查采样。

## 排查连接

长任务没有工具消息时，Bridge 在默认 120 秒的事件期限后检查原会话进程，仍在运行则续期。收到明确的会话结束事件会立即离线。若出现「暂无在线会话」，先切回「全部」，核对 CLI 与 Bridge 使用的用户目录和端口。

出现问题后，在关闭桥接前打开 [本机诊断](http://127.0.0.1:47824/diagnostics)，或在 PowerShell 执行以下命令。诊断只在内存保留最近 24 条状态变化和异常，包含相对时间、来源、状态和原因，不包含项目、路径、会话 ID、命令或聊天正文。使用自定义端口时替换 `47824`。

```powershell
Invoke-RestMethod http://127.0.0.1:47824/diagnostics | ConvertTo-Json -Depth 5
```

| 诊断项 | 含义 |
| --- | --- |
| `online` | 桥接当前判断在线的会话数 |
| `claude_mode` / `claude_plugin` | 本地交互模式 / 已识别启用的用户级新版插件 |
| `claude_history` | 是否启用了 Claude 日志扫描 |
| `native_hooks` | 旧版 Windows 兼容通道是否就绪，不能据此判断插件安装情况 |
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
- **会话或审批提示未显示**。在 Claude Code 运行 `/hooks` 检查插件来源，运行 `/desk:device` 检查端口和设备能力。核对 `AGENT_DESK_SESSION` 未设为 `off`。工作区信任、组织策略、Claude 自身权限及设备能力仍然生效。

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
