# Windows 本地开发环境

以下命令从仓库根目录运行。新环境先按 [重建开发环境](#重建开发环境) 准备便携工具和 Python 依赖。

## 安装范围

开发工具和下载缓存保存在项目的 `.tools/`，Python 虚拟环境位于
`bridge/.venv/`，两者均已加入 Git 忽略规则。环境脚本只修改当前终端的
环境变量，不修改系统 PATH。

| 工具 | 版本或位置 |
| --- | --- |
| LLVM MinGW UCRT x64 | 20261104，`.tools/llvm-mingw-20261104-ucrt-x86_64/` |
| SDL2 MinGW x64 | 2.32.10，`.tools/SDL2-2.32.10/` |
| Python | uv 管理的 3.12，`.tools/python/` |
| CMake | 3.31.10，`bridge/.venv/Scripts/` |
| Ninja | 1.13.0，`bridge/.venv/Scripts/` |
| LVGL / cJSON | 9.2.2 / 1.7.19，由 CMake 下载并校验 SHA256 |
| bridge 依赖 | `bridge/requirements.txt` |

便携工具来自 [LLVM MinGW 官方发布](https://github.com/mstorsjo/llvm-mingw/releases/tag/20261104)
和 [SDL2 官方发布](https://github.com/libsdl-org/SDL/releases/tag/release-2.32.10)，
安装脚本固定下载地址及 SHA256。不需要 Visual Studio 或全局 MSYS2。

## 启动与构建

在项目根目录双击 `start-simulator.cmd`，或在 PowerShell 中执行：

```powershell
.\simulator\scripts\run.ps1
.\simulator\scripts\run.ps1 --auto
.\simulator\scripts\run.ps1 --scale 1
```

脚本自动加载本地工具，首次配置后保留依赖缓存。数字键 1–7 切换状态，
空格播放或暂停，点击底部卡片切换会话，D 查看详情。

只构建和运行检查：

```powershell
. .\tools\dev-env.ps1
cmake -S simulator -B simulator/build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build simulator/build --parallel 4
ctest --test-dir simulator/build --output-on-failure
python simulator/scripts/generate_fonts.py --check
python simulator/scripts/render_states.py --binary simulator/build/agent-buddy-sim.exe
```

截图生成在 `simulator/screenshots/`，可直接运行的程序位于
`simulator/build/agent-buddy-sim.exe`。构建时自动将 SDL2.dll 复制到程序旁。

如 PowerShell 阻止执行本地脚本，可使用项目提供的 `.cmd` 启动器，
或仅为这次进程使用 `powershell -NoProfile -ExecutionPolicy Bypass -File ...`。

## Python bridge

依赖已安装到项目虚拟环境，可以独立调用：

```powershell
.\bridge\.venv\Scripts\python.exe bridge/buddy.py --help
.\bridge\buddy.cmd --help
```

此环境准备过程不执行根目录的 `setup.ps1`；它会进一步注册工具 hooks、
配置开机启动并尝试连接/烧录硬件。模拟器的运行不依赖这些步骤。

模拟器默认使用演示数据。Agent Desk 真机固件的构建工具见 [真机说明](claude-code-live.md#构建设备固件)，原版 Agent Buddy 固件的构建见 [使用手册](使用手册.md)。

## 重建开发环境

需要已有 [uv](https://docs.astral.sh/uv/) 和网络连接：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/setup-dev.ps1
```

脚本复用已经安装的工具和下载缓存，不需要管理员权限。实际检查结果见
[本机验证记录](../simulator/docs/windows-validation.md)。
## Agent Desk 实时状态

运行 `start-simulator.cmd` 查看 Codex 和 Claude Code 的七状态像素动画。安装用户钩子后，运行 `start-agent-desk-live.cmd` 打开实时预览，或运行 `start-agent-desk-usb.cmd` 将状态发往 JC4827W543C。每页显示三张卡，最多保留 30 条会话。安装和连接步骤见 [实时接入说明](claude-code-live.md)。

