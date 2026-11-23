# 本地启动说明

这是当前 Cloud 工作区的项目源码快照，包含新增的 Codex LVGL 模拟器。
字体、字体许可证、模拟数据、截图和验证文档均已包含。
未打包 Git 元数据、编译产物、日志、临时工具或下载缓存。

## 本地运行

当前 Windows 工作区已经补充项目内的便携开发环境，启动入口为根目录的
`start-simulator.cmd`。完整命令与工具位置见 [Windows 开发环境](docs/windows-dev.md)。

解压后，在本文件所在目录打开终端。先安装本机 C/C++ 编译器、
CMake >= 3.24 和 SDL2 >= 2.0.18 的开发文件。

Linux / macOS：

```bash
bash simulator/scripts/run.sh
```

Windows：已准备的本地工具会由启动脚本自动加载，运行：

```powershell
.\simulator\scripts\run.ps1
```

迁移到新电脑时，可先安装 uv，再运行
`powershell -NoProfile -ExecutionPolicy Bypass -File tools/setup-dev.ps1`。
Visual Studio + vcpkg 仍可作为另一种工具链，见 simulator/README.md。

不需要账号或 API Key。首次配置需要联网从官方 GitHub 下载固定版本的
LVGL 9.2.2 和 cJSON 1.7.19，并验证归档 SHA256。
不要复制 Cloud 上的 build 文件夹来代替本机编译。

如本机暂时没有 SDL2 开发文件，可先验证无窗口模式：

```bash
cmake -S simulator -B simulator/build-headless -DAGENT_SIM_SDL=OFF
cmake --build simulator/build-headless --config RelWithDebInfo --parallel 4
```

单配置生成器的程序一般位于 simulator/build-headless/；
Visual Studio 生成器则位于其 RelWithDebInfo/ 子目录。
运行程序时加 --headless --snapshot preview.ppm 可导出 480x272 截图。

完整操作和依赖安装方法见 simulator/README.md；
实际验收结果及限制见 simulator/docs/validation.md。
原压缩包的 Cloud Linux 验收见 simulator/docs/validation.md；新增的本机
Windows 验收见 simulator/docs/windows-validation.md。macOS 尚未验证。
源码中的参考基线为 461776971332713a48ac3b3c45f5f63cd35d6f75。
