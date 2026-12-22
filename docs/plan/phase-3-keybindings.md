# 阶段 3：快捷键（菜单条件、编辑器）

**目的**：菜单能按条件显示；编辑界面能看清来源、条件和冲突。语法和语义以 [设置与命令 §8](../design/settings-and-commands-design.md) 为准。

---

## 3.4 菜单与右键贡献的条件

**目标**：菜单项、命令面板条目、右键贡献可以按 `when` 显示或隐藏。

**涉及文件**：`command_registry.hpp`（`Command` 增加 `QString menuWhen;`，`ContextMenuPlacement` 增加 `QString when;`）、`command_menus.cpp`、`command_dialogs.cpp`（命令面板）、`window-system-lua/src/script_api.cpp`（`commands.register` 的描述字段）、`tests/menu_structure_test.cpp`、`tests/extension_api_test.cpp`。

**实现**：

1. `menuWhen` 为假时，主菜单和命令面板不显示该命令；`enabled` 仍决定是否可点。快捷键不受 `menuWhen` 影响（与 VS Code 的 `menus.when` 和 `keybindings.when` 分开一致）。
2. 菜单在 `aboutToShow` 时求值（现有菜单已在打开时刷新启用状态，沿用该时机）。
3. 右键贡献：`ContextMenuPlacement::when` 与现有 `contentType` 过滤同时生效。

**测试**：`menuWhenHidesItemsButKeepsShortcut`；右键贡献按 `when` 出现与消失；命令面板过滤。

---

## 3.8 快捷键编辑器重做

> 界面规格以 [界面设计规范 §4.10](../design/ui-design-system.md#410-快捷键编辑器参照-vs-code-键盘快捷方式编辑器) 为准，并遵守 [界面标准](../plan.md#界面标准)。下文与规范冲突时以规范为准。

**目标**：对齐 VS Code 键盘快捷方式编辑器。

**涉及文件**：`src/settings/shortcuts_page.cpp`（现约 500 行，基于 `QTreeWidget`），拆分为 `shortcuts_model.{hpp,cpp}`（`QAbstractTableModel`）、`shortcuts_page.cpp`（界面）、`shortcut_capture.{hpp,cpp}`（现有 `ShortcutCapture` 类移出）；`tests/shortcut_settings_test.cpp`。

**实现**：

1. 模型：每行一条绑定（命令无绑定时一行空绑定），列：命令标题、命令 ID（隐藏列，可搜索）、按键、`when`、来源。用 `QSortFilterProxyModel` 过滤。命令数量上千时不创建逐行控件。
2. 搜索语法：普通文字匹配标题和 ID；`@source:user|default|extension`；`@command:<id>`；`@when:<text>`；按键录入模式（工具栏按钮切换，复用现有“按键查询”）。
3. 行操作（右键菜单和工具栏按钮）：修改按键、修改条件（行内编辑，用 `WhenExpression` 即时校验并标出错误位置）、删除、重置为默认、复制命令 ID、显示相同按键。
4. 冲突显示：同一序列在同一来源下有多条且条件可能同时为真（无法判定时视为可能）时，在按键列显示警告图标和提示。
5. 顶部按钮：打开 `keybindings.json`（用户文件，交给宿主处理：模块发信号，应用打开文件或内置编辑器）、显示默认绑定（只读 JSON，模块生成）。
6. 键盘操作：`Enter` 修改按键、`Ctrl+K Ctrl+E` 修改条件（只在页面获得焦点时生效，使用 `when: "keybindingsEditorFocus"`）、`Delete` 删除。

**测试**：保留现有 `shortcut_settings_test` 的全部断言（它们针对行为而不是控件类型的部分）。依赖 `QTreeWidget` 具体结构的断言，改成在新界面上检查同一行为。新增：过滤语法、`when` 编辑与校验、冲突标记、重置。

---

## 3.9 键位预设

**目标**：可以一键导入 VS Code、Visual Studio、Windows Terminal、Xshell 风格的键位。

**实现**：预设是应用资源中的 JSONC 规则列表（`src/app/keymaps/*.jsonc`），导入时生成用户规则追加到 `keybindings.json`，并在文件中用注释标出导入来源和日期。导入前在界面中列出将新增和覆盖的绑定，确认后执行。每份预设只映射 Muxora 实际存在的命令，不存在的命令跳过并在列表中说明。

**测试**：每份预设中的命令 ID 都存在（防止命令改名后预设失效）；导入后再导入不产生重复规则。
