# Windows 本机验证记录

2026-11-17，用户本机 Windows x64（内核版本 `10.0.26200`），
项目路径 `E:\Projects\agent-buddy-esp32`。

## 环境与修改

- 压缩包的 155 个条目直接解压到项目根目录；已有计划文件保留。
- 首次解压后验证 `TRANSFER-MANIFEST.json` 中 153 个文件的 SHA256，全部一致。
- 项目及父目录未发现 AGENTS.md；压缩包不含 Git 元数据。
- 安装 LLVM MinGW 20261104 / Clang 23.1.5、SDL 2.32.10、Python 3.12.14、
  CMake 3.31.10、Ninja 1.13.0。工具和依赖均在项目目录内。
- 新增 `tools/setup-dev.ps1`、`tools/dev-env.ps1`、`start-simulator.cmd`；
  修改 PowerShell 启动脚本以自动加载本地工具；Windows 构建自动复制 SDL2.dll，
  并保留命令行诊断输出。没有修改模型和 UI 代码。

## 实际通过的检查

| 检查 | 结果 |
| --- | --- |
| 全新 Windows 构建 | CMake 自动下载并校验 LVGL 9.2.2 / cJSON 1.7.19；330 个构建步骤成功 |
| 自动测试 | `simulator-behavior`、`headless-render`，2/2 通过，合计 0.31 秒 |
| 七状态及详情截图 | 8 个 480×272 帧及 PNG 成功生成；检查拼图，中文、布局正常 |
| 中文字体覆盖 | 296 个字符，两个字体的实际 glyph map 由测试检查通过 |
| Python bridge | 五个主 Python 文件语法检查、依赖导入、`buddy.py --help` 通过 |
| Python 依赖一致性 | `uv pip check` 检查 21 个包，无不兼容依赖 |
| 重复构建和启动入口 | 从项目外目录调用 `start-simulator.cmd --headless ...`，报告 `ninja: no work to do`，截图及退出码 0 |
| 独立可执行文件 | 不加载开发环境即可运行 `agent-buddy-sim.exe --help`，退出码 0；非系统 DLL 依赖为旁边的 SDL2.dll |
| 原生窗口启动 | 输出 `SDL 2.32.10 video=windows scale=2`，窗口枚举确认 `Agent Buddy - Codex Desk (demo)` |
| 三分钟窗口运行 | `--duration 180` 正常退出，退出码 0；30–150 秒的 LVGL 内存样本保持一致 |
| 原始比例重启 | 通过 PowerShell 启动脚本再次运行 `--scale 1 --duration 2`，输出 `video=windows scale=1`，正常退出 |

自动测试覆盖会话独立性、LVGL pointer 点击切卡、详情打开/关闭、完成提醒清除、
计时、断线恢复、非法 JSON、UTF-8 和字体、400 次 UI 状态更新。
这些交互来自真实 LVGL 输入设备测试，不能等同于 Windows 桌面的人工鼠标/键盘验收。

## 桌面运行输出

```text
SDL 2.32.10 video=windows scale=2
LVGL 9.2.2 | 480x272 | demo only | 3 sessions
runtime=30s lvgl_used=60888 lvgl_peak=61832 frag=1%
runtime=60s lvgl_used=60888 lvgl_peak=61832 frag=1%
runtime=90s lvgl_used=60888 lvgl_peak=61832 frag=1%
runtime=120s lvgl_used=60888 lvgl_peak=61832 frag=1%
runtime=150s lvgl_used=60888 lvgl_peak=61832 frag=1%
Exited cleanly.
Simulator exit code: 0
```

这里只记录 LVGL 堆统计，未测量整个进程或图形驱动的内存。
未进行五分钟以上的稳定性验收。

## 验证范围

窗口自动化在首次获取窗口时等待应用授权超时，因此没有进行 Windows 窗口内的
人工鼠标、键盘、关闭按钮或精确客户区尺寸检查。原生窗口的定时退出已验证。

cJSON 上游的旧 CMake 最低版本声明会产生 deprecation warning，不影响当前构建。
现有 Cloud Linux 记录保留在 [validation.md](validation.md)，与本机记录分别维护。

当前仅为桌面模拟器及 bridge Python 开发环境。Arduino CLI、ESP32 core 交叉编译工具链
和开发板烧录尚未安装或验证；没有运行会注册 hooks、设置自启或烧录的 `buddy setup`。

本机截图位于忽略的 `simulator/screenshots/`：

![本机七状态及详情页](../screenshots/states.png)

复现命令见 [Windows 开发环境](../../docs/windows-dev.md)。

## 像素工作台 UI 更新

2026-11-17，在同一本机环境完成像素主题调整：暖白文字、薄荷绿执行状态、
琥珀色待确认状态、方角终端、角色网格场景与像素笔记本，以及点阵标题、编号和时钟。
主中文字体及 296 字符覆盖保持一致，新点阵字体使用 1bpp，自带无第三方依赖的生成器。

Windows 增量构建通过，七状态与详情页已重新渲染并按 480×272 原始画布检查。
现有两项 CTest 通过；交互检查额外覆盖了长详情的真实 LVGL 指针拖动滚动，
以及弹层遮挡底部会话卡时不会误切换会话。原生 SDL Windows 窗口以
`--auto --duration 12` 启动、自动演示并正常退出。

此次没有新增 Windows 桌面自动化授权；窗口内的鼠标、键盘人工验收范围仍与上文一致。
新预览保存在 [preview.png](preview.png) 和 [pixel-states.png](pixel-states.png)，
Cloud 原始验收的 `states.png` 保留原图。

![像素工作台的七状态与详情页](pixel-states.png)

## Agent Desk 与像素动画更新

2026-11-18，同一本机工具链。新版固定面向 JC4827W543C 的 480×272 横屏；默认夹具为 Codex / Claude / Codex 三会话。角色绘制已拆成无动态分配的 `pixel_animation.c`，180ms 一帧，离线停止动画。新增 34 个中文字符，16px / 24px 字库各覆盖 330 个字符，源字体固定版本和 SHA256 保持一致。

本次实际检查：

- CMake 增量构建通过，三项 CTest 全部通过。覆盖混合 provider、快照拒绝与失效、会话选择、计时冻结、错误恢复、实时提醒点击、LVGL 点击/拖动与字库；两角色各七状态逐帧检查缓冲区边界和动画变化。
- `test_desk_bridge.py` 的 11 项测试通过，包括真实钩子子进程到本机 HTTP、状态流、超时离线、敏感字段过滤与无桥接时静默退出。
- 合成 `SessionStart → UserPromptSubmit → PreToolUse(Edit)` 经过实际钩子、临时回环服务、原子快照进入 LVGL 实时画面。Claude 卡显示执行、修改文件、`Tool: Edit`、耗时；其他卡保持离线。模拟器和桥接均退出 0，没有留下服务。
- 缺失实时文件后恢复有效快照，只打印一次错误及一次恢复提示。
- SDL Windows 窗口自动演示运行 35 秒正常退出；30 秒样本 `lvgl_used=75032`、`lvgl_peak=75896`、`frag=0%`。这是 LVGL 堆样本，不是整机内存或长期稳定性结论。
- Codex、Claude 各七状态与详情页均以原生 480×272 渲染并目检。动态图由同一二进制逐帧导出，脚本见 `scripts/render_animations.py`。
- 两份 GIF 均为 480×272、30.24 秒；Codex 为 138,871 字节 / 105 编码帧，Claude 为 127,357 字节 / 102 编码帧。每份来自 168 个 180ms 原始帧，连续相同画面合并为较长停留；已检查眨眼、打字、待确认、庆祝及静止离线帧。

预览：[Codex 七状态](pixel-states.png)、[Claude 七状态](claude-states.png)、[Codex GIF](animations/codex-states.gif)、[Claude GIF](animations/claude-states.gif)。

当前 PATH 未发现 Claude CLI，未启动真实 Claude 账户会话；新桥接不自动绑定当前 Codex 应用。尚未把新版 LVGL 界面移植、烧录到 JC4827W543C，因此动画流畅度、触摸、屏幕方向和设备内存仍需上板验证。

## 主界面布局精简

2026-11-18，删除顶栏中的开发板型号与显示尺寸、动画窗口上下的 CLI 名称和编号，以及主内容区重复的项目文件夹与会话计数。动画窗口调整为 144×144，无文字；底部卡片保留会话身份与项目名。右侧状态标题上移，动作详情框增高至 66px，完成提醒的提示移到耗时行。淡化网格并统一留白，保留像素风格与全部交互。

增量构建及三项 CTest 通过，330 字符字体覆盖检查通过。重新渲染 Codex / Claude 的七状态及详情页，检查原生尺寸下的角色边界、状态文字、卡片与提示；PNG 预览和 GIF 均更新为本版布局。此次只变更 UI，未改动事件桥接或固件。

## Agent 品牌主题

2026-11-19，新增统一 `agent_theme.[ch]`：Claude 使用已核实的官方陶土橙、暖黑及浅米白；Codex 参考官方黑白视觉改为石墨灰/白色。像素角色、电脑、气泡、卡片、舞台、顶栏装饰和详情弹窗共同换色。主界面随选中的 Agent 切换；各底部卡片保持自己的品牌色，状态提示色独立。

增量构建、三项 CTest、330 字符覆盖检查通过。独立动画检查覆盖两种角色全部状态的缓冲区边界、活动帧变化、离线静止及品牌色；Codex 普通状态的角色颜色为灰阶，Claude 活动帧保留准确的 `#D97757`。原生尺寸的七状态与详情截图已检查，预览及 GIF 更新。本次未修改桥接、会话模型和固件；官方色值与衍生配色的区别见 [主题说明](provider-themes.md)。
