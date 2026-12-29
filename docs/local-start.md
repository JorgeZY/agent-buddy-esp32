# Agent Desk 本地启动

## 本地运行

在项目根目录打开终端。Windows 可以使用项目内的便携开发环境，入口为
`start-simulator.cmd`。完整命令与工具位置见 [Windows 开发环境](windows-dev.md)。

Linux / macOS 先安装 C/C++ 编译器、CMake ≥ 3.24 和 SDL2 ≥ 2.0.18 的开发文件。

```bash
bash simulator/scripts/run.sh
```

Windows：已准备的本地工具会由启动脚本自动加载，运行：

```powershell
.\simulator\scripts\run.ps1
```

迁移到新电脑时，可先安装 uv，再运行
`powershell -NoProfile -ExecutionPolicy Bypass -File tools/setup-dev.ps1`。
Visual Studio + vcpkg 也可作为工具链，见[模拟器文档](../simulator/README.md)。

演示模式无需账号或 API Key。首次配置需要联网从官方 GitHub 下载固定版本的
LVGL 9.2.2 和 cJSON 1.7.19，并验证归档 SHA256。

实时桌面预览使用 `start-agent-desk-live.cmd`。已经刷入 Agent Desk 固件的
JC4827W543C 可用 `start-agent-desk-usb.cmd` 接收同样的会话状态。
首次安装 Claude Code 插件、启动桥接和固件构建见 [Agent Desk 实时接入](claude-code-live.md)。
查看卡片、过滤离线会话和排查状态更新见[使用手册](使用手册.md)。

如本机暂时没有 SDL2 开发文件，可先验证无窗口模式：

```bash
cmake -S simulator -B simulator/build-headless -DAGENT_SIM_SDL=OFF
cmake --build simulator/build-headless --config RelWithDebInfo --parallel 4
```

单配置生成器的程序一般位于 simulator/build-headless/；
Visual Studio 生成器则位于其 RelWithDebInfo/ 子目录。
运行程序时加 --headless --snapshot preview.ppm 可导出 480x272 截图。

完整操作和依赖安装方法见[模拟器文档](../simulator/README.md)。
早期预览的验证结果及限制见 [Linux 验证](../simulator/docs/validation.md)和
[Windows 验证](../simulator/docs/windows-validation.md)。
