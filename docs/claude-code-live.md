# Codex 和 Claude Code 实时状态接入

多个 Codex 和 Claude Code 会话的状态可显示在 LVGL 桌面预览和 JC4827W543C 上。

```text
本机 Codex 会话 ──── codex_desk.py ─┐
Codex / Claude 钩子 ─ desk_hook.py ─┴─ desk_bridge.py (127.0.0.1:47824)
                                        ├─ bridge/state/desk-live.json → 桌面预览
                                        └─ USB 串口 → JC4827W543C
```

屏幕显示 CLI 会话状态。权限确认和交互仍在发出请求的终端完成。

## Windows 首次接入

按照 [Windows 开发环境](windows-dev.md) 安装桥接依赖，然后在仓库根目录执行。通常只需合并一次当前 Windows 用户的钩子配置。

```powershell
.\start-agent-desk-usb.cmd --install-user-hooks
```

安装命令把 Claude Code 的状态钩子合并到 `~/.claude/settings.json`，把 Codex 的审批钩子合并到 `~/.codex/hooks.json`。如有自定义用户目录，则使用 `CLAUDE_CONFIG_DIR` 和 `CODEX_HOME`。已有配置在首次修改前备份为同目录的 `*.agent-desk.bak`。[Claude Code 用户设置](https://code.claude.com/docs/en/settings#settings-files-and-who-they-affect) [Codex 钩子位置](https://learn.chatgpt.com/docs/hooks#where-codex-looks-for-hooks)

## JC4827W543C 真机

用 USB 数据线接上已刷入 Agent Desk 固件的 JC4827W543C，然后启动 USB 桥接。下方以 `COM3` 为例，请指定 Windows 设备管理器显示的实际端口。

```powershell
.\start-agent-desk-usb.cmd --serial-port COM3
```

终端出现 `Agent Desk USB connected on COM3` 后，同一台电脑上的项目可以正常使用 Codex 或运行 `claude`。新事件会更新会话卡。如果使用非默认的 HTTP 端口，安装钩子和启动桥接时传入同一个 `--port`。USB 数据停止更新 10 秒后，屏幕切回离线。

### 构建设备固件

先构建一次模拟器以下载 LVGL 与 cJSON。设备构建使用 Arduino ESP32 3.3.12 和 `GFX Library for Arduino` 1.6.9。可以用 `-ArduinoCli` 指定已装好这些依赖的 `arduino-cli` 可执行文件，默认使用项目工具链 `.tools/arduino/bin/arduino-cli.exe`。

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\build-agent-desk-device.ps1
```

脚本将 Agent Desk 固件编译到 `.tools/arduino/desk-binaries/`。仓库 `firmware/` 下的预编译固件用于原版 Agent Buddy。

## 本机 Codex 会话

`--codex-auto` 每 5 秒检查本地会话日志，发现最近 30 分钟有写入的 Codex 桌面版和 CLI 会话。每个会话占一张卡，自动发现会跳过子代理和非交互执行。打开一个已有会话后，下一条写入日志的活动会让它出现在屏幕上。桌面预览启动器默认启用此功能。

Codex 的审批通过用户级 `PermissionRequest` 钩子接入。首次在 Codex 桌面版的 **Settings → Hooks** 或 CLI 的 `/hooks` 审阅并信任来自用户配置的 Agent Desk 钩子，即可在各项目使用。[Codex 钩子审阅](https://learn.chatgpt.com/docs/hooks#review-and-trust-hooks)

审批请求到达时，对应会话卡切到等待确认，详情显示该工具调用。普通会话刷新会保留等待状态，工具返回、会话中断或本轮结束时退出等待。自定义桥接端口时，生成配置使用同一个 `--port`。

如果只想显示指定 Codex 会话，在一个终端直接启动桥接，省略 `--codex-auto`。在另一个终端运行适配器，用目标会话 UUID 替换占位符。需要 USB 输出时，给桥接命令加 `--serial-port` 和设备端口。

```powershell
.\bridge\.venv\Scripts\python.exe .\bridge\desk_bridge.py
.\bridge\.venv\Scripts\python.exe .\bridge\codex_desk.py --thread-id 'your-codex-chat-id'
```

在真机联调时，可用 `Invoke-RestMethod http://127.0.0.1:47824/device` 读取板子回报的会话状态、当前选中的卡片、详情面板开关和触控计数。

## Claude Code 与桌面预览

安装用户钩子后，在任意项目直接运行 `claude` 或 `claude --continue`。在 `/hooks` 可核对生效来源。已有会话收到后续事件时也会更新。桥接退出后钩子会快速结束，权限确认和问题回答仍在原终端完成。[Claude Code 钩子来源](https://code.claude.com/docs/en/hooks#hook-locations)

只想临时接入一个 Claude 会话时，可以使用原有的 `bridge/claude-desk.cmd` 启动器。想在桌面预览时，首次运行 `start-simulator.cmd` 完成构建，再选择 `start-agent-desk-live.cmd` 作为桥接入口。已有 USB 桥接在运行时，可以直接用它的快照打开预览。

```powershell
.\simulator\build\agent-buddy-sim.exe --live-file .\bridge\state\desk-live.json
```

## 状态规则

配置使用官方命令钩子的 `command` + `args` 形式直接执行 Python，避免对项目路径做 shell 字符串拼接。支持的事件及本项目映射如下。`Stop` 对应一次响应结束，不表示整个工程已经完成；钩子正常返回 0，且不输出任何授权决策。[官方 Hooks 参考](https://code.claude.com/docs/en/hooks)

| 事件 | 显示状态 |
| --- | --- |
| `SessionStart` | 在线，等待输入 |
| `UserPromptSubmit` | 分析任务 |
| `PreToolUse` | 调用工具；`AskUserQuestion` 显示等待回答 |
| `PostToolUse`、`PostCompact` | 继续分析 |
| `PermissionRequest` | 等待用户在终端确认 |
| `PostToolBatch` | 本批对应的待审批调用已结束，可退出等待 |
| `Notification` | 只处理权限、交互和空闲提示 |
| `PreCompact` | 整理上下文 |
| `PostToolUseFailure`、`StopFailure` | 错误，详细原因回终端查看 |
| `Stop` | 本轮回复结束 |
| `SessionEnd` | 会话离线 |

这是最近一次事件的概览，不能据此重建并行工具的完整执行队列。错误后出现新的执行事件会恢复工作状态。

Claude Code CLI 请求普通工具权限时，卡片随 `PermissionRequest` 切到等待确认。沙箱网络审批通过延迟送达的 `permission_prompt` 通知进入同一状态。并行工具的结果会按调用匹配，用户拒绝的调用由 `PostToolBatch` 或本轮结束收束。[Claude Code 钩子参考](https://code.claude.com/docs/en/hooks#permissionrequest)

- 卡片按会话标识分开计时并保留详情，同一项目可以有多张卡。思考、执行和等待确认排在最前，其次是其余在线卡、已完成卡和离线卡。同类卡片按原有会话顺序显示。状态变化时卡片重新排序，当前页与会话选择保留到可见范围内。
- 一页显示三张卡，最多保留 30 条会话记录。卡片区向左滑看下一页，向右滑看上一页，也可以点顶栏页码两侧的箭头。点卡片切换主界面。留存已达 30 条时，优先移除最久未更新的离线会话；全部在线时，移除最久未更新的会话。
- 顶栏显示已接入的会话数，空位排除在计数之外。筛选后如有隐藏的会话，显示可见数与总数，如「会话4/7」。
- 顶栏的会话开关显示当前模式。「仅在线」隐藏离线卡和空位，再按状态优先级分页。「全部」恢复查看离线会话及其耗时和命令详情。
- 同一个 USB 桥接接收各项目的 Codex 和 Claude Code 会话，由各自的会话标识和项目名区分。
- 桥接每 0.5 秒原子替换快照。渲染器发现文件时间戳超过 10 秒未更新，会显示连接失效。
- Claude Code 会话默认 120 秒无事件时显示「实时状态未知」并冻结计时。可以给桥接传入 `--event-timeout 600` 延长窗口。Codex 适配器会把 120 秒内无日志更新的活动会话报告为实时状态未知。长工具运行或用户停留都可能触发这些状态，下一个活动事件会恢复显示。
- 计时是已观测到的本轮活动时长，包含等待确认；回复结束、错误、未知或离线时冻结。未观测到本轮起点时显示未知，不能当作 CLI 的精确耗时统计。

## 数据与范围

点任务区可打开「命令详情」，查看本轮最近一次可展示的 Shell 命令、文件路径或工具名称。长命令会换行，可在详情内滚动。工具调用可在本轮结束后继续查看，新一轮开始时清空。在新一轮有可展示的调用前，界面显示「暂无详情」。

钩子和 Codex 适配器筛选可展示字段，再通过本机回环地址发送。预览最多 1536 个 UTF-8 字节，常见令牌、密码和私钥会用 [redacted] 遮盖。工具输出、提示词和其余参数留在各自终端。本机快照包含筛选后的命令或路径。

HTTP 服务只绑定 `127.0.0.1:47824`，拒绝带浏览器 Origin 的请求，限制请求大小。`GET /status` 返回同一快照结构，`POST /hook` 接收标准化元数据。这是本机进程间通信，不提供远端访问或设备认证。

原有硬件桥接 `agent_bridge.py` 的 `47823` 端口和配置保持独立。新版桌面启动器不会触发串口扫描、声音播放、键鼠检测或配额服务。

快照协议使用 UTF-8，无 BOM：

```json
{
  "generated_at_ms": 1795000000000,
  "sessions": [
    {
      "agent": "claude",
      "session_id": "claude-000000000000000000000000",
      "project": "my-project",
      "state": "working",
      "action": "修改文件",
      "detail": "src/main.c",
      "connected": true,
      "demo": false,
      "elapsed_seconds": 12
    }
  ]
}
```

示例只展示第一项。实际 `sessions` 固定为三项基础记录，额外的会话在可选的 `overflow_sessions` 数组里，合计上限 30。`generated_at_ms` 是每次发布的 UTC 毫秒时间戳。`elapsed_seconds` 可以为 `null`。字符串容量按 UTF-8 字节计算，会话标识 63、项目 127、动作 255、详情 4095。

## 验证与排查

运行不依赖 Claude 账户的测试：

```powershell
.\bridge\.venv\Scripts\python.exe -m unittest discover -s bridge -p 'test_*desk*.py' -v
```

覆盖完整事件状态流、错误恢复、计时冻结、无事件离线、晚接入时未知计时、三会话身份、敏感字段过滤、原子快照、真实钩子子进程到本地 HTTP、浏览器请求拒绝和桥接断开时静默退出。沙箱环境可能禁止回环连接；应在允许本机回环连接的环境运行 HTTP 测试。

若一直离线，先检查桥接终端是否提示端口占用，再在 Claude 中查看 `/hooks` 是否加载本项目配置。旧版 CLI 若不接受 `args` 或某个事件，请按官方方式更新 CLI。工作区信任确认、组织管理策略或已有钩子设置也可能影响加载。现有会话需要通过启动器重新启动后才会获得本次设置。
