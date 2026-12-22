# 计划

只写还没做完的事。步骤编号是固定 ID，不表示顺序；做完的步骤从这里和 `plan/` 里删掉，结果写在提交说明里。步骤里提到、但 `plan/` 里找不到的编号都已经完成。

## 进行中

无。暂停的步骤在这里留 2–5 行：做到哪、下一步、卡在哪、最近的提交。

## 接下来

按顺序做，理由是后面会用到的先做。

1. [8.20 测试审计](plan/phase-8-ui-quality.md#820-测试审计)：测试代码和产品代码差不多一样多，先减下来，后面每一步都省事
2. [1.11 结构变化与批量关闭的成本](plan/phase-1-layout-performance.md#111-结构变化与同步批量关闭的成本先测量)：先测量，再决定改不改
3. [1.9 布局保存移出 GUI 线程](plan/phase-1-layout-performance.md#19-布局保存移出-gui-线程应用侧)
4. [8.2 临时面板八向调整](plan/phase-8-ui-quality.md#82-临时面板八向调整)
5. [6.1 应用入口拆分](plan/phase-6-engineering.md#61-应用入口拆分)

之后按里程碑推进。M2 → M3 → M4 依次是前置；M4 和 M5 可以交叉做，9.0 要在 7.12 之前，9.6、9.7 等阶段 7 的对应部分：

| 里程碑 | 步骤 |
| --- | --- |
| M2 主题与界面组件 | [2.1 → 2.5](plan/phase-2-themes.md)；[8.3 → 8.4 → 8.5、8.3 → 8.6、8.7、8.8、8.11](plan/phase-8-ui-quality.md)；2.6、2.7；8.17、8.18 → 8.19 |
| M3 键盘与设置 | [3.1 → 3.5、3.6 → 3.8](plan/phase-3-keybindings.md)；[4.1 → 4.5](plan/phase-4-settings.md)；2.8、8.9；[6.2 → 6.6](plan/phase-6-engineering.md) |
| M4 终端与会话 | [7.1 → 7.8](plan/phase-7-terminal-and-sessions.md)；7.15；7.13 → 7.14；[1.8](plan/phase-1-layout-performance.md) 和 7.10；9.0 → 7.12；7.11。对标清单见 [业务功能对标](plan/feature-parity.md) |
| M5 Lua 扩展与编辑器 | [9.1 → 9.2–9.5](plan/phase-9-lua-extension-api.md)；[5.1 → 5.7](plan/phase-5-lua-tools.md)；4.7；9.6、9.7 |
| M6 打磨 | 8.10、8.14、2.9、2.10、3.9、4.6、6.7、6.8 |

更远的想法见 [以后](plan/future.md)。

## 只查问题的任务

随时能派给有余量的助手，只读。一次一个模块或一份设计，查完的从下面删掉。查出的问题由主导核实，马上修或记进“已知问题”。

- 按 [审查](review.md) 找缺陷：`modules/window-system/src/` 下的 `docking`、`quick`、`platform`、`settings` 等逐个查，再查 `modules/lua-runtime` 和 `src/`
- 设计和代码是否一致：`design/` 里已实现的每一份
- 计划里引用的文件、类和做法是否还成立：`plan/` 每个阶段

## 等用户

- **试用**：Quick 版整体；窗口外侧缩放边框（四边四角、贴靠、不同缩放的屏幕之间移动）；标签栏的拖动、竖向、标签夹、卡片和阴影；平滑滚动；界面字体和缩放；真实输入法切换；读屏软件。
- **补充要求**：[8.27 菜单与浮动面板重做](plan/phase-8-ui-quality.md#827-菜单与浮动面板重做)。
- **确认**：[8.10 尺寸规格统一](plan/phase-8-ui-quality.md#810-尺寸规格统一)。

## 已知问题

修好就删掉这一行。

- 用户报告过悬停最大化按钮时没有出现贴靠布局，没能复现。
- 测试偶发失败，原因没查明：工具栏原生菜单的“第二次点击”；`window-system.lua-lifecycle` 的 `panelPoliciesCanBeConfiguredWithoutNestedExecution`；`chrome-interaction` 按 Esc 时崩溃过一次。
- 展开多行标签和相邻标签切换时，每轮还有 1–2 帧约 30 毫秒。
- 高对比度主题下，没有焦点的卡片在圆角处的边线略细。
- 5.2 内置编辑器的方案和现状冲突：Scintilla 的 Qt 控件 `ScintillaEditBase` 是 `QWidget`，而程序已经不链接 Qt Widgets。开工前重选做法，并改 [编辑器设计](design/text-editor-design.md)。7.2 的终端显示方案同样要按 Quick 重写。
- 从没验证过：多块不同缩放的屏幕、ASan 和长时间运行、Windows 10。

## 步骤的共同要求

- 开工前读 `plan/` 里这一步的全文，核对提到的文件和函数还在。较早写的步骤可能提到已删除的 Widgets 类：目标仍有效，做法按 `modules/window-system/src/quick/` 的现状改写，先改计划再写代码。
- 粒度粗的步骤（阶段 7 大部分）先拆成能单独提交的小步。
- 一个步骤可以拆成几个提交，重构和行为变化分开。
- 性能类步骤改动前后都要测，见 [测量性能](development.md#测量性能)。
- 用户能看到的文字加进翻译目录；公开操作要有命令。

### 做完一步

在同一个提交里：

1. 从计划里删掉这一步。用户能用到的新功能，写进 [README](../README.md) 开头的“现在能用的”。
2. 跑 `python tools/check-docs.py`，它会报出所有引用这一步的断链。
3. 逐个改这些地方，不能只删链接了事：以后仍要知道的，改写成现在的事实（东西在哪、怎么用）；“做好之前怎么办”这类临时说法删掉；没用了的整句删掉。

例如界面规范写着“组件画廊随 2.5 实现，在那之前直接运行程序看”。2.5 做完后，改成“用组件画廊检查”，并写明怎么打开。

### 界面标准

- 参照 Visual Studio 和 VS Code，遵守 [界面设计规范](design/ui-design-system.md)。颜色用 [主题系统](design/theme-system-design.md) 的颜色 ID（2.3 之前用 `Theme` 令牌），不写具体颜色值。
- 同一类界面只用一种组件：选择和单值输入用快速输入（8.4），确认用统一对话框（8.6），通知用系统通知（8.7）。不开阻塞的事件循环。
- 完成时按 [评审与验收](design/ui-design-system.md#6-评审与验收) 检查，外观由用户试用。
