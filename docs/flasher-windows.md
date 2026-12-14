# Agent Desk Windows 刷写工具

用于 **JC4827W543C，ESP32-S3，480 × 272**。工具 v0.3.1 内置 Agent Desk v0.3.0 固件，与上一版的两个固件文件逐字节相同。只更换电脑时，如果屏幕已经是 v0.3.0，可以直接配置[桥接程序](bridge-windows.md)。

## 下载

- [Windows x64 整合包](https://github.com/JorgeZY/agent-buddy-esp32/releases/download/windows-v0.3.1/agent-desk-jc4827w543c-windows-x64.zip)包含图形刷写工具、v0.3.0 固件和桥接。请先完整解压，再双击根目录的 `AgentDeskFlasher.exe`，保留旁边的 `_internal` 文件夹。
- [单文件 AgentDeskFlasher.exe](https://github.com/JorgeZY/agent-buddy-esp32/releases/download/windows-v0.3.1/AgentDeskFlasher.exe) 自带刷写工具和固件，启动时会把运行库解压到临时目录。另需桥接时使用整合包。

两个版本都不要求另装 Python、Arduino IDE 或乐鑫下载工具。程序未做代码签名。公司电脑请遵守软件和外设管理要求，如遇拦截，可让 IT 根据[发行包校验值](https://github.com/JorgeZY/agent-buddy-esp32/releases/download/windows-v0.3.1/SHA256SUMS.txt)和源码核对。

![检测通过后的窗口，使用模拟端口数据](images/agent-desk-flasher.png)

## 原屏幕升级

1. 退出 Flash Download Tool、Agent Desk 桥接和其他串口监视器。用 USB 数据线连接屏幕。
2. 打开刷写工具，选择设备管理器中属于这块屏幕的端口，点 **检测设备**。需要时点「刷新」或按 F5。检测会使屏幕短暂重启，仅读取芯片、分区和应用区摘要。
3. 如果显示「已是 v0.3.0」，无需重复升级。若显示「设备检查通过」，先核对板型，再点击 **备份并升级**，核对确认框里的端口和设备尾号。串口信息能识别芯片与分区，无法识别屏幕型号。
4. 等待「写入与校验完成」，中途保持供电和 USB 连接。程序会请求复位。如屏幕仍在下载模式，松开 BOOT 后短按 RST，或重新上电。写后校验只确认 Flash 内容，请再看屏幕是否正常进入主界面。
5. 关闭工具。如需在新电脑接入 Claude Code，在解压后的 `agent-desk-bridge` 下打开 PowerShell，运行 `.\AgentDeskBridge.exe --install-claude-hooks`，重启 Claude Code 后双击桥接程序，选择端口。

### 写入范围和本地备份

| 操作 | 条件 | 写入范围 |
| --- | --- | --- |
| 检测设备 | 已选择串口 | 无 Flash 写入 |
| 备份并升级 | ESP32-S3，至少 4 MB，分区表与本项目的 4 MB 布局一致 | `0x10000` 起的应用镜像，保留设置和文件分区 |
| 完整重装 | 已确认同型号 4 MB 新板或需要整机恢复，另需输入「重装」 | 从 `0x0` 覆盖全部 4 MB，会清除原有分区、固件、设置和数据 |

两种写入都会先备份 Flash 的前 4 MiB 到 `%LOCALAPPDATA%\AgentDesk\Flasher\Backups` 下的独立目录，包括 `flash-0x0.bin` 和记录设备、范围及 SHA-256 的 `backup.json`。点击「打开备份」可查看。备份可能含私密设置，请妥善保管，排障时只分享检查过的文本日志。

重新连接时工具会核对芯片身份、容量和分区。安全启动、Flash 加密、安全下载、无法确认设备身份或备份失败均会中止。写入经过 esptool 摘要校验及逐字节回读。断连时不会自动改用其他端口续写。

### 常见问题

- **未发现串口**　检查 USB 数据线和 Windows 设备管理器，拔插后点刷新。
- **访问被拒绝**　先关闭其他占用串口的程序。若仍失败，复制日志并让 IT 检查端口和应用权限。
- **连接失败**　勾选「手动连接」。按住 BOOT，短按并松开 RST，再松开 BOOT。检查 COM 号，刷新后重新检测。手动模式每次连接前均需执行按键操作，包括检测通过后点「备份并升级」前。
- **分区不匹配**　暂缓升级并确认实际型号和分区。不要为了消除提示而选择完整重装。
- **备份失败**　检查本地磁盘空间、备份目录权限和 USB 连接。此时尚未开始覆盖固件。
- **写入或回读失败**　保留本次操作之前的备份和日志，恢复供电和连接，重新进入下载模式。中断后设备上的内容可能不完整。

[构建和离线测试](../flasher/README.md) · [乐鑫 esptool Python API](https://docs.espressif.com/projects/esptool/en/latest/esp32s3/esptool/scripting.html)
