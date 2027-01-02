# Muxora

Muxora 是一款面向远程工作的原生桌面应用，计划整合 SSH 终端、会话管理、文件传输和远程图形应用。首发平台为 Windows，采用 C++20 与 Qt 6（Qt Quick）；后续支持 macOS 和 Linux。

**现在能用的**有这些。窗口系统：标签组与窗格分割、四边停靠、轻量和完整窗口、跨窗口拖拽、顶部／底部工具区、独立栏显隐、三种全屏与禅模式、命令面板和布局保存。本地终端：在标签或窗格里打开 PowerShell、cmd、WSL、Git Bash 和自己添加的命令行程序；分割出来的和恢复的终端从原来的目录开始，重启后自动重新连接（也可以设成按 Enter 才连），还能看到上次的内容，按住 Ctrl 单击打开链接；字体、连字、抗锯齿方式、配色方案、背景图和光标可以在设置页里改，立即生效；可以显示图片（Kitty、Sixel 和 iTerm2 图片协议）、用全局快捷键呼出下拉终端、记日志、按输出内容触发操作、在几个终端里同时输入、在窗口下面写好一段再发给一个或多个终端，把常用命令存成片段、点一下或按一个键发送，录下按键再回放，在 SSH 和 WSL 终端里用 `rz`、`sz` 收发文件（装了 trzsz 的服务器上用 `trz`、`tsz`，tmux 里也行），搜索（可以用正则表达式）、在提示符之间跳转，用 vim 那样的按键浏览、选择和复制（`Ctrl+Shift+M`），复制时可以带上颜色和字体，选中的文字可以直接用网页搜索，输命令时列出历史、路径和参数供补全（默认关闭，PowerShell 和 cmd 除外，也可以列出这台服务器存过的密码，选中才填进去），长命令结束或程序等你处理时可以叫你回来，Muxora 不在前台时发系统通知，点一下就跳到那个终端；离开时可以锁定，用 Windows Hello 解锁。SSH 终端：从自己新建的会话（可以放进文件夹，也可以从 PuTTY、Xshell、MobaXterm 导入）、`.ssh/config` 里的主机或手输的地址连接（最近用过的排在前面，“+”旁的菜单里也有）；会话列表可以排序、收藏、加颜色、拖进文件夹，每个会话可以有自己的设置，`.ssh/config` 主机的详情会写明每个值来自哪个文件；在设置里允许后，也能直接新建和修改 `.ssh/config` 里的主机，写入前先显示改动，可以撤销；支持密码、密钥（在“文件 → 新建标签页 → 私钥”里新建、导入和管理，可以放在 `~/.ssh` 或加密存在 Muxora 内）、密钥代理、验证码、跳板、代理和配置里写的端口转发、密钥代理转发、X11 转发（远程图形程序显示在本机，需要装 VcXsrv 之类的 X server），这里的会话也可以让 ssh、VS Code 等程序按名字直接使用（在设置里打开，写成 OpenSSH 配置，两边保持同步；存在 Muxora 内、不带口令的密钥由后台的小程序替它们签名，用之前先问你，问几次、同意管多久可以设）；断线后自动重连，空闲时可以定时发点内容免得被踢掉，可以让终端在服务器的 tmux 里运行，重连后接着用；不开终端也能用隧道（本地、动态、远程转发，还能把两边的网络借给对方），在“文件 → 新建标签页 → 隧道”里管理；分割出来的终端从服务器上的同一个目录开始（要开着 Shell 集成），服务器上的文件不改。Telnet、不经协议的 TCP（Raw）和串口：同样可以存成会话，或在快速连接里输入 `telnet://主机`、`raw://主机:端口`、选一个串口；可以发送中断信号、改波特率、选编码和回车键发送什么，用 XMODEM、YMODEM 收发文件（刷固件常用）。这些终端都可以用命令行打开（`muxora --ssh user@host`、`muxora -d <目录>`，见 `--help`）。文件：浏览和修改本机与服务器上的文件（用 SFTP；没有 SFTP 的路由器之类改用普通命令），单栏或双栏，也可以开在终端旁边跟着它的目录走；可以按图标、列表、详细信息或缩略图看，有目录树和书签，能按掩码选择和查找；上传、下载、两台服务器之间复制，可以暂停、限速、断线后接着传，重启后也能继续；服务器上的文件可以直接用本机的编辑器改，保存后自动传回；可以比较两个目录并同步，或让服务器上的目录一直跟着本机更新。还没做的见 [计划](docs/plan.md)。

Lua 脚本可以调用窗口和布局 API、声明和读写设置、注册命令与快捷键、定制工具条和状态项、读写终端屏幕与历史并订阅终端输出和事件、读写剪贴板与脚本持久化存储、监听文件或目录变化、列出和传输服务器上的文件、发送异步 HTTP／HTTPS 请求、运行外部程序并读取输出，并接收宿主事件与计时回调；终端捕获按键时哪些命令仍由快捷键触发也可以在设置里增减。用带 Lua 语言服务的编辑器打开 `User` 目录即可获得接口补全。配置入口为“工具 → Lua”，用法见 [Lua 使用说明](docs/lua-guide.md)。

自己的 AI 程序（Claude Code、Codex 等）可以通过 MCP 接进来：看窗口和终端、执行命令、运行 Muxora 的全部命令和 Lua 脚本、改设置、看窗口的图像。这台电脑上的直接接入，别的电脑、虚拟机和容器里的经过网络接入，要带密钥，端口和密钥都可以自己定。默认都关闭，在“设置 → AI”里打开，接入用的命令也在那一页。

## 下载试用

Windows x64 已发布的便携版见 [GitHub 预发布](https://github.com/UniversesAurora/Muxora/releases/tag/v0.1.0-preview.1)。下载 `Muxora-preview-windows-x64.7z`，完整解压后运行 `Muxora/muxora.exe`，无需安装 Qt。该发布包的功能以对应 Release 说明为准；后续源码改动不会自动进入旧包。

Qt 源码 ZIP 是可选的依赖源码，运行程序无需下载；自有代码与各项依赖的许可证见 [LICENSE](LICENSE) 和 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

## 构建与运行

需要 PowerShell 7、Python 3.10 或更新版本、Git、Go、Visual Studio 2022 的 C++ 桌面开发工作负载，以及 Qt 6.12 的 MSVC 2022 64-bit 套件（要勾选哪些组件、新电脑怎么第一次构建，见 [开发环境](docs/development.md#工具链)）。Qt 装在仓库外。首次构建会下载 Lua、libghostty-vt 和 Synchronet 的 ZMODEM 引擎，并用 vcpkg 编译 libssh，都是固定版本，不用另装。

```powershell
pwsh tools/build.ps1 -Configuration Debug -Run
```

脚本用 `-QtRoot` 或环境变量 `QT_ROOT` 指定 Qt 套件，也会找仓库旁的 SDK。测试、部署和打包见 [开发环境](docs/development.md)。

## 仓库结构

| 目录 | 内容 |
| --- | --- |
| [`modules/window-system/`](modules/window-system/README.md) | 独立的窗口系统、公开 API 和测试 |
| [`modules/glass-ui/`](modules/glass-ui/README.md) | Liquid Glass 材质和控件库 |
| [`modules/lua-runtime/`](modules/lua-runtime/README.md) | 在工作线程运行 Lua 的运行时 |
| [`modules/window-system-lua/`](modules/window-system-lua/README.md) | 窗口 API 的 Lua 适配 |
| [`modules/jsonc/`](modules/jsonc/README.md) | 读写带注释的 JSON |
| [`modules/terminal-core/`](modules/terminal-core/README.md) | 终端核心：屏幕、历史、输入编码 |
| [`modules/terminal-view/`](modules/terminal-view/README.md) | 终端显示：画面、键盘、鼠标、选择 |
| `src/app/`、`src/workspace_host/` | Muxora 应用入口；内容接入 |
| `src/terminal/`、`src/ssh/`、`src/x11/`、`src/sessions/`、`src/files/`、`src/common/` | 终端；和服务器的连接；远程图形程序的显示；会话；文件和传输；共用的小工具 |
| `tools/` | 构建、检查、部署脚本和提交钩子 |
| [`docs/`](docs/README.md) | 计划、规范、产品设计和笔记 |
| `third_party/` | 固定版本的依赖和许可证 |
| `out/` | 本地产物，不提交 |

设计文档写产品应当怎样，不代表已经做完；没做完的在 [计划](docs/plan.md)，版本变化在 [CHANGELOG.md](CHANGELOG.md)。

## 参与开发

请先阅读 [CONTRIBUTING.md](CONTRIBUTING.md)。自动化代理还需遵守 [AGENTS.md](AGENTS.md)。

项目自有代码采用 [MIT 许可证](LICENSE)。第三方组件保留各自许可证；当前 Windows 预览的清单见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)，选型约束见 [代码规范](docs/code.md#依赖)。
