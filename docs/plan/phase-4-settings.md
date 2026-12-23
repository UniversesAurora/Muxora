# 阶段 4：设置（schema、生成式界面、持久化）

**目的**：设置项由声明驱动：模块、应用、Lua 都通过同一个注册表声明设置；设置页从声明生成；用户值统一保存在 `User/settings.json`（JSONC），布局文件只存结构。

**阶段约束**：

- 每类数据放在哪个文件按 [数据存放](../design/data-storage-design.md#现有数据) 的表格。
- 模块不读写文件。注册表只保存“值”和“是否修改过”，由宿主负责持久化。
- 设置与布局的读写同步切换，遵守 [当前配置格式约束](../code.md)。

---

## 4.1 设置注册表的其余部分

`window_system/settings_registry.hpp` 里的 `SettingsRegistry` 由 `WindowManager::settings()` 给出：应用声明设置，设置页列出它们，`src/app/user_preferences.cpp` 让它们和 `settings.json` 保持一致。还缺：

1. **需要确认的变更**（供 7.4m 的 `ssh.config.syncAppSessions` 使用）：定义里加可选的确认函数，确认之前值不变，设置页显示“待确认”；拒绝时把 `settings.json` 里的值改回。
2. 类型：字符串列表、颜色。有设置要用时再加。
3. 单独恢复默认值。

**测试**：拒绝后值和文件都是原来的；等确认时再改一次，前一次的确认作废。

---

## 4.3 设置页由声明生成

> 界面规格以 [界面设计规范 §4.9](../design/ui-design-system.md#49-设置页参照-vs-code-设置编辑器) 为准，并遵守 [界面标准](../plan.md#界面标准)。注意规范要求设置 ID 不在每行常驻显示（放进齿轮菜单），控件放在说明下方。

**涉及文件**：`src/settings/settings_page.{hpp,cpp}`、`settings_view_options.cpp`、`settings_tab_appearance.cpp`；新建 `src/settings/setting_editors.{hpp,cpp}`（各类型控件工厂）；测试 `tests/pane_settings_test.cpp` 等使用设置页的测试。

**实现**：

1. 控件工厂：`QWidget* createEditor(const SettingDefinition&, SettingsRegistry&, QWidget* parent)`：
   - `Boolean` → `ThemedCheckBox`；`Enum` → `ThemedComboBox`，用定义的默认值调用 `setDefaultData()` 标出默认项（现有设置页已按 `WindowBehavior{}`／`TabAppearance{}` 的默认值标出）；`Integer`／`Number` → 现有主题数字框；`String` → `QLineEdit`；`StringList` → 列表加“添加／删除”按钮；`Color` → 色块按钮加 `QColorDialog`；`Json` → 现有 `tabs.colors` 使用的多行编辑框，失焦时校验。
   - 定义里指定了 `editor` 时用对应控件：`SliderWithNumber` 用现有的 `IntegerSlider`，标题长度这几项（`0–1000` 的滑条）照此声明。
   - 控件的 `objectName` 使用设置 ID；同步更新按对象名查找控件的测试，不建立旧对象名映射。
2. 有特殊交互的设置（`window.visibility.*` 的四个开关属于当前窗口，`workbench.language` 需要 `TranslationManager`）用“自定义编辑器”注册：`registerSettingEditor(id, factory)`，设置页优先使用。
3. 每行布局：标题、ID（灰色小字）、说明、控件；修改过的行在左侧显示 2 像素的强调色竖条，行尾齿轮按钮菜单：“重置此设置”“复制设置 ID”“复制为 JSON”。有了修改标记和重置之后，删掉说明里“默认隐藏”“默认开启”这类写默认值的句子（目前还有三处复选框说明）。
4. 搜索：普通文字匹配标题、说明、ID、标签；`@modified` 只显示修改过的；`@id:<前缀>`；`@tag:<标签>`。保留分类树、点击定位和随滚动同步的现有行为。
5. 顶部增加“打开 settings.json”按钮：模块发出信号 `settingsFileRequested()`（在 `WindowManager` 上），由宿主决定打开方式。
7. 注册表增删设置（例如 Lua 重载）时，设置页增量更新对应行，不重建整页；滚动位置和搜索词保留。

**测试**：所有现有设置页测试通过（同步使用设置 ID 查找控件）。新增：每种控件类型修改后注册表值正确；外部修改注册表后控件同步；`@modified` 过滤；重置；新增和删除设置时页面增量更新。

---

## 4.4 切换语言不用重新启动

界面语言切换后立即换成新语言：现在各处文字在创建时就定下来了，随 [8.27](phase-8-ui-quality.md#827-整体界面重做) 的新界面一起做。

---

## 4.5 Lua 与应用声明设置

**涉及文件**：`window-system-lua/src/script_api.cpp`（`settings.get`／`settings.update` 现有实现）、`lua-guide.md`、`src/app/main.cpp`。

**实现**：

1. Lua 新增 `muxora.settings.register{ id=..., type=..., default=..., title=..., description=..., enum={...} }`。ID 必须以 `user.` 或脚本名前缀开头，不能覆盖内置设置；脚本卸载时注销定义，值保留在未知值表中。
2. `settings.get`／`settings.update` 改为读写注册表，使用当前设置 ID，并同步更新脚本调用方和指南。
3. 应用自己的设置（例如以后的 `terminal.*`、`ssh.*`）在应用入口或对应业务模块中声明，所有者为 `muxora`。`keyboard.commandsToSkipContent`（字符串数组）接到 `WindowManager::setCommandsToSkipContent`。

**测试**：`window-system.lua` 中新增注册、读取、更新、卸载后值保留；非法定义被拒绝。

---

## 4.6 配置文件（Profile，后续）

在 4.1–4.5 稳定后再设计。要点：一个 Profile 是一组 `settings.json`、`keybindings.json`、`init.lua` 和布局的组合，位于 `User/profiles/<name>/`；切换时整体替换注册表值、绑定和脚本，窗口布局可选是否切换。写成独立设计文档后再拆步骤。

**状态**：未开始（需要设计）。

---

## 4.7 配置文件的智能提示

**目标**：在内置编辑器中编辑 `settings.json`、`keybindings.json`、主题文件时，像 VS Code 一样补全键和值、悬停显示说明、标出未知或错误的设置（[内置编辑器设计 §5](../design/text-editor-design.md#5-编辑配置文件时的智能提示)）。

**前置**：5.2（编辑器）、`modules/jsonc`（要加上按位置查路径）、4.1（设置注册表）、3.1（上下文键）、2.2（颜色主题与颜色注册表）。

**涉及文件**：新建 `src/editor/plugin/json_language_service.{hpp,cpp}`、`src/app/config_schemas.{hpp,cpp}`（从注册表生成结构描述）、测试 `src/app/tests/json_language_service_test.cpp`。

**实现**：

1. **结构描述**：JSON Schema 的一个子集（`type`、`properties`、`enum` 加 `enumDescriptions`、`default`、`description`、`deprecationMessage`、`items`、`additionalProperties`）。`config_schemas` 在第一次需要时从设置注册表、命令注册表（含参数说明）、上下文键列表、颜色注册表生成，并在注册表变化时失效。
2. **定位**：用 `modules/jsonc` 得到光标所在的路径（例如 `["window.newTabPosition"]` 或 `[3, "command"]`）以及光标处于键、值还是空位置。
3. **补全**：按路径在结构描述中找到可用的键或值；插入完整的 `"键": 值`（值为默认值并选中）；`keybindings.json` 中 `command` 的值补全命令 ID（显示命令标题），`key` 的值补全按键名称，`when` 的值补全上下文键和运算符。
4. **悬停说明**：键和值的标题、说明、类型、默认值、当前生效值。
5. **诊断**：未知设置 ID 以灰色样式加提示；类型或取值错误用波浪下划线；JSON 语法错误；废弃的设置用删除线并提示替代项。解析在停止输入 200 毫秒后进行，大文件在后台线程解析。
6. **快速修复**：未知设置名按编辑距离给出最接近的已知名称，`Ctrl+.` 替换。

**测试**：每个功能在三种文件上的数据驱动用例；注册表新增设置后补全立即包含它；诊断的出现与消失；10 MiB 的 JSON 文件中输入不卡顿（解析不在界面线程）。
