# 数据存放

程序要保存的每一种数据放在哪个文件、为什么。文件怎么加载、校验和写入见 [设置与命令](settings-and-commands-design.md#4-作用域加载与写入)。

## 有哪些文件

**全局设置集中在一个文件，自建会话一会话一文件，快捷键和机器运行状态另存。** 不把所有内容堆进一个大 JSON，也不把每个设置项拆成一个文件。

```text
<UserConfigRoot>/
├── settings.json                 # 全局用户设置，JSONC
├── keybindings.json              # 用户快捷键覆盖，JSONC
├── sessions/
│   ├── catalog.json              # 分组、顺序等目录元数据，带版本的 JSON
│   └── items/<session-id>.json    # 每个自建会话，JSONC
└── ssh-alias-overrides.json       # 仅别名附加设置，JSONC

<LocalStateRoot>/
├── window-layout.json            # 窗口及工作区恢复，带版本的严格 JSON
├── runtime.json                  # 少量最近操作及界面状态，严格 JSON
└── transfers.json                # 有界任务记录，严格 JSON
```

Windows 用户配置目录建议为 `%APPDATA%\Muxora\User`，机器状态目录为 `%LOCALAPPDATA%\Muxora\State`。由路径服务通过 Qt 标准路径能力求值，不硬编码用户名或盘符；Windows 可以用 `AppDataLocation` 的 roaming 路径承载用户文件，状态使用 `StateLocation`。后续 macOS／Linux 使用对应标准配置及状态位置，公共服务只接收解析后的根目录。[QStandardPaths](https://doc.qt.io/qt-6/qstandardpaths.html)

默认值由应用内配置定义提供，命令可打开只读的默认设置及默认快捷键视图，不复制一整套默认值到用户文件。缓存、日志和临时文件不混入用户设置；导出用户配置时可独立选择会话，不默认携带机器窗口坐标或任务历史。

## 新增的数据放哪里

按下面的顺序判断，第一条符合的就是答案，并在同一提交里把它加进 [现有数据](#现有数据) 的表：

1. **只在本次运行有用**，例如输入法状态、悬停、未完成的拖动：不保存。
2. **密码、口令、令牌等机密**：不写进这些文件，交给系统凭据存储或外部来源（例如 SSH agent）。私钥按 [SSH 私钥存放设计](ssh-key-storage-design.md) 放 `~/.ssh` 或 Muxora 保管库。
3. **用户在设置里明确选的值**，用户可能手改、备份或带到另一台电脑：`settings.json`，用 `<区域>.<名称>` 形式的设置 ID，在设置定义里声明；阶段 4 之前按现有方式加进设置页，并记进阶段 4 的 ID 表。按键规则这类成列表的用户数据有专门的文件（`keybindings.json`）。
4. **用户创建、数量不定、各有生命周期的对象**，例如自建会话：一个对象一个文件，放在 `User/` 下对应目录。
5. **程序跟着用户的操作记下的工作区状态**：窗口、标签、分割、尺寸、位置，以及靠拖动和右键菜单形成的排布和显隐：`window-layout.json`。用户不需要手改；部分无效时只丢无效的部分（见 [加载与写入](settings-and-commands-design.md#4-作用域加载与写入)）。
6. **丢了也不影响使用的记录**，例如最近使用、历史、某条提示是否看过：`runtime.json`，有数量上限；传输任务记录放 `transfers.json`。
7. **能重新生成的内容**，例如缓存、索引、日志：缓存或日志目录，不进上面任何文件。

拿不准是第 3 条还是第 5 条时，看这个值是用户在设置里选的，还是程序跟着操作记下的：新标签插在哪里是在设置里选的，算偏好；新窗口各栏是否显示跟着用户最后一次的操作走，算状态。仍然拿不准就问用户，用户不在时写进 [计划](../plan.md#等用户) 的“等用户”。

## 现有数据

| 数据 | 文件 | 理由 |
| --- | --- | --- |
| 界面语言 `workbench.language` | `settings.json` | 用户偏好 |
| 界面字体、字号与缩放（见 [界面字体与缩放](settings-and-commands-design.md#33-界面字体与缩放)） | `settings.json` | 应用级偏好，完整窗口与浮窗共用，不随布局保存 |
| 窗口行为 `window.*`：拖出方式、空窗口、拖动时唤起、新标签位置、单标签时隐藏标签栏、锁定时隐藏选项、窗口控制按钮顺序、禅模式全屏范围、输入法记忆范围 | `settings.json` | 用户偏好，对所有窗口生效 |
| 各范围当前输入法和输入模式 | 不保存 | 只在本次运行中有效，见 [输入法状态](window-interaction-design.md#输入法状态) |
| 标签外观 `tabs.*`：位置、多行、图标、编号、标题裁切、置顶标签、配色列表 | `settings.json` | 同上；配色列表是用户定义的数据，跟着用户走 |
| 快捷键 | `keybindings.json` | 用户偏好，规则列表单独成文件 |
| SSH 私钥 | `~/.ssh` 或 `User/keys/`（系统账户加密），由 `ssh.keys.storage` 决定 | 机密，按 [SSH 私钥存放设计](ssh-key-storage-design.md) |
| 代理的使用记录 | `runtime.json` | 丢了不影响使用 |
| 窗口、标签组、分割、标签、置顶和侧栏收纳、单个标签选的颜色 | `window-layout.json` | 工作区状态 |
| 每种窗口新开时各栏的默认显隐，以及每个窗口自己的显隐 | `window-layout.json` | 随窗口形态变化，属于布局，见 [设置与命令](settings-and-commands-design.md) |
| 工具条排布：有哪些工具条、在哪一行、宽度、锁定、隐藏的菜单项和状态项 | `window-layout.json` | 由拖动和右键菜单产生，结构复杂且和窗口形态绑定；和 VS Code 的视图位置一样存为状态 |

当前预览中窗口行为和标签外观还随布局保存，按 [阶段 4.4](../plan/phase-4-settings.md#44-应用持久化) 迁到 `settings.json`，迁移时不读取旧布局里的这些值。

SSH config 仍是外部只读、动态来源，不复制到 `sessions/items/`。这些目录是安装后的用户数据位置，与源码中的 `src/sessions/` 等模块目录不同。
