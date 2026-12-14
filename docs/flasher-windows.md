# Agent Desk Windows 刷写工具

**v0.4.0 支持自己选固件。** 保存一份 [AgentDeskFlasher.exe](https://github.com/JorgeZY/agent-buddy-esp32/releases/download/windows-v0.5.0/AgentDeskFlasher.exe) 即可离线使用。后续发布兼容的 ESP32-S3 固件时，只需要下载固件包。新文件不会替换内置的 Agent Desk v0.3.0。

- [单文件 EXE](https://github.com/JorgeZY/agent-buddy-esp32/releases/download/windows-v0.5.0/AgentDeskFlasher.exe) 适合已有桥接和自己编译固件的电脑。启动时会将运行库解压到临时目录。
- [Windows x64 整合包](https://github.com/JorgeZY/agent-buddy-esp32/releases/download/windows-v0.5.0/agent-desk-jc4827w543c-windows-x64.zip) 包含工具、JC4827W543C 固件和桥接。完整解压，保留 `_internal`，双击根目录的 `AgentDeskFlasher.exe`。
- [独立固件 ZIP](https://github.com/JorgeZY/agent-buddy-esp32/releases/download/windows-v0.5.0/agent-desk-jc4827w543c-firmware.zip) 可以直接在「选择固件」中打开。仅更换电脑时，已有 v0.3.0 的屏幕可以直接配置[桥接程序](bridge-windows.md)。

两个版本都无需另装 Python、Arduino IDE 或 Flash Download Tool。EXE 未做代码签名。公司电脑上请遵守软件和外设管理要求，遇到拦截请让 IT 根据[哈希值](https://github.com/JorgeZY/agent-buddy-esp32/releases/download/windows-v0.5.0/SHA256SUMS.txt)和源码核对。以下截图使用模拟端口和示例数据。

![选择外部应用后，先核对端口、地址和设备](images/agent-desk-flasher.png)

## 已有屏幕升级

1. 先退出桥接、Flash Download Tool 和串口监视器。用 USB 数据线连接屏幕，选择对应的 COM 口，必要时按 F5 刷新。波特率可选 115200、230400、460800、921600，建议从默认的 115200 开始。
2. 点击 **选择固件** 或按 Ctrl+O，打开新固件 ZIP，选 **应用升级**。也可直接选择应用 BIN，或把一个文件拖到 EXE 图标上启动。确认界面显示的是所选文件、大小、地址和 SHA-256 前缀。未选文件时使用内置 v0.3.0。
3. 点 **检测设备**。检测会短暂重启屏幕，仅读取芯片、容量、分区和目标区域摘要。工具可以识别 ESP32-S3，屏幕型号和引脚配置需要自行核对。显示「所选内容已一致」时，可跳过刷写。
4. 核对 COM 口、设备尾号和写入范围，点击 **备份并升级** 并确认。等到出现「写入与校验完成」，期间保持供电和 USB 连接。写后校验只确认 Flash 内容，仍需观察屏幕是否启动。必要时松开 BOOT 后短按 RST。
5. 关闭刷写工具，再打开桥接。新电脑初次配置 Claude Code 时，在 `agent-desk-bridge` 目录运行 `.\AgentDeskBridge.exe --install-claude-hooks`，重启 Claude Code 后双击桥接程序。

![从同一个发行 ZIP 选择应用升级或合并镜像](images/agent-desk-flasher-choice.png)

## 选择文件和方式

| 选择 | 行为 | 适用情况 |
| --- | --- | --- |
| 应用 BIN | 从 `0x10000` 更新应用，保留其他分区 | 原机升级。应用分区必须从此处开始且足够大 |
| 合并 BIN | 从 `0x0` 起覆盖镜像范围，包括引导程序和分区表，需输入「重装」 | 新板或整体恢复。可能清空设置和数据 |
| 自定义地址 | 分别指定 1 至 32 个 BIN 和起始地址，需输入「写入」 | 多文件编译产物、其他应用槽、指定数据分区 |
| JSON | 读取本地方案、ESP-IDF 的 `flasher_args.json` 或项目的 `manifest.json` | 自动导入文件和地址，清单中的命令不会执行 |
| 方案 ZIP | 载入事先保存的文件、模式与地址，核对 SHA-256 | 固定版本、离线使用或换电脑 |
| 原设备备份 | 打开 `backup.json`，核对原芯片和容量，需输入「恢复」 | 回到上一次的固件与设置 |

应用 BIN 和合并 BIN 依据内部镜像结构识别。Agent Desk 发行 ZIP 中同时存在两种镜像时会弹出选择框。普通压缩包请先解压后选 BIN 或清单。仅使用来源可信且符合板型的文件，校验和只能验证内容一致性。

**兼容范围**　Windows x64，ESP32-S3，4 / 8 / 16 / 32 MiB Flash，标准 ESP-IDF 分区表位于 `0x8000`。内置升级要求原版分区表，内置「完整重装」只用于 JC4827W543C 4 MB 版。外部方案按实际分区、容量和镜像检查。工具不会自动切换 OTA 启动槽，也不会改变镜像中的 SPI 参数。使用其他芯片、非标准布局或加密镜像时，请使用匹配的工具。启用安全启动、Flash 加密或安全下载的设备会被拒绝。

## 自定义多文件方案

1. 点击 **自定义地址**，选择 **添加 BIN**，可以多选。工具会建议部分常见文件的地址。优先依据构建输出或随附刷写清单核对每一个地址。
2. 选中一行输入十六进制地址，点击 **修改地址** 或按回车。`10000` 和 `0x10000` 表示同一地址。点击 **替换文件** 可保留该行地址换一个 BIN。只保留本次要写入的行。
3. 点击 **使用方案**，检查总大小和日志。地址必须按 `0x1000` 对齐，擦除扇区不能重叠。应用必须位于应用分区起点，数据须落在单个数据分区内。方案包含分区表时，会按新表核对其余文件。
4. 点 **检测设备**，再点 **备份并写入**。确认框会列出所有文件、地址、大小和 SHA-256 前缀。核对后输入「写入」，再按确认按钮。不同的分区布局会影响设备启动，请勿照抄示例地址。

![编辑多个 BIN、修改偏移或替换单个文件](images/agent-desk-flasher-editor.png)

![自定义写入前的范围确认和防误触输入框](images/agent-desk-flasher-confirm.png)

## 保存一次，反复使用

在主窗口按 **Ctrl+S** 或点击 **保存方案**。选择本地 BIN 时有两种保存方式。

- **JSON 跟随编译结果**　保存到所有 BIN 所在的共同目录或其上级目录。JSON 只记录模式、相对路径和地址。以后重新编译到同一路径，在窗口中按 **Ctrl+R** 重新载入，或下次直接打开 JSON。文件名变化时可以「替换文件」后再保存。
- **ZIP 固定一个版本**　包含本次选择的全部 BIN、地址和校验值。原文件改变也不会影响 ZIP。把 ZIP 和 EXE 一起带到另一台电脑即可。直接从 ZIP 导入的文件只能另存为 ZIP，若想跟随本地编译，先解压并选择本地 BIN。

每次载入保留当时的文件内容。磁盘文件之后改变，工具仍使用本次载入的版本，直到重新载入。每次重新载入、改动方案、换串口或调整波特率都要重新检测。文件载入失败会禁用写入，需重新选择有效文件，或明确点击「使用内置固件」。

![保存包含镜像的 ZIP 或记录相对路径的 JSON](images/agent-desk-flasher-save.png)

## 备份和恢复

- 检测后可以点 **仅备份**，将整片 Flash 保存到本机。每次写入前也会自动备份。工具在 `%LOCALAPPDATA%\AgentDesk\Flasher\Backups` 下为每次操作建立单独的目录，点击 **打开备份** 即可查看。
- 请完整保留 `backup.json` 和 `flash-0x0.bin`。备份可能含有私密设置，请妥善保管。分享排障日志前先检查内容。工具不会上传固件、备份或日志。
- 恢复时点击 **恢复备份**，选择原目录中的 `backup.json`。工具检查镜像长度、校验值、芯片身份和容量。重新检测后选 **备份并恢复**，输入「恢复」确认。恢复前会另外备份当前内容。旧版工具产生的 4 MiB 备份只恢复其覆盖范围。
- 重新连接时会核对设备身份、容量、方案和分区。备份失败会中止写入。外部方案只写有差异的区域，保留末尾扇区中未指定的字节，然后校验摘要并逐字节回读。断连后不会自动换端口续写。

![只允许在原设备上恢复备份](images/agent-desk-flasher-restore.png)

## 常见问题

- **未发现串口**　检查数据线和设备管理器，重新连接后刷新。多个相似端口时需手动选择。
- **访问被拒绝**　先关闭占用串口的程序，仍失败时请联系 IT 核实应用和串口权限。
- **连接失败**　勾选「手动连接」。按住 BOOT，短按并松开 RST，再松开 BOOT。检查 COM 号并刷新。手动模式下每次连接前都需执行按键操作，包括检测后准备写入或仅备份时。
- **分区不匹配**　确认目标板、固件类型、容量和分区表。请勿用完整重装解决连接问题。
- **备份失败**　检查磁盘空间、备份目录权限、USB 连接，降低波特率重试。
- **写入或回读失败**　保留刷写前的原始备份和日志。中断后设备上的内容可能不完整，恢复供电和连接后重新进入下载模式，核对文件再重试。

[构建、方案格式与离线测试](../flasher/README.md) · [乐鑫分区表](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/partition-tables.html) · [esptool 刷写说明](https://docs.espressif.com/projects/esptool/en/latest/esp32s3/esptool/basic-commands.html)
