# Agent Desk · JC4827W543C 像素界面

面向 **JC4827W543C 电容触控版**，按 **480×272 横屏**设计 Codex / Claude Code 会话界面。独立 CMake 工程固定 **LVGL v9.2.2**，默认窗口为 2 倍显示。普通启动使用演示数据。实时模式通过本机桥接接收 Codex 和 Claude Code 状态，支持最多 30 条会话记录。

桌面模拟器与 JC4827W543C 的 Agent Desk 固件共用界面源码。设备版的构建和 USB 串口接入见 [真机说明](../docs/claude-code-live.md#jc4827w543c-真机)。

![LVGL 原始分辨率预览](docs/preview.png)

在实时模式下可用 `--hub` 直接查看「设置 → 问答」。保护标题的磁盘快照只有待办摘要。双向问题、详情与提示音使用合成数据 `tests/hub-questions.json`，由 `simulator-behavior` 测试驱动。设置环境变量 `AGENT_HUB_CAPTURES` 指向现有空目录，可以录制动画帧和声音。详见 [Team Hub 接入与测试](../docs/team-hub.md)。

主卡片左侧展示像素角色，右侧显示会话名、状态、本轮耗时和动作摘要。未命名时显示项目名。断线时，计时区标注「断线前耗时」。

默认演示在顶栏显示「模拟中」。第一个会话可查看 Codex 压缩前后的上下文比例。第二个会话「界面布局」模拟 Claude 日志，点主卡进度条，把 `1m` 切到 `200k`，可看到同一笔 `70.2k` 输入从 `7%` 变成 `35%`。点「详情 → 工具记录」选择一次调用。第三个会话可查看尚未收到采样时的提示。开启自动播放或按数字键更换状态时，演示命令和工具记录会一起更新。

顶栏左侧的「运行」「待确认」「出错」统计筛选范围内所有页的在线会话。「运行」包括思考和执行。点计数会跳到对应会话所在的页并选中它，再点可循环查看同类会话。当前选中的卡片右上角有一条亮色标记。跳转只切换会话。支持交互的 USB 设备可点「审批」「回答」或「待处理」，桌面模拟器只读。

主卡左右滑动会依次选中可见的 Claude Code 和 Codex 会话，跨页自动跟随，首尾循环。多个同名的 Claude 终端在卡片上标注四位短标识。

| Claude Code 主面板 | 当前上下文 |
| --- | --- |
| ![主卡与小队入口](docs/claude-dashboard.png) | ![上下文与压缩变化](docs/claude-usage.png) |
| **像素小队** | **会话街景** |
| ![主会话与子代理](docs/claude-squad.png) | ![亮窗定位会话](docs/session-afternoon.png) |
| **离席中** | **离席回顾** |
| ![离席计时](docs/desk-away.png) | ![一次回顾](docs/desk-review.png) |

点「详情」查看单次调用。「工具记录」按行列出本轮最近五次调用，点一行就能查看对应的调用详情。只有一个可见的 Claude 会话时，主面板显示当前命令，底部优先显示前两次调用。有子代理时，点角色进入像素小队。主卡上的[上下文进度条](docs/context-home.png)优先显示 Claude 状态栏读数，只有本机日志时[按参考窗口估算](docs/context-tokens.png)。Codex 使用日志中的窗口大小。没有采样时仍可点开。[数据接入](../docs/claude-code-live.md#上下文状态栏)

| 工具结果和时长 | 改动文件 |
| --- | --- |
| ![工具记录](docs/claude-tools.png) | ![改动文件](docs/claude-files.png) |

有结果时显示成功或失败，耗时以 Claude Code 上报为准。「改动文件」按成功写入的时间倒序列出最近五个不同路径，单会话可以直接点左下角进入。新一轮开始时清空。项目没有工具记录时，底部可查看今日完成轮次和 Token 总量。

底部每页最多三张会话卡，会话名称、状态和耗时各自占用固定区域。没有保存名称的会话显示目录名。会话超过三条时可横滑卡片区，也可点顶栏的翻页箭头。用顶栏的「全部／仅在线」切换离线会话的显示。翻页保留已选的主会话，点另一张卡可以切换。当前会话被筛选隐藏时，界面切换到可见会话或空状态。

主题随当前 Agent 自动切换。Claude 使用官方陶土橙 `#D97757` 与暖色中性灰，Codex 使用项目原有的蓝色 `#5783F4` 与深蓝背景。底部卡片分别保留自己的工具配色，等待、错误和完成各有提示色。色值来源与衍生色范围见 [Agent 工具主题](docs/provider-themes.md)。

| 状态 | 像素动画 |
| --- | --- |
| 思考 | 点阵跳动；Claude 显示思考气泡 |
| 执行 | 笔记本终端、交替敲键、闪动光标 |
| 待确认 | 问号、挥手；提示回到原终端 |
| 本轮结束 | 举手、跳跃或彩纸 |
| 出错 | 短促抖动、叉号眼睛 |
| 就绪 | 眨眼、视线变化 |
| 离线 | 灰色静止角色 |

角色以 32×39 像素绘制、整数 3 倍放大到 96×117，180ms 更新一帧。动画不分配动态内存，只重绘发生变化的区域。打开全屏详情后，背后的角色暂停重绘。查看 [Codex 动图](docs/animations/codex-states.gif) / [Claude 动图](docs/animations/claude-states.gif)。

在 Windows 上，`start-simulator.cmd` 打开演示，`start-agent-desk-live.cmd` 打开实时预览，`start-agent-desk-usb.cmd` 将实时状态发往设备。安装 Claude Code 插件和连接设备的步骤见 [实时接入说明](../docs/claude-code-live.md)。

点右上角的设置按钮，再选「Token 用量」，可以切换最近 7 天和 30 天，查看各模型的每日用量、累计用量与占比。大数字用 `k`（千）或 `m`（百万）缩写，最多保留一位小数。点按或横滑柱状图可查看指定日期的用量，再点同一天或选「返回汇总」即可回到周期合计。模型选择栏按当前周期的用量排序，显示各模型的用量和占比。也可以点图例直接查看对应模型。实时模式需通过 `--claude-history` 或 `--codex-auto` 开启对应日志统计，演示模式使用示例数据。

## 构建和启动

需要 C/C++ 编译器、CMake ≥3.24、SDL2 ≥2.0.18 的开发文件。首次配置会从官方 GitHub 下载 LVGL 9.2.2 和 cJSON 1.7.19，两个归档均检查 SHA256；生成的字体已经随源码提供，普通构建不需要 Node.js 或字体工具。再次构建使用本地依赖缓存。

### Linux

Debian / Ubuntu 的依赖安装命令（需要本机管理员权限）：

```bash
sudo apt-get update
sudo apt-get install build-essential cmake ninja-build libsdl2-dev
```

在仓库根目录运行：

```bash
./simulator/scripts/run.sh
./simulator/scripts/run.sh --scale 1
./simulator/scripts/run.sh --auto
```

等价的独立构建命令：

```bash
cmake -S simulator -B simulator/build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build simulator/build --parallel 4
./simulator/build/agent-buddy-sim
ctest --test-dir simulator/build --output-on-failure
```

需要正常的 X11 / Wayland 桌面会话。SDL 可能在没有桌面时自行选择 `offscreen`；终端会打印实际使用的 `video=` 后端。要确认窗口确实打开，在 X11 环境可显式设置 `SDL_VIDEODRIVER=x11`，同时保留该桌面已有的 `DISPLAY`、`XAUTHORITY`。

### macOS

```bash
brew install cmake ninja sdl2
./simulator/scripts/run.sh
```

若 CMake 未找到 Homebrew 的 SDL2，先执行 `export CMAKE_PREFIX_PATH="$(brew --prefix sdl2)"`。此平台尚未实际构建验收。

### Windows / PowerShell

本工作区已补充便携版 LLVM MinGW、SDL2、CMake、Ninja 和 Python 环境，
直接运行根目录 `start-simulator.cmd` 或：

```powershell
.\simulator\scripts\run.ps1
.\simulator\scripts\run.ps1 --auto
.\simulator\scripts\run.ps1 --settings
.\simulator\scripts\run.ps1 --sound-settings
.\simulator\scripts\run.ps1 --radar-demo
.\simulator\scripts\run.ps1 --street-time 07:30
```

启动脚本会自动加载项目内的工具；重建环境、只编译和测试等命令见
[Windows 开发环境](../docs/windows-dev.md)，本机结果见
[Windows 验证记录](docs/windows-validation.md)。

若希望使用 Visual Studio 工具链，请在未安装上述便携工具的 checkout 中，
安装 Visual Studio 2022 的「使用 C++ 的桌面开发」组件、CMake，以及官方 [vcpkg](https://github.com/microsoft/vcpkg)，再运行：

```powershell
# VCPKG_ROOT 指向已完成 bootstrap-vcpkg.bat 的 vcpkg 目录
& "$env:VCPKG_ROOT/vcpkg.exe" install sdl2:x64-windows
cmake -S simulator -B simulator/build -A x64 "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"
.\simulator\scripts\run.ps1
.\simulator\scripts\run.ps1 --scale 1
ctest --test-dir simulator/build -C RelWithDebInfo --output-on-failure
```

构建会把 SDL2 DLL 复制到可执行文件旁；Visual Studio 生成器的程序位于
`simulator/build/RelWithDebInfo/`。Visual Studio/vcpkg 组合尚未实际运行验收。

## 交互

| 操作 | 结果 |
|---|---|
| 点击底部会话卡 | 切换到对应 Codex / Claude 会话，状态、详情、耗时独立 |
| 横滑主卡 | 切换上一条或下一条可见会话，自动翻页 |
| 横滑底部卡片区或点击顶栏左右箭头 | 浏览其他会话页，保留当前选中的会话 |
| 点击顶栏「全部／仅在线」 | 切换离线和空卡片的显示 |
| 点击「详情」 | 查看最近一次调用，长命令可在弹层内滚动 |
| 点击「工具记录」 | 浏览本轮最近五条摘要，点一行展开对应调用 |
| 点击「改动文件」 | 查看本轮 Claude Code 编辑工具成功写入的最近五个路径 |
| 点击「今日用量」或「TODAY」 | 查看跨客户端的用量趋势，返回时恢复主屏 |
| 点击「上下文」或进度条 | 查看最近 12 次变化。只有 Claude 日志时可切换 `1m` / `200k`，收到上报比例后显示上次压缩前后的读数 |
| 点击「小队」角色 | 查看主会话和子代理，选择工位可切换工具预览，横滑翻页 |
| 设置页「街景」 | [早上、中午、下午和夜晚](../docs/使用手册.md#会话街景)随本地时间切换。按会话名定位亮窗，未命名时显示项目名，横滑翻页 |
| 设置页「离席」 | 「我回来了」进入回顾，选择一项只定位会话。「设置 → 回顾」可继续查看，点「完成」结束 |
| 设置页「雷达」 | 查看目标，标定座位，开关自动离席。详见[雷达说明](../docs/使用手册.md#毫米波自动离席) |
| 设置页「声音」 | 拖动音量、切换静音和离席静音，分别设置待确认、出错和本轮结束提醒。每行可试听 Codex 和 Claude 的提示音 |
| R（使用 `--radar-demo` 时） | 初始模拟有人。确认入座后从主屏按 R，持续约 15 秒无目标会进入离席，再按 R 模拟回座打开回顾。模拟器和设备使用同一 LD2450 帧解析器 |
| 设置页「主题」 | 查看四种像素预览。点选立即生效，点「返回设置」回到设置首页 |
| 点击弹层「关闭」或 Esc | 关闭详情。在设置的子页面按 Esc 返回上一级 |
| C 或设置页「显示时间」 | 打开全屏时钟，点「今日 Token」查看用量，轻点其他位置退出 |
| 数字键 1 / 2 / 3 / 4 / 5 / 6 / 7 | 演示模式切换 thinking / working / waiting / done / error / idle / offline |
| 空格 | 演示模式开始或暂停自动状态切换；角色动画持续运行 |
| D | 打开或关闭详情 |
| 窗口关闭按钮 | 释放 LVGL、SDL 和窗口资源，正常退出 |

时钟显示电脑的本地时间，小时和分钟各自翻页。「双子」有打盹的 Claude 和 Codex，「胖橘」有猫和毛线球，「山狸」有狸花猫和飞蛾，「墨团」有熊猫和竹枝。

在「设置 → 空闲时钟」选择 30 秒、1 分钟（默认）、5 分钟或手动。桌面窗口和设备各自记住选择。主界面没有思考、执行、待确认或待处理请求时开始计时。查看详情、设置和用量时暂停自动切换。任务恢复或收到审批请求时，自动时钟会退出。点时钟上的「今日 Token」可打开用量图，点「返回」回到时钟。

| 设置首页 | 主题子菜单 |
| --- | --- |
| ![时间、街景、离席与常用设置](docs/settings.png) | ![主题预览和当前选择](docs/settings-themes.png) |

用 `--sound-settings` 可直接打开[声音设置](docs/settings-sound.png)。桌面版通过 SDL 播放与设备相同的本地合成音。演示模式可用数字键 3、5、4 触发待确认、出错、本轮结束。实时模式按快照变化提醒。桌面偏好和设备偏好独立保存，同时运行时可在其中一端静音。无窗口模式只渲染界面，不打开音频设备或改写偏好。

时钟底部按电脑本地日期显示 Claude Code 和 Codex 的任务完成数和 Token 用量合计。正常完成一轮计一个任务。Token 取自本机日志记录的输入和输出用量，包含缓存用量。大数字用 `k`（千）或 `m`（百万）缩写，最多保留一位小数。`--` 表示当前日期的数据尚未收到。

默认演示暂停，初始三个会话分别为执行、待确认、完成。暂停只停止自动事件推进，连接中的活动耗时和角色动画仍继续。数字键只影响选中的会话。窗口缩放保持逻辑比例并留黑边，鼠标坐标同步换算。

自动演示每个会话间隔约 5–6.4 秒独立推进：

`空闲 → 思考 → 执行 → 待确认 → 恢复执行 → 本轮结束 → 新一轮思考 → 执行 → 工具报错 → 恢复执行 → 断线 → 重新连接 → 本轮结束`。

`done` 只表示本轮回复结束。`error` 不代表 Agent 永久停止，后续事件可以恢复到 `working`。待确认必须回到真实终端处理，本模拟器没有批准命令的功能。

## 无窗口渲染和检查

无窗口模式直接使用 LVGL 软件渲染，完全不初始化 SDL。截图输出标准 RGB **P6 PPM**，可用 ImageMagick 或 Pillow 转成 PNG。无需 DISPLAY，也可单独关闭 SDL 依赖：

```bash
cmake -S simulator -B simulator/build-headless -G Ninja -DAGENT_SIM_SDL=OFF
cmake --build simulator/build-headless --parallel 4
./simulator/build-headless/agent-buddy-sim --headless --state working --snapshot working.ppm
./simulator/build-headless/agent-buddy-sim --headless --session 2 --details --snapshot details.ppm
./simulator/build-headless/agent-buddy-sim --headless --street-time 16:30 --snapshot street.ppm
ctest --test-dir simulator/build-headless --output-on-failure
```

要检查小内存下的交互和局部刷新，可单独构建一份使用 320 KiB LVGL 内存池和 16 位颜色的模拟器。

```bash
cmake -S simulator -B output/panel-check -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DAGENT_SIM_SDL=OFF -DAGENT_SIM_DEVICE_LIMITS=ON
cmake --build output/panel-check --parallel 4
ctest --test-dir output/panel-check --output-on-failure --timeout 40
```

`panel-partial-redraw` 用 480×16 像素的 RGB565 缓冲区拼接屏幕，逐帧对比局部刷新和整屏重绘，覆盖四套主题、两个客户端、七种状态和时钟唤醒。此测试在面板校色和总线传输前取样。实际触控延迟和刷屏耗时仍需在设备上测量。

一次导出七种状态和详情页，生成原始尺寸 PNG 与拼图（Python 3，无第三方 Python 依赖）：

```bash
python3 simulator/scripts/render_states.py --binary simulator/build/agent-buddy-sim
python3 simulator/scripts/generate_fonts.py --check
# 原始尺寸的两套七状态动图，需要 Pillow
python3 simulator/scripts/render_animations.py --binary simulator/build/agent-buddy-sim
```

用 `--street-time HH:MM` 直接打开指定时间的街景。可分别试 `07:30`、`12:00`、`16:30` 和 `21:00`。预览只固定本次街景的时间，点「返回」后恢复本机时间。该选项与 `--details` 和 `--settings` 互斥。

命令行还支持 `--fixture FILE.json`、`--live-file SNAPSHOT.json`、`--duration SECONDS`、`--auto`、`--state STATE`、`--session 1|2|3`、`--details`。`--animation-frame N` 可导出确定的动画帧，仅能与无窗口演示截图组合。五分钟运行示例：

```bash
./simulator/build/agent-buddy-sim --auto --duration 300
./simulator/build-headless/agent-buddy-sim --headless --auto --duration 300
```

每 30 秒打印 LVGL 当前占用、峰值和碎片率。`--duration` 使用实际单调时钟，未加速。可选内存检查构建：`-DAGENT_SIM_SANITIZE=ON`（GCC / Clang）。

## 数据、时间和线程边界

- `src/agent_model.[ch]` 定义最多 30 条会话、七种状态、UTF-8 字段、计时与提醒逻辑。
- `src/agent_ui.[ch]`：纯 C LVGL 标签、可点击卡片、角色 canvas 和详情层；对象创建一次，通过文字、样式、canvas 像素及位置更新。
- `src/demo_source.[ch]`：默认读入 `fixtures/multi-agent-demo.json`，生成模拟事件；原 Codex 三会话夹具仍可用。
- `src/live_source.[ch]`：每 500ms 读取原子 JSON 快照，按 provider + session ID 保持选择，超过 10 秒无新快照即冻结耗时并断线。启动、解析错误与恢复会在终端去重提示。
- `src/pixel_animation.[ch]`：两种角色、七种状态的纯 C 像素动画，独立于 LVGL，可复用到设备端。
- `src/agent_theme.[ch]` 定义工具主色、深蓝与暖色背景及状态提示色，供 UI 和动画共用。
- `src/platform.[ch]`：单调时钟、LVGL 显示 / 指针后端、SDL 窗口与键盘事件、PPM 导出。
- `src/main.c`：单线程事件循环；所有 LVGL 调用均在此 UI 线程或其同步回调中进行。后续网络/串口工作线程应只提交复制的数据事件到有界队列，由此线程消费。

演示数据由三条 `demo=true` 的会话组成。实时快照包含 `generated_at_ms`、首页三条 `sessions`、可选的 `overflow_sessions`。实时项均为 `demo=false`，最多 30 条，按工具与会话标识校验唯一性。可选的 `session_name` 和目录字段 `project` 各最多 127 个 UTF-8 字节，界面优先显示 `session_name`。缺失的项目、动作和详情分别显示未知项目、未知和暂无详情。缺失或 `null` 的耗时显示 `--:--`，`connected=false` 显示断线。错误输入保留上一次有效快照。动作最多 255 字节，命令和详情 4095 字节。

活动时间使用 `CLOCK_MONOTONIC`（Windows 使用 `QueryPerformanceCounter`）。thinking / working / waiting 累计时间；idle / done / error / offline 冻结。断线时显示「断线前耗时」，不暗示数据仍然实时；恢复连接或工具错误恢复后接着累计。idle/done 进入新一轮 thinking/working 时归零。不会把工具执行失败转换成 `done`。

## 中文字体与动态文字

标题、编号与时钟额外使用项目内绘制的 **7px / 14px、1bpp 点阵 ASCII 字体**，
源码为 `fonts/agent_pixel.c`。字体生成器只依赖 Python 标准库，必要时运行
`python simulator/scripts/generate_pixel_font.py` 即可重新生成；普通构建直接使用已生成的 C 文件。

正文和标题使用 **16px / 24px、4bpp** 字库，顶栏开关、计数和页码使用 **12px** 字库。字形来自固定为 `Sans2.004` 的 Noto Sans CJK SC Regular。`fonts/coverage.json` 记录源字体 SHA256、转换器版本和码点，`fonts/corpus.txt` 用于检查正文和标题的实际字形覆盖。[版权说明](fonts/NOTICE.txt) [字库许可证](fonts/OFL.txt)

字库覆盖全部静态中文、示例项目名、可打印 ASCII 和常用标点。会话名称和问答标题额外使用 **16px / 2bpp** 字库作为回退，覆盖 GB2312 的 6,763 个汉字。其它动态内容可经 `fonts/extra.txt` 扩充字形覆盖。遇到缺字时，显示层用 `?` 占位，快照仍保留原文。

```bash
# 仅重新生成字体时需要 Node.js / npm。脚本首次下载官方字体并校验 SHA256。
python3 simulator/scripts/generate_fonts.py
python3 simulator/scripts/generate_fonts.py --check
```

转换器固定 `lv_font_conv@1.5.3`。生成脚本收集 `src/*.[ch]`、fixtures、`bridge/desk_bridge.py` 和 extra.txt 的字符。正文预览按真实字体宽度截断，追加 `...`；每次截断保留完整 UTF-8 字符。完整详情自动换行，包含未知字时仍按上述替换规则显示。

## 历史验收记录

验证日期：2026-11-17（Asia/Shanghai）；工作机为 Cloud Linux，不是用户个人电脑。参考仓库基线 `461776971332713a48ac3b3c45f5f63cd35d6f75`，开始时工作树干净，项目与父目录未发现 AGENTS.md。所有新增实现集中在本目录，未改动固件和 bridge。

实际环境：Debian 13.6 x86_64、GCC/G++ 14.2.0、CMake 3.31.10、Ninja 1.13.0、SDL 2.32.4、X11 Cloud 桌面。由于工作机没有系统包安装权限，CMake/Ninja 装在 `/tmp/agent-buddy-tools` 的 Python venv；SDL 开发包从 Debian 官方 `libsdl2-dev_2.32.4+dfsg-1_amd64.deb` 解压到 `/tmp/agent-buddy-deps/sdl2`，链接系统已有的同版本 SDL 库。此临时目录仅用于本次验证，用户本机按上方正常安装命令即可。

- [Linux 模拟器验收记录](docs/validation.md)
- [Windows 模拟器和桥接验收记录](docs/windows-validation.md)

## 小屏问答测试

`hub-device-tests` 使用正式 LVGL 页面和指针事件验证确认开始、翻页、来源、退回、重放防护和确认发送。测试数据只在本机内存中。设置 `AGENT_HUB_CAPTURES` 为已有目录可保存 PPM 截图。用 `ctest --test-dir simulator/build -R hub-device-flow --output-on-failure` 单独运行。`--wire` 只供隔离的跨仓库测试使用，普通模拟器不向真实服务提交操作。
