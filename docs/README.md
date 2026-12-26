# 文档入口

规则和工作方式在 [AGENTS.md](../AGENTS.md)。这里的文档只写现在成立的事实，改动经过和验证结果在提交说明里。

- [计划](plan.md)：正在做什么、下一步、等用户的事、已知问题；未完成步骤的详细做法在 `plan/`
- [代码规范](code.md)：怎么写代码、模块边界、资源上限、依赖和工具链
- [测试](testing.md)：测什么、放在哪一层、怎么跑
- [开发环境](development.md)：构建、运行、部署、打包和排查
- [现行决定](decisions.md)：仍在约束后续工作的技术选择
- [助手协作](collaboration.md)、[审查](review.md)
- [Lua 使用说明](lua-guide.md)：给写脚本的用户看

## 产品设计

| 文档 | 内容 |
| --- | --- |
| [V0 总览](design/v0-design.md) | 产品范围、技术选型、业务流程和验收场景 |
| [通用窗口系统](design/window-system-design.md) | 独立模块、公开 API、窗口外壳、DPI |
| [工作区与导航](design/workspace-design.md) | 四边栏、中央标签组、标签内窗格 |
| [浮动与完整窗口](design/floating-window-design.md) | 两种窗口、窗口族、整窗拖拽与合并 |
| [窗口交互细则](design/window-interaction-design.md) | 拖拽、边栏、临时面板、工具条、全屏、缩放边框 |
| [标签栏](design/tab-strip-design.md) | 外观、横竖排列、置顶、收起、拖动和动画 |
| [表面与阴影](design/surface-elevation-design.md) | 卡片与活动标签接成一体、用阴影表示焦点 |
| [Quick 呈现](design/quick-rendering-design.md) | 场景图、帧驱动、资源预算 |
| [界面设计规范](design/ui-design-system.md) | 尺寸、字体、交互规则和组件规格 |
| [主题系统](design/theme-system-design.md) | 颜色注册表、主题定义和切换 |
| [数据存放](design/data-storage-design.md) | 有哪些文件，新增的数据该放哪个文件 |
| [设置与命令](design/settings-and-commands-design.md) | 设置项、命令、快捷键、翻译、启动参数 |
| [窗格活动](design/pane-activity-design.md) | 通知、进度和运行状态的记录与显示 |
| [启动时恢复会话](design/session-restore-design.md) | 恢复布局、连接和终端历史 |
| [文件浏览与传输](design/file-transfer-design.md) | 本机和服务器上的文件、传输队列、远程编辑、同步 |
| [本地终端](design/local-terminal-design.md) | 本机 shell 的来源、启动和目录跟随 |
| [终端 Normal / Visual 模式](design/terminal-mark-mode-design.md) | 键盘浏览、选择、搜索和复制 |
| [终端命令补全](design/command-autocomplete-design.md) | 历史、路径、参数和片段的补全列表 |
| [SSH 私钥存放与代理](design/ssh-key-storage-design.md) | 私钥位置、迁移和独立代理 |
| [SSH config 修改与同步](design/ssh-config-sync-design.md) | 默认只读；可选写回和双向同步 |
| [内置编辑器](design/text-editor-design.md) | 按需加载的 Scintilla 编辑器 |
| [Lua 脚本与组件扩展](design/lua-scripting-design.md) | 运行时、脚本 API 和停止规则 |
| [Lua 扩展 API](design/lua-extension-api-design.md) | 对话框、自定义界面、终端和会话接口 |

## 笔记

代码里看不出来、容易再踩的坑。动手前按主题查，发现过时的当场删。

- [Qt Quick](notes/qt-quick.md)：生命周期与重入、菜单、焦点、布局、绘制和帧
- [复刻苹果控件](notes/apple-replica.md)：怎么量真机、容易漏掉的细节、哪个参考项目可信
- [Windows](notes/windows.md)：窗口框架、命中、DPI、输入法、字体
- [测试](notes/desktop-testing.md)：桌面输入、等待条件、悬停和崩溃排查
- [Lua](notes/lua.md)：钩子、协程、阻塞调用
- [构建](notes/build.md)：MSVC、增量构建、翻译提取

## 模块

- [WindowSystem](../modules/window-system/README.md)
- [GlassUi](../modules/glass-ui/README.md)
- [LuaRuntime](../modules/lua-runtime/README.md)
- [WindowSystemLua](../modules/window-system-lua/README.md)
- [jsonc](../modules/jsonc/README.md)
- [TerminalCore](../modules/terminal-core/README.md)
- [TerminalView](../modules/terminal-view/README.md)
