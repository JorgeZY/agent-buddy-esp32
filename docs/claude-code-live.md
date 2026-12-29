# Codex 和 Claude Code 实时状态接入

0.8 默认只接入 Claude Code 主会话状态和需要本人操作的请求。多个项目共用一份用户级插件和一个本机 Bridge。按需接入团队问答、上下文统计或 Codex。

```text
Claude Code → desk 插件 → 签名回环 HTTP → desk_bridge.py → USB 小屏 / LVGL 预览
                  ↕                            ↑
             可选 TeamHub                 可选本地日志统计
```

屏幕显示 CLI 会话状态。支持交互的 USB 固件还可以处理 Claude Code 的工具审批和选择题。

## Windows 首次接入

### 从源码运行桥接

在 Windows x64 上安装 Git 和 [uv](https://docs.astral.sh/uv/getting-started/installation/)，用有仓库读取权限的 GitHub 账号克隆到固定目录。已克隆时直接进入仓库根目录。以下命令在 PowerShell 中运行。

```powershell
git clone https://github.com/JorgeZY/agent-buddy-esp32.git
cd agent-buddy-esp32
```

如果屏幕已运行所需版本，只需给 USB 桥接准备 Python 和 pyserial。首次配置时执行下面两条命令。已经用 [Windows 开发环境](windows-dev.md) 建好虚拟环境的用户可跳过。

```powershell
uv venv --python 3.12 .\bridge\.venv
uv pip install --python .\bridge\.venv\Scripts\python.exe pyserial==3.5
```

### 安装用户级插件

在安装 Node.js 20+ 和 Claude Code 后，按[首次安装或升级说明](bridge-windows.md#首次启动)安装用户级 `desk@agent-desk` 0.8.0+。插件包含全部 13 条 Claude 注册。Bridge 不生成 `--settings` 文件，也不会再向全局设置写入 Hook。安装后可从任意项目执行 `claude`。

- [迁移程序](../bridge/desk_migration.py) 仅在识别到新版用户级插件后清理旧版 Agent Desk 条目。保留不认识的命令和匹配规则。修改前备份，替换前重读并核对原文件。已有 Claude Code 会话需要重启。
- 原生 `AgentDeskHook.exe` 仅用于旧安装和可选状态栏兼容。使用新插件时无需编译它。根目录的 `setup.ps1`、`setup.cmd` 用于原版 Agent Buddy。
- 安装插件后无需加入小镇即可在小屏处理本地审批。触屏开始团队任务和正式发送仍需[独立授权](team-hub.md)。

## JC4827W543C 真机

用 USB 数据线接上已刷入 Agent Desk 固件的 JC4827W543C，然后启动 USB 桥接。下方以 `COM3` 为例，请指定 Windows 设备管理器显示的实际端口。

```powershell
.\start-agent-desk-usb.cmd --serial-port COM3
```

出现 `Agent Desk USB connected on COM3` 后，在任意项目执行 `/desk:device` 查看接入状态。使用自定义 `--port` 时，启动 Claude Code 前把 `AGENT_DESK_PORT` 设为相同端口。

### Claude Code 待处理

当前会话有可操作的请求时，点主面板上的「审批」或「回答」直接打开。顶栏「待处理」汇总所有 Claude 会话的可操作请求。一条请求直接打开，多条按收到的顺序列出。请求剩余时间由桥接计算，最后五秒变色。核对项目、四位会话标识和完整内容后再提交。

| 工具审批 | 选择题 |
| --- | --- |
| ![工作目录、实际命令和单次决定](../simulator/docs/claude-approval.png) | ![Claude 多选题](../simulator/docs/claude-question.png) |

- 审批页可滚动查看命令、工作目录或文件变更，选择「允许一次」或「拒绝」。屏幕支持能够完整展示的 `Bash`、`PowerShell`、`Read`、`Write` 和 `Edit`。
- 选择题按顺序展示，支持单选和多选，最后一题提交整组答案。自由输入可以点「交给电脑」，回终端继续。
- 点「交给电脑」、USB 断开或等待超过 25 秒时，Claude 继续使用原生交互。涉及敏感字段、内容过长、无法完整显示或其他类型的请求也由终端处理。

设备状态出现 `INTERACTION=1` 表示固件支持触屏回传。电脑先处理、请求过期或会话结束后，旧表单不能再提交。桌面预览继续提供状态提示。

### 上下文状态栏

用 `--claude-history` 启动桥接后，点在线会话右上角的「上下文」查看估算值。升级原样保留 `statusLine`。若自行移动旧版状态栏程序，需调整自己设置的路径。

**可选读取本机日志。** 桥接复用每日用量统计的读取位置，在 `$CLAUDE_CONFIG_DIR/projects/*/*.jsonl` 里按主会话和当前轮次匹配记录。默认配置目录为 `~/.claude`。沿用统计线程约 5 秒一次的检查周期，只在已经读到新记录时取样。首次扫描可能需要更长时间。文件未变时不重读正文，遇到未写完的行会等待续写。这个过程不改写日志、不调用模型，也不增加任何 Claude 钩子。

小屏使用最近一次请求的 `input_tokens + cache_creation_input_tokens + cache_read_input_tokens`。日志通常不提供窗口上限。设备默认按 `1m` 估算，点[上下文进度条](使用手册.md#上下文进度条)可切换到 `200k`。例如 `70.2k` 显示为 `7%` 或 `35%`。设备记住选择，只有日志估算会使用它。下方趋势图按最近最多 12 次采样的峰值缩放。

关闭会话持久化、日志尚未写入或缺少有效用量时，页面等待数据。桥接只发送输入量、峰值和短趋势。改动参考窗口在设备本地生效，电脑无需重读日志或增发 USB 数据。

**可选的状态栏百分比。** 收到 [Claude Code 状态栏](https://code.claude.com/docs/en/statusline#context-window-fields)的 `context_window.used_percentage` 后，本会话优先显示该值，包括 0%。百分比按整数取整，最多保留 12 个有变化的读数，收到压缩事件及前后读数时显示压缩差值。日志趋势与百分比趋势分开处理。

**从自己的 `statusline.js` 转发百分比**　使用日志估算时不需要改脚本。要转发 Claude 的读数，把 [agent-desk-context.cjs](../bridge/agent-desk-context.cjs) 或 Windows 桥接包里的同名文件复制到脚本旁边。直接复用脚本读取并解析的完整对象，下面用 `data` 代表它。保留原有的标准输入、格式和输出。

```js
// CommonJS，放在解析 JSON 之后
require('./agent-desk-context.cjs')(data)
```

```js
// ES 模块，导入放在文件顶部
import reportContext from './agent-desk-context.cjs'
// 在原有代码解析出 data 后调用
reportContext(data)
```

两种写法选一种。无需安装 npm 包。脚本应自然退出，若有 `process.exit()`，可在异步函数内先 `await` 调用。默认向本机 `127.0.0.1:47824/context` 发送带 `claude-` 前缀的会话 ID 哈希和整数百分比。自定义端口可作为第二个参数传入。没有有效数值、连接失败或超过 150 毫秒都会静默返回 `false`。同机的 Agent Desk 桥接和会话钩子仍需运行。

自定义状态栏若已用 PowerShell 读取原始 JSON，可在现有脚本中加一条转发命令。下面假设 `$json` 保存读入的原文，按实际解压目录和端口替换。脚本继续照常生成自己的状态栏。

```powershell
$json | & 'C:\AgentDesk\AgentDeskHook.exe' hook --agent claude --port 47824 --context-only
```

源码版使用 `bridge\bin\AgentDeskHook.exe` 的完整路径。`--context-only` 不输出任何文本。旧版自动注册的状态栏使用 `--context`，桥接离线时仍在本机显示百分比。收到重复百分比不会重复采样，单独的状态栏更新也不会创建会话或延长在线时间。

**Codex**　桥接从本地会话日志的 `token_count` 读取 `info.last_token_usage.total_tokens` 和 `info.model_context_window`，用两者的比值估算当前占用。缺少有效窗口大小或用量时继续等待。遇到 `compacted` 后，用下一次采样更新压缩后的比例。Claude 与 Codex 按会话分别记录，和账号额度、每日累计用量分开显示。

### 会话与离席回顾

交互模式只显示主会话。不订阅内部子代理或压缩动画。TeamHub 角色的创建、绑定、唤醒和答复不依赖这些事件。

「设置 → [街景](使用手册.md#会话街景)」按本地时间显示早上、中午、下午和夜晚。亮窗优先显示会话名，无名称时回退到项目名。Claude Code 和 Codex 都支持手动离席和 LD2450 自动离席。回顾按会话归并，只在本次设备运行期间保留，点「完成」后清除。触摸记录会定位仍在线的会话，不能直接批准工具请求。详见[小屏操作](使用手册.md#小队上下文和离席回顾)。

### 切换会话和查看今日用量

左滑主卡选中下一条可见会话，右滑选中上一条，首尾循环。横滑底部卡片区翻页。使用 `--codex-auto` 时，Codex 和 Claude Code 共用一个列表。

没有可见会话时可点左下角的「桌面时钟」。只有一条可见会话且没有工具记录时，点「今日用量」可查看 7 天或 30 天的历史。有两条会话且今日数据可用时，点第三格「TODAY」进入同一张图。返回会恢复原来的主屏和选中项。

顶栏的「运行」「待确认」「出错」显示各类在线会话数。点按可跨页选中下一条同类会话，不会提交审批或回答。

短按板上的 **BOOT** 键或选择 **设置 → 显示时间** 打开时钟。点「今日 Token」进入用量图，点时钟其他区域退出。**设置 → 空闲时钟** 可选 30 秒、1 分钟（默认）、5 分钟或手动，重启后保留。所选范围内没有活动会话和待处理请求才自动计时。任务恢复或收到审批请求时，自动时钟会退出。

USB 桥接同步电脑的本地时间与时区，设备在保持供电时可以继续走时。设备重启后的首次同步前显示 `--:--`。

使用 `--claude-history` 或 `--codex-auto` 后才会读取对应产品的本地历史。时钟底部按电脑本地日期合计完成轮次和 Token 用量，并对重复记录去重。

### 团队问答

v0.7.0 可选接入[个人 API 与小镇问答](team-hub.md)。配对后 Bridge 在后台读取授权范围内的摘要。固件在 `DESK/1` 上用 `TEAM=1 TEAM_FEED=2 TEAM_DESC=1 TEAM_PEER=1` 表示支持待办、双向问题、职责和来访头像。支持触屏处理的设备另报 `TEAM_OPS=1`。在原项目会话输入 `/desk:control on` 后，`team <一次性凭证> start|review|close|send` 交给本机插件核验，和工具审批的 `interaction` 行分开。触摸计数及坐标独立放在 `TOUCH/1` 行，以便旧 Bridge 继续识别最长 512 字节的主报告。

### 声音诊断

从 v0.5.2 起，固件使用 JC4827W543C 的[板载 NS4168 和 P7 喇叭接口](https://github.com/78/xiaozhi-esp32/blob/main/main/boards/guition/jc4827w543/README.md)。I²S 输出使用 GPIO42、GPIO2、GPIO41，依次为 BCLK、LRCK、DOUT，16 kHz、32 位左声道。设备本地合成[提示音](使用手册.md#声音提醒)，复用现有会话快照和 Claude 请求标识。USB 不传输音频。

桥接运行时可查 `http://127.0.0.1:47824/device` 中的 `SPK=1`。这只说明数字音频输出已启动。若要直接调试，先退出占用端口的桥接，用串口终端打开对应 COM 口，选择 115200，按行发送以下小写命令。

| 命令 | 返回内容 |
| --- | --- |
| `ping` | `DESK/1` 中的 `FW=0.7.0` 和 `SPK`。缺少这两个标记时检查固件版本。 |
| `sound` | `SOUND/1` 报告音量 `VOL`、总静音 `MUTE`、三类开关 `WAIT` / `ERROR` / `DONE`、离席静音 `QUIET_AWAY`、播放计数 `PLAYS` 和驱动错误码 `ERR`。正常为 `SPK=1 ERR=0`。 |
| `sound test` | 用当前音量试听 Codex 本轮结束音。`TEST=queued` 表示已提交，`TEST=skipped` 表示音量为 0、被静音或驱动不可用。稍后再发 `sound` 检查 `PLAYS` 是否增加。 |

如果输出计数增加却没有声音，断电后检查 `Speak` 插头、线序和喇叭。测试后关闭串口终端再启动桥接。

### 构建设备固件

从干净的源码目录开始，先安装 [uv](https://docs.astral.sh/uv/getting-started/installation/) 和 [Arduino CLI](https://docs.arduino.cc/arduino-cli/installation/)，确认 PowerShell 能找到 `uv` 和 `arduino-cli`。在仓库根目录准备开发环境并构建模拟器，设备脚本会复用它下载的 LVGL 和 cJSON。首次配置需要联网。

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\setup-dev.ps1
. .\tools\dev-env.ps1
cmake -S simulator -B simulator/build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build simulator/build --parallel 4
ctest --test-dir simulator/build --output-on-failure
```

开发环境脚本不安装 Arduino 工具链。首次使用系统中的 Arduino CLI 时，通过[乐鑫稳定版索引](https://docs.espressif.com/projects/arduino-esp32/en/latest/installing.html)安装对应版本的板级支持和显示库。

```powershell
$index = 'https://espressif.github.io/arduino-esp32/package_esp32_index.json'
arduino-cli core update-index --additional-urls $index
arduino-cli core install esp32:esp32@3.3.12 --additional-urls $index
arduino-cli lib update-index
arduino-cli lib install "GFX Library for Arduino@1.6.9"
```

编译 JC4827W543C 固件时显式指定系统中的 Arduino CLI。省略 `-ArduinoCli` 会使用本地的 `.tools/arduino/bin/arduino-cli.exe`，该文件不随 Git 分发。

```powershell
$cli = (Get-Command arduino-cli -CommandType Application).Source
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\build-agent-desk-device.ps1 -ArduinoCli $cli -Jobs 2
```

### 选择刷写文件

在 Windows 上也可以直接使用[图形化刷写工具](flasher-windows.md)。先退出桥接释放串口。点「选择固件」打开新版固件 ZIP，选「应用升级」，或直接打开应用 BIN。自行编译时可保存 JSON 方案，编译后按 Ctrl+R 重新载入。检测通过并确认后，工具会先备份、再写入和回读校验。确认屏幕启动后再打开桥接。

确认编译成功后，从 `.tools/arduino/desk-binaries/` 选一个文件。仓库根目录的 `firmware/app.bin` 属于原版 Agent Buddy。刷写前关闭占用目标 COM 口的桥接程序和串口监视器，备份需要保留的数据。

| JC4827W543C 使用场景 | 文件 | 起始地址 |
| --- | --- | --- |
| 现有 4 MB `huge_app` 布局，已确认 `app0` 在 `0x10000` 且容量为 `0x300000` | `agent_desk_device.ino.bin` | `0x10000` |
| 4 MB 新板或需要全量重装，会覆盖原有分区和设备设置 | `agent_desk_device.ino.merged.bin` | `0x0` |

在[乐鑫 Flash 下载工具](https://docs.espressif.com/projects/esp-test-tools/zh_CN/latest/esp32s3/production_stage/tools/flash_download_tool.html)中选择 ESP32-S3、Develop 和实际 COM 口，只勾选所选文件与对应地址。保留固件原始参数，出现 `DoNotChgBin` 选项时勾选它。无需额外执行 `ERASE`。成功后关闭工具、重启屏幕，按[注册用户钩子](#注册用户钩子)和[真机连接](#jc4827w543c-真机)两节启动桥接。

## 本机 Codex 会话

`--codex-auto` 每 5 秒检查本地会话日志，发现最近 30 分钟有写入的 Codex 桌面版和 CLI 会话。每个会话占一张卡，自动发现会跳过子代理和非交互执行。打开一个已有会话后，下一条写入日志的活动会让它出现在屏幕上。默认关闭。

用户已有的 Codex 审批 Hooks 保持独立。需要导出时可显式使用 `--write-codex-hooks <目标路径>`，Claude 迁移不操作 Codex 配置。按[Codex 钩子审阅](https://learn.chatgpt.com/docs/hooks#review-and-trust-hooks)检查信任状态。

审批请求到达时，对应会话卡切到等待确认，详情显示该工具调用。普通会话刷新会保留等待状态，工具返回、会话中断或本轮结束时退出等待。自定义桥接端口时，生成配置使用同一个 `--port`。

如果只想显示指定 Codex 会话，在一个终端直接启动桥接，省略 `--codex-auto`。在另一个终端运行适配器，用目标会话 UUID 替换占位符。需要 USB 输出时，给桥接命令加 `--serial-port` 和设备端口。

```powershell
.\bridge\.venv\Scripts\python.exe .\bridge\desk_bridge.py
.\bridge\.venv\Scripts\python.exe .\bridge\codex_desk.py --thread-id 'your-codex-chat-id'
```

在真机联调时，可用 `Invoke-RestMethod http://127.0.0.1:47824/device` 读取板子回报的会话状态、当前选中的卡片、详情面板开关和触控计数。

## Claude Code 与桌面预览

安装用户插件后，在任意项目运行 `claude` 或 `claude --continue`。可通过 `/hooks` 核对来源。桥接离线时 Hook 静默退出，权限确认和问题回答留在原终端。`bridge/claude-desk.cmd` 只启动 CLI，不再额外传入设置。

首次运行 `start-simulator.cmd` 构建模拟器，再执行 `start-agent-desk-live.cmd`。要连接已经启动的源码版桥接，也可执行以下命令。

```powershell
.\simulator\build\agent-buddy-sim.exe --live-file .\bridge\state\desk-live.json
```

使用 Windows 便携桥接时，把文件路径改成 `"$env:LOCALAPPDATA\AgentDesk\desk-live.json"`。

## 状态规则

按 [Claude Code Hooks 文档](https://code.claude.com/docs/en/hooks)区分后台监听、状态通知和同步决定。配置位于团队仓库的 `plugins/desk/hooks/hooks.json`。本地数据由 [desk_session.py](../bridge/desk_session.py) 校验。

| 事件 | 交互模式的用途 |
| --- | --- |
| `SessionStart`、`Stop` | 主会话开始和完成。已授权的交互会话共用同一个入口挂起团队唤醒监听 |
| `UserPromptSubmit` | 标记忙碌。上报本地状态无需配对小镇 |
| `UserPromptExpansion`、`PostToolUse(Skill)` | 本人插件命令与 `desk:run` |
| `PermissionRequest`、`PreToolUse(AskUserQuestion)` | 一次请求同时上报等待状态并请求触摸决定 |
| 窄范围的 `PreToolUse`、`PostToolUse`、`PostToolUseFailure` | 标记处理、重试、电脑端已完成的对应请求，不记录工具调用轨迹 |
| `PostToolBatch` | 按本批调用标识清理无单独结果的请求，包括终端拒绝 |
| `StopFailure`、`SessionEnd` | 本轮异常、会话退出，清理待处理请求 |

设备只能对当前有效请求作决定。并发时优先匹配调用标识，输入摘要只能用于取消过期表单。审批内容超长、敏感或不支持时交给终端。

- 卡片按会话标识分开计时并保留详情，同一项目可以有多张卡。思考、执行和等待确认排在最前，其次是其余在线卡、已完成卡和离线卡。同类卡片按原有会话顺序显示。状态变化时卡片重新排序，当前页与会话选择保留到可见范围内。
- 一页最多显示三张会话卡，最多保留 30 条会话记录。卡片区向左滑看下一页，向右滑看上一页，也可以点顶栏页码两侧的箭头。点卡片切换主界面。留存已达 30 条时，优先移除最久未更新的离线会话；全部在线时，移除最久未更新的会话。
- 顶栏显示已接入的会话数。预留空位不会显示为离线卡，也不占计数。筛选后如有隐藏的会话，显示可见数与总数，如「会话4/7」。
- 顶栏的会话开关显示当前模式。「仅在线」隐藏离线卡和空位，再按状态优先级分页。「全部」恢复查看离线会话及其耗时和命令详情。
- 同一个 USB 桥接接收各项目的 Codex 和 Claude Code 会话，按会话标识区分。主界面和卡片优先显示保存的会话名称。未命名时显示目录名。
- 桥接约每 0.5 秒原子替换一次 `desk-live.json`。若文件被占用，短暂重试后仍无法写入，桥接会保留上一份完整快照，下一轮再写入最新状态。USB 和 `/status` 继续更新。文件超过 10 秒未更新时，桌面预览会显示连接失效，恢复写入后自动刷新。
- Claude 主会话 120 秒无事件时，检查插件提供的父进程是否仍在运行。Windows 同时核对进程创建时间。进程退出或无法验证则冻结计时并离线。收到 `SessionEnd` 直接离线。
- 屏幕在「仅在线」下显示「暂无在线会话」表示没有可显示的在线卡片。可以切回「全部」区分「会话已结束」和「实时状态未知」。若某段预览带有屏幕无法解析的替换字符，桥接只显示工具名。屏幕回报 `LIVE=0` 时会先重发精简状态，收到 `LIVE=1` 后恢复完整详情。查看[桥接诊断](bridge-windows.md#排查连接)可区分事件超时和 USB 数据失效。
- 计时是已观测到的本轮活动时长，包含等待确认；回复结束、错误、未知或离线时冻结。未观测到本轮起点时显示未知，不能当作 CLI 的精确耗时统计。

### 工具执行时的会话连接

下面是旧版完整监控的模拟器对照图，演示工具长时间没有返回时的离线现象。0.8 交互模式使用原会话进程进行续期，不跟踪每个工具的执行时间。

| 旧版桥接 | 更新桥接后 |
| --- | --- |
| ![旧版在仅在线筛选下显示暂无在线会话](images/agent-desk-bridge-before.png) | ![新版保留正在执行、Bash 和本轮耗时](images/agent-desk-bridge-after.png) |

同一提示也可能来自超时或真实退出。复现时可查看[本机诊断](bridge-windows.md#排查连接)，无需分享命令和完整快照。

## 数据与范围

默认不读取 Claude 项目日志，主卡保留项目名、匿名会话标识、状态和计时。用 `--claude-history` 才扫描日志并统计会话名、上下文、完成轮次与用量。交互模式不回填工具历史。

Bridge 仅监听本机 `127.0.0.1:47824`，拒绝浏览器 Origin。插件在本机读取用户目录中的临时密钥 `.agent-desk-interaction-端口.key`。启动时生成，退出时清理。请勿复制或分享密钥、设置备份或本机配置目录。

- `POST /api/v1/personal/claude` 只接收签名消息，分开验证请求和回执。普通事件仅带项目末级名、本机进程号、时间、事件类型及匹配用摘要，不传提示词、日志路径、工具结果、会话原始 ID 或模型答复。
- 当设备在线且支持审批时，Bridge 回传短期单次凭证。插件核对签名后才发送待确认的工具输入和必要工作目录。请求沿用已有的显示范围校验，USB 通过一次性 ID 回传决定。表单仅在内存和本机设备之间传递。团队按钮走独立的 `/api/v1/personal/relay`，两类签名不可互换。
- `GET /status` 返回公开快照。旧版 `POST /hook` 和命名管道用于兼容，用户插件接管后会忽略旧的 Claude 事件。`POST /context` 仅上报匿名会话与上下文百分比。

原有硬件桥接 `agent_bridge.py` 的 `47823` 端口和配置保持独立。Agent Desk 的提示音由屏幕或桌面模拟器各自播放。新版桌面启动器不会启用原版的串口扫描、语音、键鼠检测或配额服务。

快照协议使用 UTF-8，无 BOM：

```json
{
  "generated_at_ms": 1795000000000,
  "sessions": [
    {
      "agent": "claude",
      "session_id": "claude-000000000000000000000000",
      "project": "my-project",
      "state": "thinking",
      "action": "继续分析",
      "detail": "",
      "last_completed_ms": 1794999991000,
      "connected": true,
      "demo": false,
      "elapsed_seconds": 12
    }
  ]
}
```

示例只展示第一项。实际 `sessions` 固定为三项基础记录，额外的会话在可选的 `overflow_sessions` 数组里，合计上限 30。`generated_at_ms` 是每次发布的 UTC 毫秒时间戳。`elapsed_seconds` 可以为 `null`。字符串容量按 UTF-8 字节计算，会话标识 63、项目 127、动作 255、详情 4095。

Claude 使用主日志时，`context.tokens` 是最近一次请求的输入量，`context.peak` 是最近最多 12 个样本的最大值。每个点的高度按这个峰值归一到 0 至 100，`context.trend_hex` 用两位小写十六进制表示一个高度，最多 24 个字符。这样设备解析 JSON 时只需处理一个短字符串。有状态栏数据时使用上例的 `samples` 百分比格式。

新增的 `context`、`workers` 和 `last_completed_ms` 都可省略。最近一次回复完成的 UTC 毫秒时间戳可让离席回顾识别两帧间完成又关闭的会话。成员工具预览上限为 160 个 UTF-8 字节。USB 帧空间不足时会裁减可选的历史行和小队成员。

`tool_count`、`last_tool`、`previous_tools`、`changed_files` 和 `workers` 为旧版可选字段。默认插件不发送工具轨迹。

`last_outcome` 和旧记录里的 `outcome` 可省略。`status` 取 `ok` 或 `failed`，可选的 `duration_ms` 是 0 至 86400000 的整数。`changed_files` 是可选路径数组，每项最多 255 个 UTF-8 字节。USB 快照接近 128 KiB 上限时，优先舍弃较早的可选记录以保留当前工具和待处理请求。

USB 帧单独携带 `interactions`，其中 `remaining_ms` 表示发送时还可等待的毫秒数，最长 25 秒。旧桥接没有该字段时不显示倒计时。触屏回答由桥接再次校验有效期和请求 ID。128 KiB 帧空间紧张时优先移除早期预览，必要时沿用上一份完整用量图并缩短部分状态预览。不会截断审批正文或选项，装不下的请求交由电脑处理。

初次扫描完成后，快照附带 `token_history` 对象。`models` 是模型 ID 列表，最多 32 项。空字符串代表未知模型，`*` 汇总超出上限的模型。`days` 按日期从早到晚提供最近 30 个自然日的数据，包含今天。每项的 `date` 为 ISO 日期，`tokens` 为与 `models` 顺序一致的整数数组。无记录的日期计为 0。

## 验证与排查

运行不依赖 Claude 账户的测试：

```powershell
.\bridge\.venv\Scripts\python.exe -m unittest discover -s bridge -p 'test_*desk*.py' -v
```

先构建原生客户端即可一并运行 Windows 命名管道的测试，覆盖异步上报、并发、重连、审批和答题回执。其余测试覆盖事件状态流、计时冻结、会话身份、敏感字段过滤、原子快照、本机 HTTP 请求和桥接断开时的静默退出。请在允许本机回环连接的环境运行 HTTP 测试。

若一直离线，检查端口和 `CLAUDE_CONFIG_DIR`，在 Claude Code 中查看 `/hooks`、`/desk:device`。确认运行新版用户级插件且未设置 `AGENT_DESK_SESSION=off`。工作区信任、组织策略或旧版 CLI 也可能影响加载。已运行的会话完成迁移后需重启。
