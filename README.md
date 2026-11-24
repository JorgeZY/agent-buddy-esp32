# Agent Desk

中文 · [English](README.en.md)

给 Codex 和 Claude Code 做一块桌面状态屏。Windows 上的本机桥接按会话汇总事件，桌面模拟器和 JC4827W543C 触摸屏共用同一套 480×272 LVGL 界面。

![Agent Desk 桌面模拟器预览](simulator/docs/preview.png)

## 屏幕上怎么看

- 点底部卡片选中会话。主面板显示项目名、本轮耗时和最新动作，像素角色随工具和状态变化。
- 一页显示三张卡，最多保留 30 条会话。滑动卡片区或点击顶栏箭头翻页，在「全部」和「仅在线」之间切换离线会话的显示。
- 点任务区查看最近一次可展示的工具调用。审批和提问在发出请求的 Codex 窗口或 Claude Code 终端处理。

「本轮结束」表示 Agent 已结束当前回复。计时基于桥接收到的事件，长时间没有更新时会冻结。状态说明和排查步骤见[使用手册](docs/使用手册.md)。

## 先打开演示

在仓库根目录运行。新装环境先准备 uv，再安装仓库所需的 Windows 构建工具和 Python 依赖。演示直接使用内置会话数据。

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\setup-dev.ps1
.\start-simulator.cmd
```

编译依赖、快捷键和无窗口渲染的步骤见[模拟器文档](simulator/README.md)和 [Windows 开发环境](docs/windows-dev.md)。

## 接入本机的真实会话

### Windows 便携桥接包

已刷入 Agent Desk 固件的设备可以搭配 Windows x64 桥接包使用。从发布页下载并完整解压 `agent-desk-bridge-windows-x64.zip`，双击 `AgentDeskBridge.exe`。程序会识别串口，在需要时提示选择端口和安装用户钩子。包内自带运行环境。[下载桥接包](https://github.com/JorgeZY/agent-buddy-esp32/releases) · [使用说明](docs/bridge-windows.md)

### 从源码运行

先按[实时接入说明](docs/claude-code-live.md)注册用户钩子。两个实时启动器都会自动发现本机活动中的 Codex 会话，审批提示依赖已受信任的 Codex 钩子。Claude Code 通过用户钩子上报事件。

| 显示位置 | Windows 启动命令 |
| --- | --- |
| 桌面窗口 | `.\start-agent-desk-live.cmd` |
| 已刷入 Agent Desk 固件的 JC4827W543C | `.\start-agent-desk-usb.cmd --serial-port COM3` |

USB 模式下，用 Windows 设备管理器显示的实际串口替换 `COM3`。构建板端固件和检查串口连通的步骤见[真机接入](docs/claude-code-live.md#jc4827w543c-真机)。

本机桥接记录会话元数据，并向显示端提供经过筛选的工具调用预览。在[接入文档](docs/claude-code-live.md#数据与范围)里可以查看快照字段和脱敏范围。

## 项目目录

| 路径 | 用途 |
| --- | --- |
| `simulator/` | 共享的 LVGL 界面、桌面模拟器、字体和测试 |
| `agent_desk_device/` | JC4827W543C 的显示、触摸和 USB 串口接收 |
| `bridge/` | 本机事件钩子、Codex 会话适配和状态桥接 |
| `tools/` | Windows 开发环境、桥接包和固件构建、触摸测试 |
| `case/` | JC4827W543C 外壳模型及打印资料 |
| `agent_buddy/`、`firmware/` | 参考固件的源码与预编译文件 |

可选外壳的装配和试配步骤见 [Quiet Desk V3.1](case/jc4827-desk-v3.1/README.zh-CN.md)。待处理入口等功能设想见[路线图](docs/agent-desk-roadmap.md)。

## 来源与许可证

本仓库保留了 bruc3van 的 Agent Buddy 参考固件及相关素材。在此基础上开发了 Agent Desk 的会话桥接、LVGL 界面和 JC4827W543C 设备版。[参考项目](https://github.com/bruc3van/agent-buddy-esp32) · [MIT 许可证](LICENSE)
