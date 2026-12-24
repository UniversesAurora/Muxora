# 阶段 3：快捷键（菜单条件、键位预设）

**目的**：菜单能按条件显示；能一键换成熟悉的键位。语法和语义以 [设置与命令 §8](../design/settings-and-commands-design.md) 为准。

---

## 3.4 菜单与右键贡献的条件

**目标**：菜单项、命令面板条目、右键贡献可以按 `when` 显示或隐藏。

**涉及文件**：`command_registry.hpp`（`Command` 增加 `QString menuWhen;`，`ContextMenuPlacement` 增加 `QString when;`）、`commands/menu_description.cpp`（菜单）、`commands/panel_rows.cpp`（命令面板）、`window-system-lua/src/script_api.cpp`（`commands.register` 的描述字段）、`tests/menu_structure_test.cpp`、`tests/extension_api_test.cpp`。

**实现**：

1. `menuWhen` 为假时，主菜单和命令面板不显示该命令；`enabled` 仍决定是否可点。快捷键不受 `menuWhen` 影响（与 VS Code 的 `menus.when` 和 `keybindings.when` 分开一致）。
2. 求值时机沿用现有菜单的：根菜单在打开前，子菜单等打开的信号处理完再刷新（`quick/PopupMenuNode.qml`），因为询问宿主时工作区可能被销毁。
3. 右键贡献：`ContextMenuPlacement::when` 与现有 `contentType` 过滤同时生效。

**测试**：`menuWhenHidesItemsButKeepsShortcut`；右键贡献按 `when` 出现与消失；命令面板过滤。

---

## 3.9 键位预设

**目标**：可以一键导入 VS Code、Visual Studio、Windows Terminal、Xshell 风格的键位。

**实现**：预设是应用资源中的 JSONC 规则列表（`src/app/keymaps/*.jsonc`），导入时生成用户规则追加到 `keybindings.json`，并在文件中用注释标出导入来源和日期。导入前在界面中列出将新增和覆盖的绑定，确认后执行。每份预设只映射 Muxora 实际存在的命令，不存在的命令跳过并在列表中说明。

**测试**：每份预设中的命令 ID 都存在（防止命令改名后预设失效）；导入后再导入不产生重复规则。
