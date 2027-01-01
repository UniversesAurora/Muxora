# 未来规划

记录已经确定“以后要做”、但现在不设计实现方式的事项。这里只写需求和必须遵守的约束；真正开始做时，再写设计文档和实现步骤，并把条目移到对应的设计里。

## 1. Windows 7 Aero 风格的外观

**需求**：在默认外观之外，提供一套 Windows 7 Aero 风格的外观，作为可以切换的主题版本。

**已知约束**：

- 这不只是换颜色：Aero 有半透明玻璃、渐变、高光、圆角等，需要的不只是主题颜色 ID，还可能需要单独的绘制样式（[主题系统设计](../design/theme-system-design.md) 目前只覆盖颜色）。开始设计时要评估：哪些靠颜色与样式参数实现，哪些需要专门的绘制代码，以及 Windows 10／11 上半透明效果的系统接口和性能。
- 与其他主题共用阶段 2 的颜色注册表、组件画廊和三套截图评审流程（[界面设计规范 §6](../design/ui-design-system.md#6-评审与验收)）。
- 不影响默认外观，也不增加不使用这套外观时的内存占用（按需加载，[代码规范](../code.md#内存)）。

## 2. 内置的 AI 功能

AI 操作 Muxora 由用户自己的 AI 程序通过 [MCP](../design/mcp-design.md) 做。Muxora 里自带 AI（解释报错、用自然语言写命令、总结日志）以后再说，做的时候遵守：

- 默认关闭，没开启时不加载任何相关组件。
- 要发给 AI 服务的内容由用户主动发起，并能先看到；不在后台上传。
- 服务、地址和密钥由用户配置，密钥存入系统凭据库。

## 3. 其他已明确推迟的事项

| 事项 | 现在的位置 |
| --- | --- |
| 配置文件（Profile）：整套设置、快捷键、脚本和布局一起切换 | [实现阶段 4.6](phase-4-settings.md#46-配置文件profile后续) |
| 以管理员身份运行的本地终端 | [本地终端设计 §4.1](../design/local-terminal-design.md#41-管理员权限) |
| tmux 控制模式集成（tmux 窗口直接映射为标签和窗格） | [启动时恢复会话设计 §6](../design/session-restore-design.md#6-想让远端程序在断线和重启后继续运行) |
| 别人发布的 Lua 扩展包及其权限声明 | [Lua 扩展 API 设计 §2](../design/lua-extension-api-design.md#2-不变的原则) |
| 可选的 Lua 语言服务（lua-language-server） | [实现阶段 5.7](phase-5-lua-tools.md#57-可选语言服务) |
| RDP／VNC、原生 Wayland 转发、FTP／WebDAV、插件市场、多人协作 | [V0 设计 §3](../design/v0-design.md#3-v0-范围) 末尾 |
| Lua 按月、按年、按时区的日历触发器 | [Lua 脚本设计](../design/lua-scripting-design.md#目标与边界) |
| macOS 与 Linux 版本，同时用 clang 自带的 UBSan 查未定义行为（MSVC 没有） | [V0 设计 §1](../design/v0-design.md#1-要做什么) |
| 按工作目录或 SSH 主机自动建标签夹，像 Kero 按项目分组会话 | [标签栏设计 · 标签夹](../design/tab-strip-design.md#12-标签夹) |
