# Agent Desk

中文 · [English](README.en.md)

Agent Desk 是给 Codex 和 Claude Code 用的桌面状态屏。Windows 上的桥接按会话汇总事件，通过 USB 把状态送到 **JC4827W543C**。设备和桌面模拟器共用一套 **480×272 LVGL 界面**。

![Agent Desk 桌面模拟器预览](simulator/docs/preview.png)

## 屏幕上怎么看

- **选会话。** 底部每页三张卡，同一项目的多个会话也各占一张。点击卡片切换主面板，左右滑动卡片区或点击顶栏箭头翻页。桥接最多保留 30 条会话记录。
- **看进度。** 主面板显示会话名称、本轮耗时和当前动作，像素角色随客户端和状态变化。未命名的会话显示目录名。「本轮结束」表示当前回复结束。会话长时间没有新事件时，耗时会冻结。
- **查看工具调用。** 点击角色或任务区打开「命令详情」，滚动查看本轮最近一次可展示的工具调用。下一轮开始时清空详情。审批和提问在发出请求的 Codex 窗口或 Claude Code 终端处理。
- **收起离线会话。** 顶栏的「仅在线」隐藏离线卡片，切回「全部」可找回记录和断线前耗时。

## 安装和启动 Windows 便携版

准备 Windows x64 电脑、一根 USB 数据线，以及已刷入 **Agent Desk 固件**的 JC4827W543C。电脑上使用已有的 Codex 或 Claude Code。[真机固件说明](docs/claude-code-live.md#jc4827w543c-真机)

1. 下载并完整解压 `agent-desk-bridge-windows-x64.zip`。包内自带运行环境，`AgentDeskBridge.exe` 和 `_internal/` 一起保留。[下载桥接包](https://github.com/JorgeZY/agent-buddy-esp32/releases)
2. 接好 USB，双击 `AgentDeskBridge.exe`。如果只识别到一个 ESP USB 串口，程序会自动选中它。出现端口列表时，选对应端口，或输入 `R` 重新扫描。
3. 首次提示注册用户钩子时，输入 `y`。重启 Claude Code 后，在任意项目打开会话即可收到事件。要在屏幕上看 Codex 审批提示，在桌面版 **Settings → Hooks** 或 CLI 的 `/hooks` 审阅并信任钩子。
4. 使用时让桥接窗口保持打开。出现 `Agent Desk USB connected on COM…` 表示设备已经回应桥接。退出用 `Ctrl+C`。

需要手动指定串口时，在解压目录运行下面的命令，把 `COM5` 改为 Windows 设备管理器显示的端口。如果是首次使用，可以先单独运行一次 `--install-user-hooks` 来注册钩子。换 COM 口只需重启 bridge。[便携版使用说明](docs/bridge-windows.md)

```powershell
.\AgentDeskBridge.exe --serial-port COM5
```

## 钩子和数据怎么到屏幕

```mermaid
flowchart LR
    Claude["Claude Code 会话事件"] --> Hook["用户钩子"]
    Approval["Codex 审批事件"] --> Hook
    Hook -->|本机 HTTP| Bridge["Agent Desk bridge"]
    Logs["Codex 本机会话日志"] --> Bridge
    Bridge -->|USB 串口| Device["JC4827W543C"]
    Bridge -->|JSON 快照| Sim["桌面模拟器"]
```

Claude Code 的钩子合并到 `~/.claude/settings.json`，Codex 审批钩子合并到 `~/.codex/hooks.json`。安装会保留其他钩子，首次改写已有文件时生成 `*.agent-desk.bak`。这是用户级配置，注册一次即可覆盖该用户的各个本地项目。钩子记录了 EXE 的绝对路径，移动解压目录后请重新注册一次。[钩子配置说明](docs/claude-code-live.md#windows-首次接入)

平常的 Codex 进度从本机会话日志获取。钩子把筛选后的状态和工具调用预览发到 `127.0.0.1:47824`。桥接用哈希后的会话标识区分会话，从本机的标题记录读取会话名称。工具调用预览经过截断和脱敏。便携版快照默认保存在 `%LOCALAPPDATA%\AgentDesk\desk-live.json`。[数据字段和脱敏范围](docs/claude-code-live.md#数据与范围)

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
