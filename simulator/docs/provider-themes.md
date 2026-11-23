# Agent 工具主题

主卡片的像素角色与右侧项目信息并排展示。主题随选中的会话切换。

## 色彩依据

| 工具 | 品牌依据 | 本项目的深色界面适配 |
| --- | --- | --- |
| Claude Code | Claude 官方强调色 `#D97757`、深色 `#141413`、浅色 `#FAF9F5` | 陶土橙角色与边框、暖黑背景、暖灰卡片和浅米色正文 |
| Codex | 项目原有 Codex 蓝 `#5783F4` | 蓝色角色与边框、深蓝背景和卡片、浅蓝白正文 |

Claude 的准确色值来自 [Claude 官方品牌示例](https://platform.claude.com/docs/en/manage-claude/oauth-apps/branding-samples)：示例 CSS 明确给出标志填充 `#D97757`，深色背景 `#141413`，深色模式文字 `#FAF9F5`；[Anthropic 官方品牌指南](https://github.com/anthropics/skills/blob/main/skills/brand-guidelines/SKILL.md)还给出次要灰色 `#B0AEA5`。这里采用的是 Claude / Anthropic 品牌色，并非声称 Claude Code CLI 只有一种官方终端主题。

Codex 主题采用项目旧版像素角色使用的 `#5783F4`。OpenAI Academy 的 Codex 页面使用蓝紫渐变，可以作为视觉参考。[项目原有色值](../../agent_buddy/codex_pet.h) · [OpenAI Academy Codex](https://openai.com/academy/codex/)

中间层背景、网格、阴影和高光均为本项目为像素屏绘制的衍生色，不属于官方设计 token；像素角色沿用项目造型，没有添加或重绘官方商标。

## 切换规则

- 点击会话卡片，主画面、动画场景、顶栏和详情弹窗随当前 Agent 切换主题。
- 每张会话卡片使用对应工具的配色。较亮的边框标明当前选中的会话。
- 普通执行、思考、就绪使用工具主色；等待为琥珀色、错误为红色、完成为绿色、离线为灰色。品牌边框不会被状态色覆盖，角色离线时静止并变灰。
- 暂停演示后，界面保留当前状态，角色动画继续播放。

统一配色位于 `src/agent_theme.[ch]`，界面和角色动画共用。没有新增网络请求、账号配置或设备侧功能。

![Codex 与 Claude 主题对照](layout-preview.png)

动态图：[Codex](animations/codex-states.gif) / [Claude](animations/claude-states.gif)。
