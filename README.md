# Agent Desk

中文 · [English](README.en.md)

Agent Desk 是给 Codex 和 Claude Code 用的桌面状态屏。Windows 上的桥接按会话汇总事件，通过 USB 把状态送到 **JC4827W543C**。设备和桌面模拟器共用一套 **480×272 LVGL 界面**。

![Agent Desk 桌面模拟器预览](simulator/docs/preview.png)

**[Claude Code 个人 API 与小镇问答](docs/team-hub.md)**　打开「设置 → 问答」，看同事本人或他指定的 Agent 带着问题来访。小屏并排显示送信者与被问的 Agent，可点开查看角色介绍和进度。新问题和答复各有提示音与信封动画。团队功能需要所在团队提供 TeamHub 和 Claude Code 插件，默认关闭。

**[Windows v0.6.0](https://github.com/JorgeZY/agent-buddy-esp32/releases/tag/windows-v0.6.0)**　[下载 Windows x64 整合包](https://github.com/JorgeZY/agent-buddy-esp32/releases/download/windows-v0.6.0/agent-desk-jc4827w543c-windows-x64.zip) · [SHA-256 校验清单](https://github.com/JorgeZY/agent-buddy-esp32/releases/download/windows-v0.6.0/SHA256SUMS.txt)。启用问答需同时更新桥接和屏幕固件。仅查看本机会话可以继续使用 v0.5.2 桥接。

**更新屏幕**　完整解压整合包，退出旧桥接，启动根目录的 `AgentDeskFlasher.exe`。刷写工具不内置固件。点「选择固件」打开下载的整合包原 ZIP 或[独立固件 ZIP](https://github.com/JorgeZY/agent-buddy-esp32/releases/download/windows-v0.6.0/agent-desk-jc4827w543c-firmware.zip)。已有相同分区布局的屏幕选「应用升级」，检测设备后再备份并升级。[单文件刷写工具](https://github.com/JorgeZY/agent-buddy-esp32/releases/download/windows-v0.6.0/AgentDeskFlasher.exe) 也支持手动导入 BIN、ZIP、JSON 和自定义写入地址。[刷写、备份与恢复](docs/flasher-windows.md)

**安装或更新桥接**　[单独下载桥接包](https://github.com/JorgeZY/agent-buddy-esp32/releases/download/windows-v0.6.0/agent-desk-bridge-windows-x64.zip) 或使用整合包里的 `agent-desk-bridge`。完整替换旧目录。使用 Claude Code 时，在新目录运行 `.\AgentDeskBridge.exe --install-claude-hooks` 并重启 Claude Code。原有 `statusline.js` 可以保留，桥接默认从本机日志估算上下文。需要显示状态栏上报值时，按[接入说明](docs/bridge-windows.md#保留自己的-statuslinejs)使用随包的脚本，也可[单独下载](https://github.com/JorgeZY/agent-buddy-esp32/releases/download/windows-v0.6.0/agent-desk-statusline.zip)。

**换电脑后从 Git 源码运行**　屏幕已运行所需版本时，按[源码桥接步骤](docs/claude-code-live.md#从源码运行桥接)配置新电脑即可。需要更新屏幕时，按[编译和刷写说明](docs/claude-code-live.md#构建设备固件)生成 Agent Desk 镜像。仓库根目录的 `firmware/app.bin` 属于原版 Agent Buddy。

## 屏幕上怎么看

- **选会话。** 底部每页最多三张会话卡，同一项目的多个会话也各占一张。点击卡片切换主面板，左右滑动卡片区或点击顶栏箭头翻页。桥接最多保留 30 条会话记录。
- **看进度。** 主面板显示会话名称、本轮耗时和当前动作，像素角色随客户端和状态变化。未命名的会话显示目录名。「本轮结束」表示当前回复结束。会话长时间没有新事件时，耗时会冻结。
- **查看工具调用。** 点「详情」查看最近一次调用。点「工具记录」浏览 Claude Code 本轮最近五次调用，选中一行查看该次预览。
- **收起离线会话。** 顶栏的「仅在线」隐藏离线卡片，切回「全部」可找回记录和断线前耗时。
- **听声音提醒。** 断电后把 8 Ω、2 W 两针无源喇叭接到板背的 `Speak`，在「设置 → 声音」试听 Codex 和 Claude 的待确认、出错、本轮结束提示音。默认音量 25%，离席时自动静音。[接线与声音设置](docs/使用手册.md#声音提醒)

## 主要使用 Claude Code CLI

在主卡上左滑切到下一条会话，右滑切到上一条，滑到末尾会循环。底部卡片区仍用来翻页。Claude Code 和 Codex 共用一个列表，同名的 Claude 终端可用卡片上的四位标识区分。点「运行」「待确认」「出错」可依次跳到对应的会话。

| 当前会话 | 上下文与压缩 |
| --- | --- |
| ![Claude 主卡与上下文入口](simulator/docs/claude-dashboard.png) | ![最近的上下文变化](simulator/docs/claude-usage.png) |
| **像素小队** | **会话街景** |
| ![子代理工具和返回状态](simulator/docs/claude-squad.png) | ![早上的 Claude 和 Codex 会话](simulator/docs/session-morning.png) |
| **离席中** | **离席回顾** |
| ![离席计时和统计](simulator/docs/desk-away.png) | ![离席期间待确认、出错和结束的会话](simulator/docs/desk-review.png) |

点「小队」角色选择子代理。点主卡上的[上下文进度条](docs/使用手册.md#上下文进度条)查看用量变化。只有 Claude 日志时，默认按 `1m` 估算，详情页标明「估算」，也可切到 `200k`。Claude 状态栏上报值优先。Codex 使用会话日志中的窗口大小。

「设置 → [街景](docs/使用手册.md#会话街景)」随本地时间切换早上、中午、下午和夜晚。亮窗下方优先显示会话名，点亮窗即可切换会话。在「设置 → 离席」手动记录，或在「设置 → 雷达」标定 LD2450 座位，自动离席、回座后查看回顾。[雷达标定与触发条件](docs/使用手册.md#毫米波自动离席)

| 工具结果与耗时 | 本轮改动文件 |
| --- | --- |
| ![每次调用的结果](simulator/docs/claude-tools.png) | ![已写入的文件](simulator/docs/claude-files.png) |

工具记录每行显示一次调用的摘要。结果与调用 ID 匹配时，屏幕显示成功或失败，有耗时才显示时长。「改动文件」列出本轮最近成功写入的五个不同路径，单会话时可从左下角直接打开。主屏出现「今日用量」或「TODAY」时，点卡片可查看 7 天或 30 天的用量趋势。

支持触控回传的 USB 屏可以点「审批」或「回答」处理当前请求，点「待处理」查看队列。未能完整展示的请求、需要自由输入的问题和 Codex 审批请在原窗口处理。[Claude Code 接入与使用](docs/claude-code-live.md#claude-code-待处理)

## 安装和启动 Windows 便携版

准备 Windows x64 电脑、一根 USB 数据线，以及已刷入 **Agent Desk 固件**的 JC4827W543C。电脑上使用已有的 Codex 或 Claude Code。[真机固件说明](docs/claude-code-live.md#jc4827w543c-真机)

1. 下载并完整解压 `agent-desk-bridge-windows-x64.zip`。保留 `AgentDeskBridge.exe`、`_internal/` 和包内配套的 `AgentDeskHook.exe`。旧版包可能只有桥接程序和运行环境。[下载桥接包](https://github.com/JorgeZY/agent-buddy-esp32/releases)
2. 接好 USB，双击 `AgentDeskBridge.exe`。如果只识别到一个 ESP USB 串口，程序会自动选中它。出现端口列表时，选对应端口，或输入 `R` 重新扫描。
3. 首次安装或升级提示注册用户钩子时，输入 `y`。安装器保留自定义状态栏，新装时不添加状态栏命令。重启 Claude Code 后，在任意项目打开会话即可收到事件。要在屏幕上看 Codex 审批提示，在桌面版 **Settings → Hooks** 或 CLI 的 `/hooks` 审阅并信任钩子。
4. 使用时让桥接窗口保持打开。出现 `Agent Desk USB connected on COM…` 表示设备已经回应桥接。退出用 `Ctrl+C`。

需要手动指定串口时，在解压目录运行下面的命令，把 `COM5` 改为 Windows 设备管理器显示的端口。如果是首次使用，可以先单独运行一次 `--install-user-hooks` 来注册钩子。换 COM 口只需重启 bridge。[便携版使用说明](docs/bridge-windows.md)

```powershell
.\AgentDeskBridge.exe --serial-port COM5
```

## 钩子和数据怎么到屏幕

```mermaid
flowchart LR
    Claude["Claude Code 会话事件"] --> Native["AgentDeskHook.exe"]
    Native -->|本机命名管道| Bridge["Agent Desk bridge"]
    Approval["Codex 审批事件"] --> Hook["Codex 钩子"]
    Hook -->|本机 HTTP| Bridge
    Logs["Codex 本机会话日志"] --> Bridge
    Bridge -->|USB 串口| Device["JC4827W543C"]
    Bridge -->|JSON 快照| Sim["桌面模拟器"]
```

Claude Code 的钩子合并到 `~/.claude/settings.json`，Codex 审批钩子合并到 `~/.codex/hooks.json`。安装会保留其他钩子，首次改写已有文件时生成 `*.agent-desk.bak`。这是用户级配置，注册一次即可覆盖该用户的各个本地项目。钩子记录了 EXE 的绝对路径，移动解压目录后请重新注册一次。[钩子配置说明](docs/claude-code-live.md#windows-首次接入)

新版 Windows 桥接使用原生客户端在后台上报 Claude 状态，只有支持的工具审批和选择题会同步等待用户操作。桥接离线时客户端直接退出。从 v0.5.0 或更早的桥接升级后，运行 `.\AgentDeskBridge.exe --install-claude-hooks` 并重启 Claude Code。

平常的 Codex 进度从本机会话日志获取。Codex 钩子和 Python 兼容入口使用 `127.0.0.1:47824`。桥接用哈希后的会话标识区分会话，从本机的标题记录读取会话名称。工具调用预览经过截断和脱敏。便携版快照默认保存在 `%LOCALAPPDATA%\AgentDesk\desk-live.json`。[数据字段和脱敏范围](docs/claude-code-live.md#数据与范围)

## 常见问题

| 现象 | 从哪里查起 |
| --- | --- |
| 找不到或连不上串口 | 检查 USB 数据线、设备管理器和已刷入的固件。关闭正在占用该串口的旧桥接或串口监视器。 |
| 桥接提示端口占用 | 关闭正在监听本机 `47824` 的另一份 Agent Desk bridge。 |
| 有连接但没出现会话 | 切回「全部」，在客户端用 `/hooks` 检查注册，再发起一轮新对话。 |
| 想区分会话更新和 USB 连接 | 在 PowerShell 用 `Invoke-RestMethod` 查看本机 `http://127.0.0.1:47824/status` 和 `http://127.0.0.1:47824/device`。 |

更多状态释义和排查步骤见[使用手册](docs/使用手册.md)。

## 项目目录

| 路径 | 用途 |
| --- | --- |
| [`simulator/`](simulator/README.md) | 共享 LVGL 界面、会话模型、像素动画、字体和桌面模拟器 |
| [`agent_desk_device/`](agent_desk_device/) | Agent Desk 真机的显示、触摸和 USB 串口接收 |
| [`bridge/`](bridge/) | `desk_app.py` 是便携入口，`desk_bridge.py` 汇总状态，`desk_hook.py` 和 `codex_desk.py` 接入客户端事件 |
| [`tools/`](tools/) | Windows 开发环境、桥接包和设备固件构建脚本 |
| [`case/`](case/) | JC4827W543C 外壳、打印文件和试配件 |
| [`agent_buddy/`](agent_buddy/) 和 [`firmware/`](firmware/) | 原版 Agent Buddy 固件源码和预编译镜像 |

可选外壳见 [Quiet Desk V3.1](case/jc4827-desk-v3.1/README.zh-CN.md)，目录内提供 STL、STEP 和主板孔位、USB-C 试配件。[功能路线图](docs/agent-desk-roadmap.md)

## 来源与许可证

Agent Desk 基于 bruc3van 的 Agent Buddy 项目扩展。仓库仍保留原版实现，也包含面向多会话显示的 Agent Desk 代码。[上游项目](https://github.com/bruc3van/agent-buddy-esp32) · [参考提交 `4617769`](https://github.com/bruc3van/agent-buddy-esp32/commit/461776971332713a48ac3b3c45f5f63cd35d6f75)

| 位置 | 复用情况 |
| --- | --- |
| `agent_buddy/`、`firmware/` | 保留参考提交的原版固件源码和预编译镜像。根目录的 `setup.cmd`、`setup.sh` 仍服务于这套固件。 |
| `bridge/agent_bridge.py`、`bridge/buddy.py` | 保留原版电脑桥接和管理工具。便携版使用 `desk_bridge.py`，USB 真机使用 `agent_desk_device/` 构建的镜像。 |
| `case/model.py`、`case/stl/` | 保留原版外壳。Snap V2 和 Quiet Desk V3 的 `base_model.py` 复用了上游建模代码，Quiet Desk V3.1 在 V3 的设计上继续迭代。 |
| `docs/images/`、`promo/`、`tools/touch_test/` | 保留部分原项目素材、宣传片源码和触摸测试。首页预览来自 Agent Desk 模拟器。 |
| `simulator/`、`agent_desk_device/`、`bridge/desk_*.py` | Agent Desk 扩展的共享 LVGL 界面、真机接收和多会话桥接。设备构建沿用 `firmware/manifest.json` 中原版的 Arduino 板型参数。 |

保留上游版权声明。字体和 Windows 桥接包依赖分别附带各自的许可文件。[MIT 许可证](LICENSE) · [字体许可](simulator/fonts/OFL.txt) · [桥接包第三方许可](bridge/licenses/)
