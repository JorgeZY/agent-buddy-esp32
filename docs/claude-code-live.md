# Codex 和 Claude Code 实时状态接入

多个 Codex 和 Claude Code 会话的状态可显示在 LVGL 桌面预览和 JC4827W543C 上。

```text
本机 Codex 会话 → codex_desk.py ─┐
Claude Code CLI → desk_hook.py ─┴─ 127.0.0.1:47824
                                    ├─ bridge/state/desk-live.json → 桌面预览
                                    └─ USB 串口 → JC4827W543C
```

屏幕显示 CLI 会话状态。权限确认和交互仍在发出请求的终端完成。

## JC4827W543C 真机

烧录 Agent Desk 固件并接上 USB 后，从项目根目录启动桥接。把 `COM3` 换成设备实际枚举的端口。

```powershell
.\bridge\.venv\Scripts\python.exe .\bridge\desk_bridge.py --serial-port COM3 --codex-auto
```

终端出现 `Agent Desk USB connected on COM3` 后，按下面的方式启动 Claude Code。板子会在收到 CLI 事件后更新会话卡；USB 数据停止更新 10 秒后，屏幕切回离线。点下方的会话卡可切换角色和主题。

固件构建入口为 `tools/build-agent-desk-device.ps1`，使用 Arduino ESP32 3.3.12、Arduino GFX 1.6.9 和模拟器已下载的 LVGL 与 cJSON。脚本输出目录为 `.tools/arduino/desk-binaries`。

## 本机 Codex 会话

`--codex-auto` 每 5 秒检查本地会话日志，发现最近 30 分钟有写入的 Codex 桌面版和 CLI 会话。每个会话占一张卡，自动发现会跳过子代理和非交互执行。打开一个已有会话后，下一条写入日志的活动会让它出现在屏幕上。桌面预览启动器默认启用此功能。

如果只想显示指定会话，启动桥接时省略 `--codex-auto`，再用要显示的会话 UUID 替换下方占位符。

```powershell
.\bridge\.venv\Scripts\python.exe .\bridge\codex_desk.py --thread-id 'your-codex-chat-id'
```

在真机联调时，可用 `Invoke-RestMethod http://127.0.0.1:47824/device` 读取板子回报的会话状态、当前选中的卡片、详情面板开关和触控计数。

## 桌面预览和 CLI 启动

1. 首次先运行项目根目录 `start-simulator.cmd`，完成构建后关闭演示窗口。
2. 双击 `start-agent-desk-live.cmd`，打开实时模式。初始三张卡片均为离线，不会填入演示任务。
3. 在准备使用 Claude Code 的项目目录打开终端，运行下面的启动器。它保留终端的当前目录，并为这一次 Claude 会话传入状态钩子配置：

   ```powershell
   & 'E:\Projects\agent-buddy-esp32\bridge\claude-desk.cmd'
   ```

   也可传递 Claude 参数，例如 `--continue`。启动器优先使用 `PATH` 中的 Claude Code，也能使用安装在项目 `.tools/claude-code` 下的版本。首次进入 Claude 时按终端里的提示登录。

4. 在 Claude 终端输入任务。屏幕会随事件显示分析、调用工具、等待确认、错误和本轮回复结束。权限确认和问题回答仍在原终端完成。
5. 再开一个终端使用同一启动器，可以同时显示多个会话。关闭实时预览会停止本地桥接；已启动的 Claude 终端继续独立运行。已关闭桥接时，钩子会快速、静默退出。

启动器会生成 `bridge/state/claude-desk-settings.json`，只写项目内文件，不修改用户的 `~/.claude/settings.json`。配置含当前 Python 和钩子脚本的绝对路径；移动项目后重新运行启动器即可刷新。Claude 的 `--settings` 是官方支持的会话设置入口；若已有同名钩子或企业管理策略，请通过 CLI 的 `/hooks` 检查最终生效配置。[CLI 参数参考](https://code.claude.com/docs/en/cli-reference)

如果电脑还没有 Claude Code，可在项目根目录安装项目本地版本，再用启动器打开。项目内 npm 安装需要 Node.js 22 或更新版本。[Anthropic 安装说明](https://code.claude.com/docs/en/setup)

```powershell
npm.cmd install --prefix .tools/claude-code --cache .tools/npm-cache --no-audit --no-fund @anthropic-ai/claude-code@latest
.\bridge\claude-desk.cmd
```

桥接运行时，可用 `.\bridge\claude-desk.cmd --init-only` 让真实 CLI 触发 `SessionStart`。这个命令运行初始化钩子后退出，用于检查会话事件能否传到屏幕。[CLI 参数参考](https://code.claude.com/docs/en/cli-reference)

如只想生成配置供手动启动：

```powershell
.\bridge\.venv\Scripts\python.exe .\bridge\desk_bridge.py --write-settings .\bridge\state\claude-desk-settings.json
claude --settings .\bridge\state\claude-desk-settings.json
```

本地预览也可分开启动：

```powershell
.\bridge\.venv\Scripts\python.exe .\bridge\desk_bridge.py --codex-auto
# 在另一个终端执行：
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
| `Notification` | 只处理权限、交互和空闲提示 |
| `PreCompact` | 整理上下文 |
| `PostToolUseFailure`、`StopFailure` | 错误，详细原因回终端查看 |
| `Stop` | 本轮回复结束 |
| `SessionEnd` | 会话离线 |

这是最近一次事件的概览，不能据此重建并行工具的完整执行队列。错误后出现新的执行事件会恢复工作状态。

- 卡片按会话标识分开计时并保留详情，同一项目可以有多张卡。首页的默认空位为 Codex、Claude、Claude，其他工具的会话也可以填补空位。首屏满后，新会话追加到后续页，已有会话收到事件时保持原来的顺序。
- 一页显示三张卡，最多保留 30 条会话记录。超过三条时用卡片上方的左右箭头翻页，点卡片才切换主界面。留存已达 30 条时，优先移除最久未更新的离线会话；全部在线时，移除最久未更新的会话。
- 点击顶栏的「只看在线」可隐藏离线卡和空位，在线卡按原顺序重新分页。点击「显示离线」可恢复查看旧会话及其耗时和命令详情。
- 每个 Claude Code 终端通过项目启动器接入。同一个 USB 桥接可接收多个 Codex 和 Claude Code 会话。
- 桥接每 0.5 秒原子替换快照。渲染器发现文件时间戳超过 10 秒未更新，会显示连接失效。
- 单个 CLI 会话默认 120 秒无事件，显示“实时状态未知”并冻结计时。长工具运行或用户停留都可能触发此状态，**不意味着 CLI 已退出**；下一个事件会恢复显示。需要更长窗口可运行 `start-agent-desk-live.cmd --event-timeout 600`。
- 计时是已观测到的本轮活动时长，包含等待确认；回复结束、错误、未知或离线时冻结。未观测到本轮起点时显示未知，不能当作 CLI 的精确耗时统计。

## 数据与范围

点任务区可打开「命令详情」，查看本轮最近一次可展示的 Shell 命令、文件路径或工具名称。长命令会换行，可在详情内滚动。新一轮开始时清空详情，显示「暂无详情」。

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

示例只展示第一项。实际 `sessions` 固定为首页三项，后续会话在可选的 `overflow_sessions` 数组里，合计上限 30。`generated_at_ms` 是每次发布的 UTC 毫秒时间戳。`elapsed_seconds` 可以为 `null`。字符串容量按 UTF-8 字节计算，会话标识 63、项目 127、动作 255、详情 4095。

## 验证与排查

运行不依赖 Claude 账户的测试：

```powershell
.\bridge\.venv\Scripts\python.exe -m unittest discover -s bridge -p test_desk_bridge.py -v
```

覆盖完整事件状态流、错误恢复、计时冻结、无事件离线、晚接入时未知计时、三会话身份、敏感字段过滤、原子快照、真实钩子子进程到本地 HTTP、浏览器请求拒绝和桥接断开时静默退出。沙箱环境可能禁止回环连接；应在允许本机回环连接的环境运行 HTTP 测试。

若一直离线，先检查桥接终端是否提示端口占用，再在 Claude 中查看 `/hooks` 是否加载本项目配置。旧版 CLI 若不接受 `args` 或某个事件，请按官方方式更新 CLI。工作区信任确认、组织管理策略或已有钩子设置也可能影响加载。现有会话需要通过启动器重新启动后才会获得本次设置。
