# 本地终端设计

实现步骤见 [阶段 7.3](../plan/phase-7-terminal-and-sessions.md#73-本地终端conpty)。

Muxora 除了 SSH 会话，还要像 Windows Terminal 一样打开本机的 shell：Windows PowerShell、PowerShell 7、命令提示符（cmd）、WSL 各发行版、Git Bash，以及 Visual Studio 开发者命令行等。这些都**不是 SSH 连接**：它们是本机进程，通过 Windows 伪控制台（ConPTY）与终端交换字节。WSL 也是这样：`wsl.exe` 在本机通过 ConPTY 运行，由 WSL 自己把输入输出转到 Linux 发行版里，不经过 SSH。

终端核心（解析、屏幕、历史、Normal／Visual 模式）、显示、快捷键、标签与窗口行为与 SSH 终端完全相同；不同的只是“字节从哪里来”。

## 1. 概念

| 概念 | 说明 |
| --- | --- |
| 本地终端配置（profile） | 启动一个本地 shell 所需的信息：命令行、起始目录、环境变量、图标、标签标题，以及终端外观（字体、配色等，与 SSH 会话共用同一组终端设置）。对应 Windows Terminal 的 profile。 |
| 配置来源 | 配置从哪里来：应用自建、自动检测、Windows Terminal 设置文件。不同来源的可编辑性不同（§3）。 |
| 本地进程传输 | 用 ConPTY 启动进程并收发字节的传输层，地位与 SSH 通道相同。 |
| 默认配置 | 新建终端时默认使用的配置。设置项 `terminal.defaultProfile`。 |

## 2. 支持的 shell

| shell | 检测方式 | 默认命令行 | 说明 |
| --- | --- | --- | --- |
| Windows PowerShell | 固定位置 `%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe` | `powershell.exe -NoLogo` | 系统自带 5.1 |
| PowerShell 7+ | 稳定版和预览版各取一个，按顺序找到为止：`%ProgramFiles%\PowerShell\<版本>\pwsh.exe` 里版本最高的；Microsoft Store／winget 安装的应用执行别名；`PATH` 中的 `pwsh.exe`（只用于稳定版） | `pwsh.exe -NoLogo` | 检测范围参照 Windows Terminal |
| 命令提示符 | 固定位置 `%SystemRoot%\System32\cmd.exe` | `cmd.exe` | |
| WSL 发行版 | 注册表 `HKCU\Software\Microsoft\Windows\CurrentVersion\Lxss\{GUID}` 下的 `DistributionName`（不运行 `wsl.exe -l`，避免在检测时唤醒 WSL 虚拟机）；跳过 `docker-desktop`、`docker-desktop-data` | `wsl.exe -d <发行版> --cd ~`，发行版名字不加引号，WSL 会把引号当成名字的一部分 | 每个发行版一个配置；默认发行版排在前面 |
| Git Bash | 注册表 `HKLM\SOFTWARE\GitForWindows` 或 `HKCU\SOFTWARE\GitForWindows` 的 `InstallPath`；回退 `%ProgramFiles%\Git` | `<安装目录>\bin\bash.exe -i -l` | 必须用 `bin\bash.exe`，不能用 `git-bash.exe`：后者是 mintty 启动器，会另开一个自己的窗口 |
| Visual Studio 开发者命令行 | `%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe` 存在时在后台运行 `vswhere.exe -products * -format json -utf8` | cmd：`cmd.exe /k "<安装目录>\Common7\Tools\VsDevCmd.bat" -startdir=none -arch=... -host_arch=...`；PowerShell：加载 `Microsoft.VisualStudio.DevShell.dll` 后 `Enter-VsDevShell <实例 ID> -SkipAutomaticLocation` | 按版本号倒序，每个完整安装各生成 cmd 与 PowerShell 两个配置 |
| MSYS2 | `MSYS2_ROOT`、`%SystemDrive%\msys64`、`%SystemDrive%\msys32` | `<安装目录>\usr\bin\bash.exe --login -i`（带 `CHERE_INVOKING=1`） | |
| Cygwin | 注册表 `HKLM`/`HKCU` `SOFTWARE\Cygwin\setup`（及 `WOW6432Node`）的 `rootdir`；回退 `%SystemDrive%\cygwin64`、`cygwin` | `<安装目录>\bin\bash.exe --login -i`（带 `CHERE_INVOKING=1`） | |

除 Visual Studio 外，检测只读文件系统和注册表，不启动任何外部进程，启动时同步完成；`vswhere.exe` 存在时在后台运行，不拖慢启动，完成后把检测到的 Visual Studio 配置合入列表（在此之前及探测失败时保留已有的 `vs-*` 附加设置不被误删，失败时在状态栏说明原因；冷启动时仅指向 `vs-*` 的启动请求、默认配置和恢复标签等待探测结束后解析一次，其余立刻启动）。之后安装的 shell 重新打开应用后出现。

## 3. 配置来源与可编辑性

沿用 SSH config 的原则（[V0 设计 §5](v0-design.md#5-会话管理与-ssh-config)）：**来自外部的配置只读使用，Muxora 不修改外部文件，也不用自己的设置覆盖外部定义的连接参数。**

| 来源 | 内容 | 可编辑性 |
| --- | --- | --- |
| 应用自建 | 用户在 Muxora 中新建的配置，或照任意一个配置复制得到 | 全部可编辑，保存在 `User/terminals/<稳定 ID>.json`（与自建 SSH 会话一会话一文件的做法相同），字段是 `name`、`commandLine`、`startingDirectory`、`environment`、`icon` 和 [`settings`](#单独的设置)；`startingDirectory`、`environment` 的写法与 Windows Terminal 相同 |
| 自动检测 | §2 中检测到的 shell | 命令行、起始目录由检测决定，不可编辑；可以按配置 ID 附加界面设置：隐藏（`hidden`）、显示名（`name`）、分组、图标（`icon`）、标签颜色和 [`settings`](#单独的设置)。附加设置保存在 `User/terminal-profile-overrides.json`，身份为“生成器 ID + 稳定键”（例如 `wsl` + 发行版 GUID） |
| Windows Terminal 设置 | `%LOCALAPPDATA%\Packages\Microsoft.WindowsTerminal_8wekyb3d8bbwe\LocalState\settings.json`（以及预览版、非商店安装的对应路径）中的 profile | 与 SSH config 相同：动态读取、监听变化、只读；不写回 Windows Terminal 的文件；按 profile 的 `guid` 附加界面设置。其中的本机绝对路径 `icon` 用作默认图标。隐藏的、没写命令行的（Windows Terminal 自己检测出来的，Muxora 也会检测）和要以管理员身份运行的不取。默认关闭，设置项 `terminal.windowsTerminalProfiles.enabled` 开启 |

命令行、起始目录和环境变量都相同的配置只显示一个，比较命令行时不管引号和 `-NoLogo`，程序路径还不管大小写和斜杠方向；参数里的大小写和斜杠有意义，照原样比。应用自建的优先，其次是 Windows Terminal 的，位置仍是原来那个的；外部配置没有自带图标时保留自动检测到的默认图标。

**配置图标**：本地程序（PowerShell、Windows PowerShell、cmd、Git Bash、MSYS2、Cygwin、Visual Studio）默认取系统里的程序或发行包图标（商店版 PowerShell 先解析应用执行别名指向的实际程序；Git Bash 优先取 `git-for-windows.ico`，MSYS2 优先取 `msys2.ico`，Cygwin 优先取 `Cygwin-Terminal.ico`，Visual Studio 优先取 `devenv.exe`）；WSL 按发行版名称对应系统徽标，认不出的用 Linux 徽标；其余回退到通用终端符号。用户可通过标签或窗格右键菜单和命令面板里的“图标…”（`terminal.profileIcon`）改选为“自动”、任一内置系统徽标、常用符号或本机图片文件；用户自选图标存在 `icon` 字段（内置符号名、`os/<系统 ID>` 或本机图片路径），优先于自动图标。

文件变化后自动重新读取。写坏的文件保留它上次有效的内容，并在状态栏说明。

自动检测或外部来源的配置消失（软件卸载、发行版注销、WT 中删除）时，处理规则与 SSH 别名删除（V0 设计 §5.4）相同：从会话树移除，不保留可启动的旧入口；已经打开的终端继续运行；附加设置随之删除，重新出现同一稳定键时按新条目处理。有文件读不出来，或者 Windows Terminal 来源没有开启时，不能确定配置是否还在，所以不删。

## 4. 启动与进程生命周期

1. **启动**：用 `CreatePseudoConsole` 创建伪控制台，`CreateProcessW` 配合 `PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE` 启动进程。环境变量：继承 Muxora 的环境，再应用配置中的增减；设置 `TERM_PROGRAM=Muxora`、`COLORTERM=truecolor`（对 WSL 通过 `WSLENV` 传入）。
2. **尺寸**：终端尺寸变化时调用 `ResizePseudoConsole`，与显示的列行数一致。
3. **编码**：ConPTY 输入输出为 UTF-8。
4. **进程退出**：设置项 `terminal.closeOnExit`，取值与 Windows Terminal 一致：`graceful`（退出码为 0 时关闭标签，默认）、`always`、`never`。不关闭时在终端末尾显示“进程已退出，代码 n”，按 `Enter` 用同一配置重新启动，标签和窗格位置不变。
5. **关闭标签或重新启动终端**：终端里除了 shell 还有命令行程序在运行时，先询问用户（关闭时通过窗口系统的关闭许可），列出程序名。确认后关闭伪控制台，由系统结束里面的程序。从终端打开的、有自己窗口的程序（编辑器、浏览器）继续运行，也不算在询问里，与 Windows Terminal 一致。设置项 `terminal.confirmOnKill` 可关闭询问。
6. **跨窗口移动**：只转移显示，不重启进程（与 SSH 会话相同的要求）。

### 4.1 管理员权限

普通权限的 Muxora 无法驱动以管理员身份运行的进程的伪控制台（Windows 的完整性级别隔离）。配置可以设置 `elevate: true`：此时打开一个以管理员身份运行的新 Muxora 进程来承载该终端，这个进程的窗口不能与普通窗口合并或互相拖动标签（两个进程之间不共享窗口系统）。这与 Windows Terminal 的行为一致，在界面上明确提示。属于后续阶段。

### 4.2 ConPTY 版本

随包带微软单独发布的新版控制台程序（`conpty.dll` 和 `OpenConsole.exe`），不用系统自带的，和 Windows Terminal 一样，原因见 [现行决定](../decisions.md#windows-控制台程序随包带)。少了 `OpenConsole.exe` 时它会退回系统自带的，终端仍然能用。

## 5. 当前目录与文件面板

本地终端与 SSH 终端一样支持文件侧栏跟随（[V0 设计 §10](v0-design.md#10-终端目录跟随)），但端点是本机文件系统，不经过 SFTP：

| shell | 启动时怎么带上报告 | 路径换算 |
| --- | --- | --- |
| PowerShell | 命令行加 `-NoExit -Command`，在用户的配置加载完之后包住提示函数，输出 OSC 9;9（Windows Terminal 约定）。不用脚本文件，所以执行策略不允许脚本的电脑也能用 | 直接是 Windows 路径 |
| cmd | 环境变量 `PROMPT`，在用户原来的提示符前后加上 OSC 9;9 | 直接是 Windows 路径 |
| Git Bash、MSYS2、Cygwin、WSL 里的 bash | 以 `--posix` 启动，`ENV` 指向一个管道，里面的脚本先关掉这个模式、读登录 shell 该读的文件，再输出 OSC 7。这样它仍是登录 shell，`logout` 和 `.bash_logout` 照常 | MSYS／Git Bash 路径：`/c/Users/u` → `C:\Users\u`，`/tmp` 是系统的临时目录，其他绝对路径相对安装目录换算；Cygwin 路径：`/cygdrive/c/Users/u` → `C:\Users\u`，其他相对安装目录换算；WSL 路径：`/home/u` → `\\wsl.localhost\<发行版>\home\u`，`/mnt/c/...` → `C:\...` |
| WSL 里的 zsh | `ZDOTDIR` 指向一个临时目录，里面的 `.zshenv` 先删掉这个目录，再让 zsh 照常读用户自己的文件，到第一个提示符时才开始输出 OSC 7 | 同上 |
| 其他 shell | 照常启动。自己会报告的（如 fish 4）直接能用 | 同上 |

程序报告的目录当成外部输入：主机名不是本机的不采用（可能来自里面的 SSH）；网络共享不采用，因为打开它会让 Windows 去登录那台服务器；用户自己映射成盘符的照常用，那台服务器是用户选的。快捷方式不跟着走，它可以指向任何服务器。

报告的目录记在窗格里。从这个窗格分割出来的终端、恢复布局后的终端都从那里开始；目录已经不在时用平时的起始目录：先是配置里写的，再是用户主目录。

打开终端就能跟随，用户不用做任何事，**也不改用户的任何文件**，和 VS Code、Ghostty、kitty 一样。只对没有带别的命令的 shell 这么做；命令行里写了要运行什么的照原样启动。设置 `terminal.shellIntegration.enabled` 可以关掉，关掉后没有目录报告，文件面板显示“目录跟随未启用”。同一套脚本也输出 OSC 133，用于命令完成通知和提示符跳转。

## 6. 界面入口

- 标签栏“+”按钮旁的下拉菜单列出全部本地配置和最近使用的 SSH 会话，每项带对应图标，按检测到的、自建的、Windows Terminal 的、SSH、通用标签页分组，底部经分隔线列出“设置”（`window.settings`）；“+”本身打开默认配置。
- 顺序可以由用户排：设置 `terminal.profileOrder` 按配置 ID 列出，没列到的按上面的默认顺序跟在后面。菜单、选择列表和 `Ctrl+Shift+1` … `9` 用同一个顺序，看着菜单就知道按哪个数字。
- 命令：`terminal.new`（打开默认配置；它是窗口系统“新建标签”的默认命令，所以也绑着 `Ctrl+T` 和 `Ctrl+Shift+T`；焦点在终端里时 `Ctrl+T` 归终端里的程序，只有 `Ctrl+Shift+T` 有效）、`terminal.newWithProfile`（快速输入选择配置）、`terminal.addProfile`（填名称、命令行和起始目录，新建一个配置）、`terminal.duplicateProfile`（同上，先填好当前终端的内容）、`terminal.profileIcon`（为当前终端的配置选择图标）、`terminal.openProfile.1`、`.2`……（按新建菜单中的顺序，每个配置一个；前九个默认绑 `Ctrl+Shift+1` … `9`）。
- 会话树中有“本地”分组，按来源和类型排列（按名称排序时按名称排列）；右键：打开、在新窗口中打开、设置…、标签颜色…、更换图标…、设为默认、复制为新配置、在资源管理器中打开起始目录、隐藏。标签颜色取自标签配色表 `tabs.colors`，在列表行尾显示小圆点并在打开的终端标签上应用对应颜色。
- 设置：`terminal.defaultProfile`、`terminal.windowsTerminalProfiles.enabled`，以及每个配置的设置页（`settings.content`，复用全局设置页的布局和控件，与自建会话和 SSH config 主机共用同一编辑方式，也可从终端标签右键菜单的“设置…”打开）。

本地和 SSH 终端共用：

- **标签标题**：设置 `terminal.tabTitle` 是一个模板，默认 `${profile}`，也就是配置或会话的名字。还能写 `${title}`（程序用 OSC 0／2 设的标题）、`${host}`（服务器）和 `${cwd}`（当前目录）。程序能不能改标题就看模板里有没有 `${title}`，不另设开关。算出来是空的就显示名字。用户改过名的标签一直用那个名字，把名字清空就恢复按模板显示。
- **鼠标**：选中即复制（`terminal.copyOnSelect`），中键粘贴，右键默认粘贴，`terminal.rightClickBehavior` 设为 `menu` 时打开菜单，最前面是复制和粘贴。程序自己用鼠标时点击只给程序，按住 `Shift` 就归终端。
- **粘贴多行**：程序会把每一行当场执行时先问（`terminal.confirmMultilinePaste`）；程序支持整段粘贴时不问。
- **回滚历史**：设置 `terminal.scrollbackLines` 控制每个终端保留的历史行数，默认 `10000`，范围 `0`–`100000`（`0` 关闭回滚并清空已有历史），按整页（数百行）裁剪，可按配置或主机单独设，改后立即作用于已打开的终端。空闲时终端核心会增量压缩历史以控制内存。
- **拖入文件**：把文件拖到终端窗格时只接受复制动作，按当前 shell 换算路径并引用（PowerShell 单引号并转义四种 Unicode 单引号、cmd 双引号、Git Bash／MSYS2 `/c/...`、Cygwin `/cygdrive/c/...`、WSL `/mnt/c/...` 及本发行版 `\\wsl.localhost\<发行版>\...` → `/...`、SSH 远端条目用远端 POSIX 路径而本机文件保留本机路径并按 POSIX 引用），多个文件以空格分隔且不自动回车；程序开启括号粘贴时经括号粘贴发送。任一路径含控制字符（C0、DEL、C1）时整次拒绝并在状态栏说明原因。

### 单独的设置

一个本地配置或一台 SSH 主机可以有自己的终端设置，没写的跟全局走。写在它的 `settings` 里，键就是设置 ID，值的写法和 `settings.json` 一样：

```json
{ "pwsh": { "settings": { "terminal.fontSize": 14, "terminal.closeOnExit": "never" } } }
```

- 位置：自建的本地配置写在自己的文件里，其他本地配置写在 `terminal-profile-overrides.json`，SSH config 里的主机写在 [`ssh-alias-overrides.json`](v0-design.md#122-主机的附加设置)。
- 改了马上作用到已经打开的终端；只在启动时起作用的（目录报告）从下次打开开始。
- 只有和内容有关的设置能单独设：文字怎么显示、服务器用的编码和换行、标签标题、退出后关不关、粘贴多行问不问、目录报告、日志、触发器、登录脚本、在不在 tmux 里运行和什么时候叫用户。选中即复制、右键做什么是用户的操作习惯，每个终端不一样反而容易按错，所以只有全局的。
- 写错的值、不能单独设的设置不起作用，状态栏说明是哪一项。

## 7. 规模与性能

本地终端也要支持同时打开数百个：

- 每个终端的 ConPTY 输出读取不各占一个线程。ConPTY 要求用管道连接，`CreatePipe` 创建的匿名管道不支持重叠 I/O，因此改为自己创建一对命名管道（`CreateNamedPipeW` 加 `FILE_FLAG_OVERLAPPED`，客户端一端交给 ConPTY），用系统线程池的少量线程处理全部终端的读写。
- 输出进入终端核心后按帧合并绘制；不可见的终端不生成渲染数据。
- 输入写入使用有界队列；进程一直不读输入时不无限缓存：积压太多后拒绝新的输入，并在状态栏说明没有发送。

## 8. 文字怎么显示

本地和 SSH 终端相同。名字和取值沿用 Windows Terminal、VS Code 里最常见的写法：

| 设置 | 默认 | 含义 |
| --- | --- | --- |
| `terminal.fontFamily` | Cascadia Mono，没有时用 Consolas | 可以写几个，用逗号分开。前面的字体里没有的字从后面的取，最后是默认字体 |
| `terminal.fontSize` | 12 | 磅，默认值和 1 到 128 的范围都与 Windows Terminal 相同 |
| `terminal.fontFeatures` | 无 | OpenType 特性，例如 `{"ss01": 1, "calt": 0}` |
| `terminal.ligatures` | `false` | 编程连字，例如 `->`、`!=` 合成一个图形 |
| `terminal.fontWeight`、`terminal.fontWeightBold` | 常规、粗体 | 平常和粗体文字的笔画粗细，从最细到最粗九档。字体没有这一档时用最接近的 |
| `terminal.lineHeight` | 1 | 行高，是字体自己行高的几倍。文字留在行的中间 |
| `terminal.letterSpacing` | 0 | 每个格子加宽或收窄多少像素 |
| `terminal.boldBrightColors` | `true` | 粗体文字用了八种基本颜色时，换成对应的亮色，和 xterm、VS Code、Windows Terminal 一样 |
| `terminal.textBlinking` | `true` | 程序要求闪烁的文字是否真的闪 |
| `terminal.antialiasingMode` | `grayscale` | `grayscale`、`cleartype`、`aliased`，区别见 [字体](ui-design-system.md#24-字体) |
| `terminal.builtinGlyphs` | `true` | 制表符、方块、盲文和 Powerline 符号由 Muxora 按格子大小画，行高改变后仍然接得上。关掉后用字体里的 |

连字只改变画出来的样子，每个字符仍占自己的格子，选择和复制不变。颜色、粗体或选中状态不同的字符不连，因为合成的图形只能是一种样子；光标所在的字符也不连，看得清正在改哪一个。

### 服务器和设备的编码和换行

终端核心只认 UTF-8 和 xterm 的写法，老服务器和设备不一样时，在进出终端的地方转换，所以显示、搜索、日志和触发器看到的都是转换后的文字。都能给一台主机、一个会话单独设，编码还能在一个终端的右键菜单里临时换；本机的程序一律用 UTF-8，不受影响。

- **编码**（`terminal.encoding`，默认 UTF-8）：在 GB18030、Big5、Shift_JIS 等常见的编码里选。不自动识别，因为几个字节常常在几种编码里都说得通。
- **回车键、退格键发送什么**（`terminal.enterSends` 默认 CR，`terminal.backspaceSends` 默认 DEL）。
- **输出的换行方式**（`terminal.outputNewline`，默认 CR LF）：有的设备只发其中一个，不补齐就会每行越来越靠右，或者叠在一行里。
- **显示键入的内容**（`terminal.localEcho`，默认关）：用于串口和不经协议的 TCP 连接上不回显的设备。SSH 和 Telnet 由对端决定，不看这一项。
- **每发一行后停顿**（`terminal.linePauseMs`，默认 0）：只用于 Telnet、不经协议的 TCP 和串口，粘贴很多行时有的设备来不及收。

在终端里用 XMODEM、YMODEM、ZMODEM 传的文件不经过这些转换。

### 颜色和光标

- **配色方案**（`terminal.colorScheme`，默认 Campbell）：和界面主题分开选。内置的取自 Windows Terminal，自己的写在 `terminal.colorSchemes` 里，格式也与它相同，所以网上按这个格式发布的方案可以直接粘贴。同名时用自己写的。没写的颜色用 Campbell 的。
- 选中的文字保留自己的颜色；方案的选区颜色和背景一深一浅时，这样会看不清，就改用黑色或白色。
- **背景图**（`terminal.background.image`，默认没有）：铺在背景色上面、文字下面，程序自己给文字加的底色盖在它上面。`opacity` 调浓淡，越低背景色露出越多；`fit` 选怎么铺（默认填满，多出来的裁掉），`position` 选对齐哪一边。每个窗格各铺一张；动图只显示第一帧。读不出来时在状态栏说明，用回背景色。
- **透出桌面**（`terminal.background.transparency`，默认 0，不透明）：窗口后面的东西从背景色和背景图里透出来，由系统合成，不用取桌面画面。文字、程序自己加的底色和程序显示的图片保持不透明，和 Windows Terminal、iTerm2 一样；标签栏等窗口的其他部分也不透。这时文字改用灰度平滑：ClearType 让一个像素的红、绿、蓝各按不同比例和背景混合，而窗口交给系统合成时每个像素只有一个透明度。
- **自动对比度**（`terminal.minimumContrast`，默认 4.5，范围 1 到 21，1 关闭）：文字和它身后的颜色太接近时，把文字调亮或调暗到看得清，色相尽量不变。做法、默认值都和 VS Code 相同，数值是 WCAG 的对比度，4.5 是它对正文的要求；Windows Terminal、iTerm2、Ghostty、kitty 也有。跟着配色方案和程序自己加的底色算，所以换了背景马上跟着变。制表符、方块和 Powerline 符号不调，它们要和旁边的底色接上；变暗的文字只要求一半，仍然看得出暗。有背景图或透出桌面时也只按背景色算，不管透进来的是什么，和 VS Code、Ghostty、iTerm2 一样。
- **光标**：程序没有自己选时用下面的样子。程序只能在方块、竖线和下划线里选；选的和用户的是同一类时，仍用用户的那一种（程序要方块，用户设的是半截方块，就画半截方块）。`terminal.programCursor`（默认开）关掉后，程序选的形状和闪不闪都不理。

| 设置 | 默认 | 含义 |
| --- | --- | --- |
| `terminal.cursorStyle` | `block` | 方块、竖线、下划线、双下划线、空心方块、半截方块（Windows 老控制台的样子） |
| `terminal.cursorStyleInactive` | `outline` | 没有焦点时：空心方块、方块、竖线、下划线、不显示，或者不变 |
| `terminal.cursorWidth` | 1 | 竖线、下划线和空心方块的边有几像素粗 |
| `terminal.cursorHeight` | 25 | 半截方块占格子的百分之几 |
| `terminal.cursorBlinking` | `false` | 闪不闪 |
| `terminal.cursorBlinkStyle` | `blink` | 怎么闪，名字和样子都取自 VS Code 的编辑器：`blink` 一亮一灭，`smooth` 淡入淡出，`phase` 淡得更慢，`expand` 上下收起再展开。后三种是动画，光标停下不动一会儿后停在亮着的样子，不一直占用显卡 |
| `terminal.cursorMovement` | `jump` | 换位置时：`jump` 直接到，`slide` 平滑移过去（VS Code），`trail` 拖着一条尾巴过去，近的一边先到、远的一边跟上（kitty） |

闪烁的快慢跟随系统；系统关掉动画时，闪烁和移动都没有动画。滚动历史、改变大小、切换标签时光标直接到位，不从旧位置飞过来。

## 9. 日志和保存文字

本地和 SSH 终端相同，从这一节起都是。

- **自动记录**（`terminal.log.enabled`，默认关）：每个终端打开时开始写一个文件，断线重连后接着写同一个。也可以用命令只记录当前这个终端，或者把它现有的全部文字存成文件。
- **内容**（`terminal.log.format`）：默认是显示出来的文字，一行写完（光标离开那一行）才记，所以改过的命令、反复刷新的进度只留最后的样子；全屏程序（`vim`、`less`）的画面不是一行行的文字，不记。选 `raw` 时原样记下程序输出的全部字节。
- **只记输出**：键盘输入不记，所以不回显的密码不会进日志。开着本地回显时，自己输入的字显示在屏幕上，也就在文字日志里；`raw` 只有设备发来的。触发器和登录脚本不理会本地回显，否则自己发出的字会再次触发自己。
- **文件**（`terminal.log.path`）：不是完整路径时放在用户的“文档”里，文件名可以带终端名、主机、日期和时间；重名就加编号，从不覆盖。每收到一批输出就写进去，别的程序可以同时看。
- 不限大小、不轮转：日志是用户要留的东西，悄悄删掉前面的反而会丢。写不进去（例如磁盘满了）就停止记录并在状态栏说明。

## 10. 触发器和登录脚本

都写在设置里，可以按配置或主机单独写。匹配用正则表达式，看的是显示出来的文字，不含控制码。

- **高亮**（`terminal.triggers` 里的 `foreground`、`background`）：匹配到的文字换成这个颜色，写 `#1e90ff` 或配色方案里的名字（`red`、`brightRed`），后者随方案变。只改显示，所以历史里已有的文字也算，复制和日志不变；全屏程序的画面不改，它们有自己的配色。
- **触发器**（`terminal.triggers`）：某一行输出写完后匹配，匹配到就在状态栏提示（`notify`）、往终端里输入文字（`send`）或执行一个命令（`command`，Lua 注册的命令也行，匹配到的内容放在参数 `captured` 里）。`notify` 和 `send` 里的 `$0` 到 `$9` 换成匹配到的内容。
- **登录脚本**（`terminal.loginScript`）：登录后按顺序等服务器问（`expect`），再回答（`send`），用于堡垒机选机器这类固定的问答。问题后面往往没有换行，所以没写完的行也看。每次重连都从头来；标了 `optional` 的一步可以不出现。更复杂的流程用 Lua。
- 登录脚本不是放密码的地方：设置文件是明文，设置的说明里写明这一点。登录密码由 [凭据](v0-design.md#61-基础连接能力) 处理。

## 11. 同时输入

几个终端编成一组，在其中一个里敲键、用输入法或粘贴，其他的都收到；每个终端按自己的程序要的方式编码，所以一边是 `vim`、一边是 shell 时方向键都对。命令可以把当前终端、标签里或窗口里的所有终端加进来，再执行一次就移出。

- 组跨标签和窗口，全应用只有一个。鼠标和滚动只作用于自己那个终端。
- 粘贴多行时只问一次，回答对所有终端有效。只要有一个需要问，回答之前哪个都不发。
- 处在标记模式的终端收不到，退出后再收（tmux 也是）：用户正在里面看，不会想让内容变。
- 误把命令发到别的机器后果很重，所以同时输入时每个收到的终端都有一圈黄框（Windows Terminal 也用边框），状态栏一直显示有几个终端，点一下就停。

### 撰写栏

窗口下面有一条输入栏，写好一段内容再发给一个或多个终端：发出去之前随便改，终端里的程序看不到。它是工具条里的一条，见 [窗口交互](window-interaction-design.md#工具条与标题)，默认显示，可以隐藏、移动、拉宽，行数多时往上长，到一定高度后在里面滚动。

- **发给谁**写在最左边，点开可以换：当前终端、这个标签组的终端、所有 SSH 终端、所有终端，后三个带数量。每个窗口各选各的，程序重开后总是回到当前终端：误发给所有机器的后果很重，不能是一个忘了的旧设置造成的。
- 选当前终端时，正在和它同时输入的终端也收到。选别的范围时只发给范围里的终端，每个一次。没有连接、正在重连或传文件、以及处在标记模式的终端收不到；一个都收不到时内容留着，状态栏说明。
- `Enter` 发送，`Shift+Enter` 换行，发完清空，光标留在栏里接着写。内容按粘贴送进去，再送一个回车：程序认得粘贴标记时，多行内容会作为一整段收到，不会一行一行地执行。不再问多行粘贴的确认，因为内容是用户在这里写好、看过的。
- 光标在第一行时按 `↑` 找回之前发过的，在最后一行按 `↓` 往回走，直到正在写的那段。发过的内容只留在内存里，因为里面可能有密码。
- `Esc` 回到终端。命令 `terminal.compose` 跳到撰写栏，栏隐藏着时先显示出来，默认没有快捷键。

## 12. 提示符和命令输出

[目录报告](#5-当前目录与文件面板)的脚本也标出每个提示符和命令的开始、结束，因此可以跳到上一个、下一个提示符（`Ctrl+Shift+↑`／`↓`），以及选中上一条命令的全部输出。shell 没有带上脚本时这些命令不起作用。

## 13. 搜索

`Ctrl+Shift+F` 在终端右上角打开搜索条，浮在内容上面，不改变终端的行数。它是玻璃，用系统键盘那种材质：普通玻璃在这么小的尺寸上几乎不模糊，盖在满屏文字上看不清。查找屏幕和全部历史，匹配处都高亮，当前的一处用另一种颜色。选中的一行文字直接成为要找的内容。

先到最新的一处；`Enter` 或 `F3` 往上（更早），加 `Shift` 往下，到头后绕回去。终端里要找的多半是刚过去不久的输出，所以默认往上，与 VS Code 相同。`F3` 只在搜索条打开时由应用使用，平时归程序。`Esc` 关闭搜索条，焦点回到终端。

可以区分大小写（`Alt+C`）、只找整词（`Alt+W`）、用正则表达式（`Alt+R`），默认都关，按键与 VS Code 相同。在右边缘折行的一行算一行，不跨行匹配。正则写错时在结果的位置说明。

边找边显示结果，大量历史也分成小段查，不卡界面；搜索期间的新输出接着查。终端核心自带的搜索只能不分大小写地找原文，所以是在它给出的文字上自己查。

## 14. 叫用户回来

用户在别的标签或别的程序里时，终端里发生了下面的事就记到它的 [窗格活动](pane-activity-design.md) 上，任务栏按钮闪烁；用户回到这个终端就清掉。正看着的终端不提醒。

- **长命令结束**（`terminal.longCommandSeconds`，默认 0，不提醒）：运行得够久的命令结束时说明用了多久、成功还是失败。和 [提示符](#12-提示符和命令输出) 一样要 shell 带上脚本。默认关与 Ghostty、kitty 相同。
- **程序说的状态和通知**（`terminal.allowProgramStatus`，默认开）：OSC 7501、OSC 9 和 OSC 777。服务器上的程序也能发，所以文字只取一行、限制长度、去掉会打乱显示顺序的字符，并且可以按主机关掉。
- **响铃**（`terminal.bell`，默认只记一条通知）：可以另外响系统提示音、闪任务栏，或者两样都要。Tab 补全之类的小事也会响铃，所以默认不打扰。
- **连接断开或程序出错退出**。

状态栏显示有几个终端需要处理，点一下依次转过去。

## 15. 在终端里传文件

在服务器上执行 `sz 文件` 或 `rz`，Muxora 从输出里认出 ZMODEM 的开头，就接过这段传输：`sz` 的文件存到这台电脑，`rz` 则让用户选要发过去的文件。适合临时传一两个文件、给设备刷固件，也适合隔着跳板、容器或 `sudo` 传，因为走的就是终端这条通道；大量文件用文件标签页。

交换机、开发板的引导程序常常只有 XMODEM 或 YMODEM。这两种没有认得出的开头，所以由用户先让设备开始，再从终端右键菜单的“XMODEM/YMODEM”里选接收或发送；对方一分多钟还没开始就结束。

- **文件放哪里**：ZMODEM 和 YMODEM 带着文件名，接收时只需要一个文件夹，默认每次用系统对话框问，也可以在设置里指定（可按会话设）。XMODEM 不带文件名，接收时要给出文件，一次只能传一个。同名的都不覆盖，新的一份名字后面加序号，与文件标签页的“两个都留”一样，所以选文件时也不问要不要替换。没收完的不会留下看着完整的半个文件。
- **XMODEM 不带文件大小**，收到的文件末尾可能多出凑满一块的 `0x1A`。不去掉它们：固件本身也可能以它结尾，去掉就坏了。YMODEM 带大小，收到的和原来一样。
- 接收 YMODEM 时不用不等确认的 `-G` 方式：它丢一个字节就整批作废，而串口控制台常常没有流控。
- **进度**显示在终端里正在传的那一行，每个文件传完留下一行结果。这时键盘输入不发给对端，只有 `Ctrl+C` 有用：取消传输，设备随后写出的提示符照常显示。选文件时取消也一样。
- 传输期间关闭标签，和有程序在运行时一样先问。
- ZMODEM 发送遇到服务器上已有同名文件时，由 `rz` 决定收不收；它不收的在终端里说明，接着传下一个。

**`trzsz`**（`tsz`、`trz`）也认得，服务器上要装它。它只用普通文字，所以在 tmux 里、在本机的 shell 里运行的 `ssh` 和 WSL 里都能用；`tsz -d`、`trz -d` 传整个文件夹。文件放哪里、同名怎么办、进度和取消都和 ZMODEM 一样，服务器要求覆盖（`-y`）时也不覆盖这台电脑上的文件。在 tmux 里传完的结果由它写在屏幕上，Muxora 自己写的会在 tmux 重画时消失。

ZMODEM 要用控制字符，Windows 的控制台会滤掉它们，所以本机的 shell 和在里面运行的 `ssh` 用不了；从 Muxora 直接连的 SSH 终端不经过控制台。服务器上的 tmux 同样会拦住，要在 tmux 外执行。

**WSL 里的 `sz`、`rz` 不走 ZMODEM**：WSL 的文件本来就能从 Windows 读写，所以 Shell 集成在 bash 和 zsh 里换上两个同名的函数，它们只把文件或当前文件夹的路径告诉 Muxora，由文件标签页用的那套传输来复制。不用装 lrzsz，能传整个文件夹，进度在传输列表里。存到哪里、同名怎么办和上面一样，只是 `rz` 遇到同名的总是问，不管文件标签页设成怎样：命令可能在任何文件夹里执行。Windows 访问不到的路径会说明，不传。路径用一个约定的转义序列发出来，带着每次启动都不同的密钥，别的程序（包括经 `ssh` 登录的服务器上的）发不了，没有密钥的一律不理。用户自己定义了同名别名或函数时用用户的。fish、tmux 里和关掉 Shell 集成时，仍是原来的 `sz`、`rz`。

## 16. 显示图片

`kitten icat`、yazi、`chafa`、`img2sixel`、`imgcat` 等程序可以用 Kitty、Sixel 或 iTerm2（`OSC 1337`）图片协议把图片画在终端里，本机的终端和 SSH 终端都能用，不用打开任何设置：终端在 `DA1` 里声明支持 Sixel（`4`），并回答 Kitty 的图片查询、`XTSMGRAPHICS`（颜色寄存器数和最大像素尺寸）和 `OSC 1337;ReportCellSize`。图片随文字滚动、进历史，放得下就按程序要的大小，超出窗格的部分不画；Kitty 图片协议还支持把图片放在文字和底色之间或底色后面，以及播放动图（看不见时停下）。

- **只收程序直接发来的图片内容**。Kitty 协议里只给文件名或共享内存名字的请求一律拒绝；iTerm2 协议里只处理带 `inline=1` 的 `File=` 和 `MultipartFile`／`FilePart`／`FileEnd`，不带 `inline=1` 的是下载文件，不理会。
- Sixel 最多 4096 种颜色，每边最多 16384 像素，支持透明背景（`P2=1`）、不滚屏的显示模式（`?80`）和画完后光标停在图片右侧（`?8452`）；iTerm2 内联图片支持按原图大小、格数、像素（`px`）或视口百分比（`%`）指定宽高，支持 `preserveAspectRatio` 和 `doNotMoveCursor`。
- 三种协议共用同一份图片内存上限：每块屏幕最多保留 320 MB 的图片，超过后最早的先丢掉；单张超过上限的不显示。
- 选择和复制只管文字，图片不算。重启后恢复的历史里没有图片。
- 不改 `TERM`，也不冒充别的终端。只看终端名字、不询问的程序，要自己指定图片协议。
- Windows 的控制台不知道 Kitty 和 iTerm2 图片让光标下移了几行，Sixel 则按 10×20 像素一格推算，和实际字号不同就会差几行。所以 cmd 和 PowerShell 的 Shell 集成在每个提示符前让控制台重新向终端询问位置，提示符和打的字都在图片下面。自己会询问位置的程序也不受影响；不问的程序可能把字写在图片上。SSH 终端没有这个问题。

## 17. 下拉终端

命令“下拉终端”从屏幕上边放下一个装着终端的窗口，再按一次收起，里面的程序一直在运行。它的快捷键在别的程序里也有效，默认不设，由用户在快捷键页选：同类产品的默认键各不相同，占用全局快捷键也会影响别的程序。选的键已经被别的程序占用时，在状态栏说明。

- 出现在鼠标所在的屏幕和当前虚拟桌面，贴着上边、占满宽度，高度起初是一半。只能拖下边改高度，到退出程序为止都记得。
- 它在前面时再按就收起；不在前面时是叫到前面来。收起后不留在任务栏和窗口切换里，键盘回到原来的窗口。最小化就是收起。
- 失去焦点时收起，和总在最前，各有开关，默认都开。它自己的菜单和对话框不算失去焦点。
- 从上往下展开、从下往上收起，系统关了动画就直接出现和消失。
- 它就是一个[不属于任何完整窗口的轻量窗口](../../modules/window-system/README.md)，可以开几个标签、分屏。关掉以后再按是新的；不随布局保存，和最后一个完整窗口一起关闭。

## 18. 鼠标、键盘和粘贴的习惯

都是用户自己的操作习惯，只有全局设置，不能给一台主机单独设；粘贴前问不问除外。

**粘贴和复制**

- `terminal.trimPaste`（默认开）：只粘贴一行时去掉末尾的空白，免得带上换行当场执行。多行的原样粘贴。和 Windows Terminal 相同。
- `terminal.confirmLargePaste`（默认开）：超过 5 KiB 先问，界限和 Windows Terminal 相同。和“粘贴多行”合在一个窗口里问，只问一次。
- `terminal.copyFormatting`（默认关）：复制时除了文字还带上颜色、粗体和字体（HTML），粘贴到 Word、邮件里和终端里看到的一样。粘贴到只收文字的地方不受影响。
- `terminal.copyWithFormatting`：命令，不看上面的设置，这一次带格式复制。
- `terminal.allowClipboardWrite`（默认开）：程序能不能改剪贴板（OSC 52）。能不能的其他条件见 [V0 设计](v0-design.md#72-term-与通用现代能力)。

**鼠标**

- `terminal.rightClickBehavior`、`terminal.middleClickBehavior`：右键可以粘贴（默认）、打开菜单、有选中的就复制否则粘贴、选中鼠标下的词并打开菜单、什么都不做；中键可以粘贴（默认）或什么都不做。
- `terminal.wordSeparators`：双击选词时在哪些字符处断开。默认和 VS Code 相同，空格总是断开。
- `terminal.altClickMovesCursor`（默认开）：在命令行里 `Alt+单击`，把光标移到点的地方，相当于替用户按了足够次数的左右方向键，宽字符算一次。只在正在输入命令时起作用，要知道命令行从哪里开始，所以需要 [Shell 集成](#12-提示符和命令输出)；没有集成时只在光标所在的那一行起作用。
- `terminal.wheelSpeed`（默认 1）：滚轮快慢的倍数；`terminal.fastWheelSpeed`（默认 5）：按住 `Alt` 时再乘几倍。
- `terminal.ctrlWheelZooms`（默认开）：`Ctrl+滚轮` 改这个终端的字号，`terminal.fontSizeReset` 命令改回设置里的大小。只改这一个，不写进设置。
- `terminal.hidePointerWhileTyping`（默认关）：打字时藏起鼠标指针，一动就回来。
- `terminal.focusFollowsMouse`（默认关）：鼠标移到哪个窗格，焦点就到哪个，不用点。只在 Muxora 是当前窗口、没有按着鼠标键、没有打开菜单、也没有在输入框里打字时。

**键盘和滚动**

- `terminal.ctrlAltIsAltGr`（默认开）：`Ctrl+Alt` 当作 `AltGr`，在德语等键盘上打出 `@`、`{`。关掉后程序收到的是 `Ctrl+Alt` 组合键，键盘上真的 `AltGr` 照常打字。
- `terminal.scrollOnInput`（默认开）、`terminal.scrollOnOutput`（默认关）：打字时、有新输出时，是否从历史回到最新的地方。

**用网页搜索**：命令 `terminal.searchWeb` 用浏览器搜索选中的文字，地址写在 `terminal.searchWebUrl`（`%s` 是选中的文字，默认必应，与 Windows Terminal 相同）。

## 19. 命令片段和录制

**命令片段**（对标 Xshell 的快速命令集、SecureCRT 的按钮栏和 Command Manager、iTerm2 的 Snippets、electerm、Termius）：把常用命令存下来，点一下或按一个键就发到当前终端。

- 存在 `User/snippets.json`，是一个数组，每项有 `name`、`text`，可以有 `folder`（分组）、`description`、`enter`（默认 `true`，发送后按回车）和 `hosts`（只在这些会话或主机上列出）。不放密码：文件是明文。
- `text` 可以有几行，按粘贴的方式发，所以 `terminal.linePauseMs` 对它同样有效。`${名字}` 是要填的地方，`${名字:默认值}` 带默认值，发送前在一个窗口里一起问；`${clipboard}`、`${selection}`、`${host}`、`${cwd}` 自动填好；几个终端同时输入时，`${host}` 和 `${cwd}` 各填各的。等待填写时重新连接过的终端不发：那可能已经是另一台机器。
- **只有一个命令“发送片段”**（`terminal.sendSnippet`），片段是它的选项，不各自成为命令，免得命令框里全是它们：不带参数时在命令框里按名称、分组和内容找，回车发送；带上参数 `snippet`（`名称` 或 `分组/名称`）就直接发那一条。终端的右键菜单里也是这一项。
- **快捷键绑在“发送片段”加参数上**（和 VS Code 的“插入片段”一样），存在 `keybindings.json`，快捷键设置里看得到是哪一条，也能改。修改片段的窗口里可以直接录一个键，改名时一起更新；和别的命令重复时说明是哪个。片段文件里不另存快捷键。
- **片段栏**是工具条里的一条，默认不显示，`terminal.snippetBar` 显示或隐藏。左端选分组（相当于 Xshell 的“集”），右边每条片段一个按钮，点一下就发，放不下的收进末尾的菜单；右键可以只填进命令行不按回车、修改、删除。它只列出适合当前终端的片段，换到另一台主机时自动跟着换，不用像 Xshell 那样给每个会话指定一集。
- 片段栏显示着、焦点在终端里时，`Ctrl+F1`～`Ctrl+F12` 发送栏上的第 1～12 条（和 Xshell 一样）；不显示时这些键照常给程序。
- 其他命令：`terminal.addSnippet`（先填好选中的文字）、`terminal.editSnippets`（挑一条来改，或打开文件）。正在[同时输入](#11-同时输入)时，一起收到。
- 命令补全把片段列为一种来源，只填进命令行，不按回车。

**录制和回放**（对标 iTerm2、SecureCRT、Xshell 录制脚本、Tera Term 的宏）：

- `terminal.macro.record` 开始或停止录制当前终端收到的键入和粘贴，`terminal.macro.play` 回放上一次录的（只记到 Muxora 退出），可以带次数，终端不再接收输入或重新连接过就停，`terminal.macro.playTimes` 先问次数，`terminal.macro.save` 把它存成片段；有方向键、Tab 之类的按键时存不了，并说明原因。录制时状态栏写明，点一下停止。
- 只录送给程序的内容，不录画面和时间间隔。终端正在问密码时键入的不录，状态栏说明漏了什么；这靠提示的文字认出来，和[命令历史](command-autocomplete-design.md)认密码的办法相同。

## 20. 滚动条标记和窗格提示

- `terminal.scrollBarMarks`（默认开）：滚动条上用小横线标出每条命令的位置，成功、失败、正在运行颜色不同，没说结果的用文字颜色；搜索时在旁边一列标出找到的地方。点一下跳过去：命令跳到最上面一行，搜索结果连同上下文一起显示。颜色取自终端配色。标记和滚动条一起出现和消失，搜索时一直在。命令的位置来自 [Shell 集成](#12-提示符和命令输出)，只记最近的一批：滚动条上再多也分不开。
- `terminal.dimInactivePanes`（默认 0，到 90%）：一个标签里有几个窗格时，没有焦点的暗多少。只有内容向背景色靠拢，背景和背景图不变，所以深浅配色、透明背景都合适。
- `terminal.showSizeOnResize`（默认开）：拖动窗口或窗格的边时，在终端中间显示行列数，停下后消失。第一次打开、展开侧边栏等不是拖动引起的变化不显示。

## 21. 锁定应用

离开电脑时不让别人看到终端、用已经连上的服务器（对标 Xshell 和 SecureCRT 的锁定、MobaXterm 的主密码）。连接不断，程序照常运行。

- 命令 `app.lock`（“文件”菜单）马上锁；`app.lock.afterMinutes`（默认 0，不自动锁）在这么久没有操作 Muxora 后锁；`app.lock.withScreen`（默认关）跟着系统锁屏一起锁；`app.lock.onStart`（默认关）启动时先锁着。都在设置的“锁定”一页。
- 锁着时窗口留在原处但没有内容，标题只写“Muxora 已锁定”。键盘、鼠标、拖放和关闭窗口都不起作用，AI 程序的调用全部拒绝，正在等的也马上返回。后来冒出来的窗口（例如重连时问密码）同样看不到，解锁后再回答。
- 从命令行或另一个程序来的打开请求等到解锁后再做；系统通知只说有事，不写是什么。用户自己的 Lua 脚本照常运行，锁着时没有办法从界面启动新的。
- **怎么解锁**：转到任意一个窗口就会问。用系统的验证（Windows Hello：PIN、指纹、人脸），不另设密码。没有设 Windows Hello 的电脑才用自己设的密码，第一次锁定时让用户设；只存加盐的 Argon2id 哈希，放在系统的凭据库里。两样都没有时不自动锁，否则没人能打开。
- Muxora 不在前台时锁定不抢焦点，用户转回来才问。
- 它挡的是坐到电脑前的人，不是同一个账户里运行的程序；设置里写明。替 ssh 等程序签名的密钥代理是另一个程序，不受它影响，仍按自己的规则询问。

## 22. 防止空闲断开

`terminal.keepAlive.seconds`（默认 0，不发）：这么久没有键入时，发送 `terminal.keepAlive.text`（默认空字符 `\0`，能写空格、`\n` 等）。对付会踢掉空闲用户的 shell 和堡垒机；SSH 自己的保活（`ServerAliveInterval`）只保住网络连接，这些地方不认。只发给别的电脑：本机的 shell 没人会断开，而 cmd 会把空字符显示成 `^@`，PowerShell 会当成 `Ctrl+空格` 去补全。全屏程序运行时和提示输入密码时也不发，免得当成按键或混进密码。能给一台主机单独设。
