# 参与开发

提出问题时请说明触发步骤、预期和实际结果；窗口问题另附 Windows 版本、屏幕缩放和窗口布局。自动化助手还要遵守 [AGENTS.md](AGENTS.md)。

## 开始修改

1. 按 [开发环境](docs/development.md) 建立构建，新克隆的仓库执行一次 `git config core.hooksPath tools/hooks`。
2. 读 [代码规范](docs/code.md)、[测试](docs/testing.md) 和涉及的 [产品设计](docs/README.md#产品设计)。
3. 先写用例还是先写功能，修缺陷怎么写用例，见 [测试](docs/testing.md#什么时候写)。

## 提交改动

**一个提交只做一件事**：能用一句话说清，单独回退不会带走别的改动。实现、测试和因它而变的文档放在同一个提交；顺手发现的无关改动另外提交，哪怕只有一行。提交前用 `git diff --staged` 核对。不提交 `out/`、SDK、本机路径、凭据和排查用的临时文件。

只用 rebase 或快进，保持线性历史，不产生合并提交。远程只推送 `main`。

### 提交信息格式

参考 [Linux 内核提交规范](https://www.kernel.org/doc/html/latest/process/submitting-patches.html#the-canonical-patch-format)：标题以“改动范围”开头，后接冒号和一句祈使句英文摘要，保持单行，尽量不超过 70 个字符，最多 75 个字符（含范围前缀）。

标题后空一行再写正文。提交说明是这个项目唯一的历史记录，要让后来的人不看别处就明白：改了什么行为，为什么这样做、放弃了什么做法，实际跑了哪些检查和关键数字，还有什么没验证。小改动两三句就够。正文按单词在 75 列以内硬换行，段落之间空一行，不依赖展示页面的自动折行。`Fixes:`、`Link:`、`Signed-off-by:` 等标签行保持完整，不受正文折行宽度限制。

```text
window-system/chrome: Offer three caption button orders

Body: what changed for the user, why, and which checks actually ran.
```

| 前缀 | 范围 |
| --- | --- |
| `window-system` | `modules/window-system/` 整体或跨多个部分的改动 |
| `window-system/<部分>` | 只涉及其中一部分时使用：`model`（布局模型与事务）、`quick`（Quick 呈现：窗口、面板、控件）、`chrome`（标题、工具条、窗口控制按钮、状态栏）、`frame`（Windows 原生窗口框架与命中）、`docking`（拖动、停靠与浮窗）、`tabs`（标签栏与标签列表）、`sidebar`（收纳条与临时面板）、`commands`（命令与快捷键）、`settings`（设置页）、`persistence`（布局保存与恢复）、`style`（主题、字体、圆角等外观数据）、`tests`（多个套件共用的测试改动） |
| `glass-ui` | `modules/glass-ui/` |
| `lua` | `modules/lua-runtime/`、`modules/window-system-lua/` 和 Lua 接口 |
| `app` | `src/app/` 与 `src/workspace_host/` |
| `terminal`、`ssh`、`sftp`、`sessions`、`x11`、`editor`、`theme` | 对应的业务模块；`terminal` 含 `modules/terminal-core/`、`modules/terminal-view/`、`src/terminal/`、`src/completion/` 和 `src/devices/` |
| `control`、`mcp` | `src/control/`；`src/mcp/` 和 `src/app/ai_*`，即 AI 程序的接入 |
| `build` | CMake、构建、打包与部署脚本 |
| `test` | 测试基础设施、测试脚本与基准测试（某个模块自己的测试随该模块的前缀） |
| `third-party` | `third_party/` 中的依赖 |
| `docs/design` | 设计文档 |
| `docs/plan` | 计划与步骤 |
| `docs` | 跨多类文档或文档入口 |
| `repo` | 仓库规则与元数据：`AGENTS.md`、本文件、`.gitignore` 等 |
| `release` | 版本发布准备 |
| `treewide` | 涉及整个仓库、无法归入一个范围的改动 |

规则：

- 按改动的主要部分选一个前缀；代码改动连同它的测试和文档使用代码的前缀。两个范围同等重要时可写 `lua, window-system:`，不写三个以上，此时应拆分提交。
- 子范围只在改动确实限于该部分时使用，拿不准就用上一级。
- 提交钩子按上表检查前缀。新增业务模块时先在上表加入它的前缀。`fix`、`perf`、`refactor` 说的是改动种类，不是范围，不用。

自有代码按仓库的 MIT 许可证发布。引入第三方代码时保留来源和原许可，并更新 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
