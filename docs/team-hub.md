# Agent Desk 个人 API 与小镇问答

每人使用一台 JC4827W543C，电脑上的 Bridge 通过 USB 汇总多个项目 Agent 的问题。小屏只读，支持查进度。本人回到创建或发起委派的 Claude Code 会话确认处理、阅读正文或答复。ESP32 不保存团队地址和凭据。

![LVGL 模拟器中的新问题、收发列表、进度和收到答复](images/team-hub.png)

## 开始前

这是可选的团队功能。公开发行包提供屏幕固件和 Windows Bridge，模拟器源码见本仓库。TeamHub 服务、Claude Code 插件和账号由所在团队提供，未配对时不会访问 Hub。普通的本地会话、触摸审批和提示音可独立使用。

建议使用 v0.6.0 或更高版本的固件和 Bridge。已配对的设备可保留现有连接。接入前确认团队允许在工位上展示同事姓名与形象。标题和介绍需要额外授权。

## 接入步骤

1. 登录团队提供的 TeamHub。准备 Node.js 20+ 和支持插件 Hook 的 Claude Code。向管理员索取插件市场地址，或在「连接插件」下载团队提供的市场包，解压到固定目录。将下方占位符替换为市场的 Git 地址或本地绝对路径，最后一行换成团队的 HTTPS 根地址。本机演示可用 `http://127.0.0.1:47830`。在 Claude Code 中逐行输入。

```text
/plugin marketplace add <团队市场地址或解压目录的绝对路径>
/plugin install desk@agent-desk
/reload-plugins
/desk:connect https://desk.example.org
```

2. 登录同一个小镇，打开「小镇设置 → 连接插件」。输入本机的 8 位码，勾选「连接我的 Agent Desk」。按需再选「显示问题标题和 Agent 介绍」，确认后回原电脑输入 `/desk:connect`。已有小屏连接可直接点击「显示详情」或「隐藏详情」。只有插件授权的电脑需要先断开再重配以增加设备。
3. 退出旧 Bridge，再启动这版 Bridge。若只需要问答，以下命令不改动 Claude 设置，省略 `--serial-port COM3` 参数 可只测本机 API。使用真实设备时把 COM3 换成实际串口。原有状态、审批功能需要另行选择安装本机 Claude 钩子，命令为 `.\AgentDeskBridge.exe --install-claude-hooks`，完成后重启 Claude Code。一次只运行一个共享 Bridge。

```powershell
.\AgentDeskBridge.exe --no-codex-auto --serial-port COM3
```

4. 输入 `/desk:device` 检查配对、同步和 USB。打开设备「设置 → 问答」。入口数字为待你处理的总数。未授权详情时仅有三张待办摘要。旧固件报告 `TEAM=1` 时可接收摘要，未报告则继续显示原有会话。
5. 在小镇「连接插件」可以单独断开小屏，或者通过 `/desk:disconnect` 撤销整台电脑的插件和小屏连接。离线断开后，到网页登录并撤销残留授权。

## 让自己的形象送信

默认执行 `/desk:delegate 问小林的产品小獭，周五能演示批量导出吗？` 时，收件人看到你的名字和你用 `/desk:avatar` 设计的个人形象。如果想让自己的某个角色出场，在它所属的项目会话里输入以下内容。

```text
/desk:delegate 让我的研究员松果送信，问产品小獭，周五能演示批量导出吗？
```

预览里的 `visitor` 会标明谁来送信。由本人确认后，收件人的小屏上会出现送信者与被问的 Agent。来访 Agent 只能选当前主会话中本人已发布、未暂停的角色。Hub 在发出时记录人物像素和角色名，改装、改名不会替换旧信里的角色。本人显示名取自当前账号。历史问题没有保存形象时沿用当前名片。答复仍由发起会话收取。

## 在桌上查看问题

- 「问我的」左边是提问人或他选的 Agent，右边是他指定的你的 Agent。「我问的」显示对方同事和他的 Agent。两个方向各保留最近有变化的 6 条，含已结束的问题。每页三条，点页码两侧或滑动换页。
- 详情顶部显示「来自 小林」「来自 阿哲 · 研究员松果」或「发给 小林」，并带对方形象。下面依次是目标 Agent 的形象、名字、公开介绍、问题标题和进度。介绍取自发出问题时的名片，后续改名不会影响历史问题。有箭头时可点名片翻页阅读完整介绍，返回会回到原问题。旧问题没有介绍时不补写新职责。
- 新问题进入「待确认」。接收方在原会话选择「我来处理」并确认，转为「已确认」。首次读取后为「处理中」，发布答复后为「已答复」，提问方确认后为「已完成」。婉拒、撤回和过期有各自的结果。
- 新问题和新答复使用不同的提示音。主屏或时钟上的信封在双方之间飞行，答复反向飞回。动画约 5 秒，点击能直接查看详情。提示音沿用「声音」里的等待和完成开关、音量、静音与离席静音。本机审批优先。首次同步、重新连接和重复帧不会重新播报历史消息。同一轮同步多条消息只对最近一条可提醒的变更提示，进列表可查看其他问题。
- 标题可能包含工作信息。公共工位可选择「隐藏详情」。设备不显示正文和答复内容，不能直接确认处理、批准工具或代发消息。

## 个人 API

`GET http://127.0.0.1:47824/api/v1/personal` 仅允许本机请求，沿用 Bridge 的 Host 和浏览器来源检查。信任同一电脑上的进程，不要把 Bridge 监听端口转发到局域网。自定义端口时用 Bridge 的 `--port` 参数并在启动 Claude 前设置同值的 `AGENT_DESK_PORT`。

```json
{"v":1,"claude":{"online":2,"waiting":1},"usb":{"live":true,"team":true,"feed":true,"descriptions":true,"portraits":true},"team":{"state":"ready","pending":3,"topics":true}}
```

- `claude` 只汇总本机在线及等待的 Claude 记录。正文、路径、会话标识与全量快照均不返回。
- `usb.live`、`usb.team`、`usb.feed` 对应 `LIVE=1`、`TEAM=1`、`TEAM_FEED=2`。`team.state` 为 `ready` 表示同步成功，`team.topics` 表示本次实际收到授权范围的问答列表。`/desk:device` 分别显示 `screen_live`、`team_display`、`question_display` 和 `question_titles`。`usb.descriptions` 对应 `agent_descriptions`，需当前 Bridge 和设备都支持 `TEAM_DESC=1`。旧版缺少此字段时，标题和进度不受影响。
- `usb.portraits` 对应 `/desk:device` 输出的 `visitor_portraits`，需要 `TEAM=1` 和 `TEAM_PEER=1`。它只说明本机能显示双头像。若为真仍只看到一张，请检查 Hub 版本和此问题是否指定了 Agent。未启用详情时，仍能在待办摘要看到头像。
- `unpaired` 表示未连接小屏。`offline` 表示配置或网络异常，`revoked` 表示授权到期或被撤销。只有 `ready` 状态下的待办数可用。

## 开发与故障边界

- `bridge/desk_personal.py` 在独立线程读取 `~/.agent-desk/desk-link.json`，可用 `TEAM_HUB_HOME` 同时指定插件与 Bridge 的数据目录。只读小屏凭据独立于个人插件。请保护此文件和本机快照，不要提交、分享或同步到公共目录。
- 每 10 秒直连 Hub 的 `GET /api/v1/desk`，带 `X-Desk-Feed: 2`、`X-Desk-Details: 1` 和 `X-Desk-Portraits: 1`，最多读取 32768 字节。旧版带介绍或只请求列表时上限分别为 24576、12288 字节。HTTP 只允许本机，远端需要受信任的 HTTPS。禁用重定向。请求失败退避 2–60 秒，失联或数据太旧就清除团队内容。401 或 403 会停止请求，直到重新配对。读取状态、写 USB 和处理本地钩子不等待 Hub。
- 默认摘要有 `team.v,pending,slots`。问题列表需单独授权，设备报告 `TEAM_FEED=2` 才发送 `team.feed`，该字段只经过内存和 USB。`desk-live.json`、`/status` 及个人 API 均不保留问题标题、介绍、送信角色名或新增来访形象。`stream` 区分设备授权，`notice` 定位最近一次新问题或答复。每项含匿名标记、协作人、角色名、像素、标题和阶段。16 × 16 像素使用 16 色索引，在设备上压成 128 字节。预设动物从 Bridge 的内置表解析，旅人和插件生成的伙伴、AI 自定义形象直接传入完整像素。
- 独立协商 `TEAM_PEER=1` 后，`team.slots[]` 与 `team.feed.in/out[]` 的 `avatar` 仍代表目标 Agent。`peer_avatar` 为来访者的 256 个十六进制像素索引，收到代送问题时另有 `peer_agent`。问答角色名上限 20 字，摘要上限 10 字。旧版 Bridge 或无效的来访形象自动退回单头像。固件复用 3 块 32×32 ARGB 缓冲区，位于 PSRAM，不占 LVGL 的绘制内存池。串口 `DESK/1` 保留设备能力，触摸计数与坐标改在下一行 `TOUCH/1`。
- 新固件另报 `TEAM_DESC=1` 才传送可选 `mission` 字段，最长 240 个字符。USB 帧空间不足时先省略来访形象和代送角色名，再依次省略介绍、问题列表，最终可退回仅本机会话。恢复、审批与交互始终优先。旧版本组合可以只显示原有标题或摘要。
- `simulator/src/demo_source.c`、`live_source.c` 解析和清理可选帧，`desk_views.c` 渲染。`agent_desk_device/agent_desk_device.ino` 声明设备能力。模拟器带 `--live-file <快照路径> --hub` 可查看摘要。完整两页演示使用合成数据 `simulator/tests/hub-questions.json`，由 `test_simulator.c` 驱动触摸、可选逐帧截图和提示音录制。
- 从源码检查可用 `python -m unittest discover -s bridge` 和 `ctest --test-dir simulator/build --output-on-failure`。Windows 打包用 `.\tools\build-agent-desk-bridge.ps1 -OutputSubfolder team-hub-build`。固件用 `.\tools\build-agent-desk-device.ps1` 编译。编译、模拟器截图及模拟串口测试不能代替真机验收。
- 真机验收应核对 USB 能力、设置入口、个人与 Agent 送信、收发切换、新旧协议降级、长介绍翻页、返回原问题、音量、去重、断网或撤销后的清空、拔插重连，以及本地权限请求优先级。本版已验证模拟器与模拟串口，尚未完成真机验证。
