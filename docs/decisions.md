# 现行决定

只列**仍在约束后续工作**的技术选择：选了什么、为什么、不要做什么。被推翻时直接改写或删掉，经过在 git 历史里。产品行为写在 `design/`，局部实现的理由写在代码注释和提交说明里，都不进这份文件。

## 自研停靠与窗口

布局模型、停靠、拖拽和窗口框架自己实现，只复用 Qt 的基础能力，不引入 KDDockWidgets（GPL，而且交互要求不同）。主程序不链接 GPL-only 的库。

## Qt Quick 呈现

界面全部用 `QQuickWindow` 和 C++ 场景图绘制，模块和应用都不链接 Qt Widgets。原因是高刷新率下的动画和拖动，CPU 绘制跟不上。GUI 线程维护状态并交出不可变的绘制数据，场景图线程不访问界面对象、不执行宿主回调。不用原生子窗口盖在 Quick 内容上，不用 GPL-only 的 Qt Canvas Painter。规则见 [Quick 呈现设计](design/quick-rendering-design.md)。

## 自绘标签栏

标签栏自绘，布局是一份不依赖控件的纯函数，绘制、点击、提示、拖放和无障碍都读同一份结果；动画只改绘制位置，命中始终用最新布局。拖到标签栏上时，目标内容区显示被拖内容的静态画面，松手后才移动真实内容。

## 终端核心用 libghostty-vt

终端协议解析、屏幕状态、历史和按键编码用 Ghostty 的 `libghostty-vt`（MIT），不自己写。用官方发布的 Windows 包里的 DLL，固定版本，不自己编译，所以不需要 Zig；包里的静态库 MSVC 链接不了。它的 C 接口从 1.0 起保证兼容，升级时换版本号、跑适配层的测试。

## 终端自己画字形

终端画面用自己的字形图集和着色器，不用 `QSGTextNode`。每个字符都有自己的格子和颜色，整屏经常一起变，而 `QSGTextNode` 每次都要重新排版整行：同样的内容，整屏重画要慢一个数量级，超过 144 Hz 一帧的时间。字形仍由 Qt 排版和光栅化，字体回退、组合字符和彩色表情因此和界面其他地方一致。

## Windows 控制台程序随包带

Windows 上的本地终端用微软单独发布的 `Microsoft.Windows.Console.ConPTY` 包（MIT），固定版本，和 Windows Terminal 自带一份是同一个做法。系统自带的那份只随 Windows 更新，比较旧，会改写程序输出的一部分控制序列，而且每台电脑不一样。它只在 `src/platform/windows/` 里用，其他系统用自己的伪终端。字符占几格由终端核心决定，创建时告诉它用同样的算法，否则光标会错位。

## SSH 用 libssh

SSH 和 SFTP 用 libssh（LGPL，动态链接），经 vcpkg 固定版本。没有选 russh：功能相当，但要为它引入 Rust 工具链和一层 C 接口，而且仍是 0.x，接口还在变，安全公告也多。没有选 libssh2：很久没有新版本。

文件传输用 libssh 自带的 SFTP，不自己实现协议：解析服务器发来的数据容易留下漏洞，应当由有人持续维护的库来做。它除了读写文件内容，其余调用都会一直等到服务器回答，所以文件不和终端共用连接，也不在搬运终端数据的线程上做。这样服务器的磁盘卡住或正在传大文件时，终端不受影响。WinSCP 的后台传输也是另开连接；WezTerm 让文件和终端共用一条，等回答时那条连接上的终端跟着停，所以没有照做。

## ZMODEM、XMODEM、YMODEM 用 Synchronet 的引擎

协议部分用 Synchronet 的 `zmodem.c` 和 `xmodem.c`（BSD，SyncTERM 也用它们，二十多年一直有人维护），不自己实现：前者负责 ZMODEM，后者负责 XMODEM 和 YMODEM。`src/terminal/file_transfer.cpp` 管线程、缓冲、文件落盘、进度和取消，`src/terminal/zmodem.cpp` 和 `src/terminal/xmodem.cpp` 各自对接协议。`zmodem.*` 和 `xmodem.*` 之外的 Synchronet 源码是 GPL 或 LGPL，不能带进来，所以它们用到的少量辅助定义和函数由 `third_party/synchronet/support.*` 自己写。

没有选别的：lrzsz 是 GPL；Rust 的 zmodem2 只有 ZMODEM，还要引入 Rust 工具链；libxyzm 太新，对方跳过一个文件时会丢下后面的；Kermit 95 和 Tera Term 的代码和各自的程序缠在一起。

## MSVC 工具链

用 Qt 的 MSVC 2022 64-bit 套件和 Visual Studio 2022 编译，编译器版本不能低于构建 Qt 所用的版本，`tools/toolchain.ps1` 会检查。这样 ASan、WinRT 和 vcpkg 都走标准路线。所有目标加 `/utf-8`，运行库随程序一起部署。Qt 支持更新的 Visual Studio 后再一起升级。

## Lua 按 C++ 编译

固定官方 Lua 源码，按 C++ 编译并静态链接，这样 Lua 错误以异常展开，绑定层的析构函数会执行。因此不支持 C 模块（DLL）。构建时改一行，让 `__gc` 执行期间仍能响应停止请求；升级 Lua 时 CMake 找不到这一行会报错，要重新核对，见 [依赖说明](../third_party/lua/README.md)。

## 本地脚本使用完整标准库

用户决定：和 Neovim 一样，本地脚本拥有完整的 Lua 标准库，没有权限管理和执行预算，只保留“请求停止”。文件、命令、模块直接用标准库，`muxora.*` 只提供标准库没有的能力。所有脚本共用一个线程，一个卡住会挡住其他脚本，但不影响界面。以后支持别人发布的扩展包时，另行决定权限。

## MCP 用官方的 Go 开发包

`muxora-mcp` 用 Go 写，用 MCP 官方的 [go-sdk](https://github.com/modelcontextprotocol/go-sdk)。MCP 的版本更新快，经过 HTTP 时规则又多（会话、流、取消、来源检查），自己写和跟进都不划算。官方没有 C++ 库，社区的 C++ 库用的人少、靠一两个人维护；Qt 的 HTTP 服务器只有 GPL 和商业许可。官方各语言里选 Go：标准库就有成熟的 HTTP 服务器，编译出来是一个不带运行时的小程序，构建只多一个工具。它和 Muxora 是两个进程，只通过管道说话，所以 Go 不进主程序。只有这个程序用 Go，其他仍然用 C++。

## 标题按钮的原生命中

只有最大化／还原按钮返回 `HTMAXBUTTON`，用来保留 Windows 的贴靠浮窗；最小化和关闭始终返回 `HTCLIENT`，由 Qt 处理。原生命中只写在平台层的 `window_frame.cpp`。最大化时屏幕边缘的点击由平台层把坐标收进窗口来保证。

## 组件按需加载

可选组件（Lua、编辑器、SFTP 辅助程序、X11 服务等）第一次用到才加载，用完销毁，不为“可能还要用”而留着。窗口系统、终端核心和命令注册表常驻。大组件做成插件 DLL，加载后不卸载，因为卸载带 Qt 类型的 DLL 会崩溃。每个按需组件要有测试确认普通启动时没有加载它。

## 使用 Windows 系统通知

不做通知中心，也不做程序内弹出提示。需要弹消息时用系统通知；连接失败这类状态显示在会话自己的标签里，短消息放状态栏。用户可能关了系统通知，所以重要状态不能只靠它。规则见 [界面设计规范](design/ui-design-system.md#44-通知使用-windows-系统通知)。

## 英文源文本

代码里的界面文字用英文，简体中文由翻译目录提供。命令 ID、配置键等标识一律用英文，不拿界面文字当标识。规则见 [设置与命令设计](design/settings-and-commands-design.md#84-翻译源文本与覆盖)。

## 界面缩放用统一倍率

应用持有一份缩放倍率，尺寸都经同一个换算入口，改设置时重排，不重建窗口和内容。屏幕 DPI 仍由 Qt 处理，应用倍率不改 DPR。

## 预填字体后备表

界面字体是多字体列表时，Qt 第一次排版会加载系统里的全部字体，启动慢约 0.8 秒。`modules/window-system/src/platform/windows/font_families.cpp` 用 Qt 的私有接口预先填好后备表，末尾换成 Windows 系统后备选出的字体。私有接口只在这一个文件里用；升级 Qt 时 `font-fallback` 套件失败，要先读新版本源码再改，不能删检查。
