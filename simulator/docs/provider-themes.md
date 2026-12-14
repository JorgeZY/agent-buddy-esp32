# Agent 工具主题

主卡片的像素角色与右侧项目信息并排展示。点右上角的齿轮，在[设置首页](../../docs/使用手册.md#设置和主题)点「主题」，可预览并选择「双子」「胖橘」「山狸」和「墨团」。选择即时生效，设备和桌面模拟器各自保存选择。

## 色彩依据

| 工具 | 品牌依据 | 本项目的深色界面适配 |
| --- | --- | --- |
| Claude Code | Claude 官方强调色 `#D97757`、深色 `#141413`、浅色 `#FAF9F5` | 陶土橙角色与边框、暖黑背景、暖灰卡片和浅米色正文 |
| Codex | 项目原有 Codex 蓝 `#5783F4` | 蓝色角色与边框、深蓝背景和卡片、浅蓝白正文 |

Claude 主界面使用官方陶土橙 `#D97757`、暖黑 `#141413`、米白 `#FAF9F5` 和用于次要文字的中灰 `#B0AEA5`。[Claude 官方色彩示例](https://platform.claude.com/docs/en/manage-claude/oauth-apps/linked-billing/link-button) · [Anthropic 品牌指南](https://github.com/anthropics/skills/blob/main/skills/brand-guidelines/SKILL.md)

Codex 主题采用项目旧版像素角色使用的 `#5783F4`。OpenAI Academy 的 Codex 页面使用蓝紫渐变，可以作为视觉参考。[项目原有色值](../../agent_buddy/codex_pet.h) · [OpenAI Academy Codex](https://openai.com/academy/codex/)

中间层背景、网格、阴影和高光均为本项目为像素屏绘制的衍生色，不属于官方设计 token；像素角色沿用项目造型，没有添加或重绘官方商标。

## 切换规则

- 默认主题「双子」随选中的会话切换主画面、动画场景、顶栏和详情弹窗的配色及角色。
- 「双子」时钟使用统一的深炭灰表盘，Claude 与 Codex 的像素角色保留各自的配色。
- 橘猫「胖橘」、狸花猫「山狸」和熊猫「墨团」使用各自的角色和全局配色。会话卡片上的工具名称使用对应工具的强调色，较亮的边框标明当前选中的会话。
- 「双子」的 Claude 主界面在真机上使用校色前的输出，其余画面使用 Gamma 1.35 校正。模拟器预览使用主题设计色。
- 普通执行、思考、就绪使用工具主色；等待为琥珀色、错误为红色、完成为绿色、离线为灰色。品牌边框不会被状态色覆盖，角色离线时静止并变灰。
- 暂停演示后，界面保留当前状态，角色动画继续播放。

统一配色位于 `src/agent_theme.[ch]`，界面和角色动画共用。

![Codex 与 Claude 主题对照](layout-preview.png)

动态图：[Codex](animations/codex-states.gif) / [Claude](animations/claude-states.gif)。
