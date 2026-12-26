# 阶段 7：终端与会话接入

**目的**：在窗口系统上接入真实业务：终端核心与显示、本地终端、SSH 会话、SFTP 文件面板、X11，以及命令行启动请求。技术选型以 [V0 设计](../design/v0-design.md) 第 2、6、7、9–11 节为准；对标清单见 [业务功能对标](feature-parity.md)。

本阶段除 7.3（本地终端）和 7.4（会话目录与 SSH config）已经展开到子步骤外，其余步骤比前几个阶段粗一级：每一步都会产出新的模块或子系统，开始前要先把该步骤展开成能单独提交、单独验证的子步骤，写在本文件里。下面给出每一步的边界、接口草案、验证方式和完成标准，作为展开的依据。

**阶段约束**：

- 遵守 [代码规范](../code.md)：协议与解析不占 GUI 线程；所有队列、缓存、历史有上限；异步结果携带实例 ID 和代次；跨窗口移动只转移归属，不重建连接。
- 每个第三方库通过一个适配层接入，第三方类型不出现在适配层之外的头文件中。
- 未完成真实协议验证的功能，不对用户说成“支持”。
- 阶段 2 和 4 不是硬性前置。

---

## 7.3 本地终端（ConPTY）

设计见 [本地终端设计](../design/local-terminal-design.md)。支持 Windows PowerShell、PowerShell 7、cmd、各 WSL 发行版、Git Bash，后续加入 VS 开发者命令行、MSYS2、Cygwin。WSL 通过 `wsl.exe` 在 ConPTY 中运行，**不经过 SSH**。

**为什么先做本地终端**：不依赖网络和服务器，就能在真实应用中验证终端显示、输入、选区、复制粘贴、标题、链接、搜索，以及窗口系统的按键优先级、可见性通知、跨窗口移动不重建会话。SSH 终端复用这里的终端内容控件，只替换传输层。

### 7.3e 界面入口

**实现**：

1. “+”旁的下拉加上“设置…”。
2. 会话树“本地”分组（7.4 的会话树完成后）；右键菜单按设计 §6。
3. 每个配置的详情／设置页：自建配置可编辑全部字段；其他来源只读显示命令行与来源，只能编辑附加的界面设置。附加设置里的隐藏、显示名和 `settings` 已经能用，还要加分组、图标和标签颜色；拖动排序写 `terminal.profileOrder`；合并掉的相同配置在详情里列出它们的来源。

**测试**：只读配置的设置页没有可编辑的命令行字段。

### 7.3g 管理员权限配置（后续）

`elevate: true` 的配置在一个以管理员身份运行的新 Muxora 进程中打开（设计 §4.1）。需要先设计两个进程之间的布局与设置共享方式，再拆分步骤。

---

## 7.4 会话目录与 SSH config

**要求来源**：[V0 设计 §5](../design/v0-design.md#5-会话管理与-ssh-config) 与 §15，以及 [SSH config 修改与同步设计](../design/ssh-config-sync-design.md)。核心是：**SSH config 不是导入，而是动态读取的来源；默认只读**。两个可选开关 `ssh.config.allowEditing`、`ssh.config.syncAppSessions` 打开后才写文件。以下默认规则在两个开关都关闭时成立：Muxora 不修改 `.ssh/config` 及其 `Include` 文件，不提供任何修改入口，也不用自己的设置覆盖其中的地址、用户、端口、密钥、代理或认证参数；只能按“配置源 ID + 原始别名”在 Muxora 自己的目录中附加界面设置。

### 7.4d 别名附加设置

`src/sessions/host_settings.hpp` 读取附加设置里的 `settings`，别名消失时删掉它的记录。还要加显示名、分组、收藏、排序、标签颜色、快捷键方案、文件浏览器偏好；不包含任何连接参数。

### 7.4f 会话树与快速连接

会话列表已有应用会话（文件夹、编辑、最近删除）和 SSH config 主机。还缺：

- 标签颜色、收藏、排序、拖动移动，以及“本地”分组（7.3）。
- 在界面里改会话自己的 `settings`，和本地配置、SSH config 主机的共用一种编辑方式。
- SSH config 主机的详情：只读显示来源文件、别名和有效的连接信息，只在打开详情时求值。
- 编辑主机时标出当前值来自哪个文件的哪个块；受保护文件里的主机在列表里就显示为只读。现在要点了保存才知道。
- 编辑时外部改了同一个参数的，现在只说明有冲突，要显示外部的新值；值可能被 `Match` 块改变时，在预览里标出是哪个块。
- 主机的参数分在几个同名块里时，可以写多个值的（`IdentityFile`、转发等）只显示第一个块里的，后面块里的也要列出来。
- 在详情里手动执行一次 `ssh -G <别名>`，看 ssh 实际用的配置；“在编辑器中打开”定位到定义这台主机的文件和那一行。
- 通配块在另一个文件里、又排在前面时，现在只说明原因，不能移动。做新界面时决定要不要支持。

---

## 7.5 SSH 连接层（libssh）

`src/ssh/` 已经能登录（密钥代理、密钥、验证码、密码）、经过跳板、打开 Shell：每个连接在自己的线程里握手和登录，之后由少量共用线程收发；多个终端共用一条连接，同一个跳板也只连一次；断线后自动重连。还差：

- **7.5e 配置兼容**：还没照做的选项有 `PKCS11Provider` 和安全密钥（`sk-`），见 [7.8](#78-openssh-后端与-x11)。

**验证**：测试里的服务器用 libssh 自己起（`src/ssh/tests/ssh_test_server`）。发布前再对着真实的 OpenSSH 服务器试一遍各种认证、跳板和断线。

---

## 7.7 SFTP 与文件面板

按 [文件浏览与传输设计](../design/file-transfer-design.md) 做，代码在 `src/files/`，用到 libssh 的部分在 `src/ssh/`。

- **7.7e 三种呈现的样子**：页面、命令和传输列表都能用了（`src/app/files_page.hpp`、`src/app/transfers_page.hpp`），样子等新界面。

**验证**：在资源管理器和别的程序里拖放、粘贴服务器上的文件；真实的路由器一类没有 SFTP 的设备。

---

## 7.8 OpenSSH 后端与 X11

**产出**：`src/ssh/openssh_backend`。

**要点**：按 V0 设计第 6.3 节。需要它才能支持的只有几种登录方式：智能卡（`PKCS11Provider`）、安全密钥（`sk-` 密钥、`SecurityKeyProvider`）、公司里的 Kerberos 单点登录（`GSSAPIAuthentication`）和按主机登录（`HostbasedAuthentication`）。其余还没照做的选项不影响能不能连上，或者由 Muxora 自己的做法代替（例如 `ControlMaster` 对应共用连接）。先决定这几种要不要支持，建议的做法在 [等用户](../plan.md#等用户)。会话的编辑界面里可以勾选 X11 转发和是否受信任。

**验证**：X11 转发还没试过的：xterm、GTK 和 Qt 程序，剪贴板，键盘布局，多显示器和 DPI 变化。

---

## 7.9 后续完善

### 背景透出桌面

终端背景可以选不透明、透明或磨砂，并能调浓淡。不做 Liquid Glass：终端用不上高光和折射，苹果也只把它用在内容上面的控件上。选了透明或磨砂时文字自动改用灰度平滑，并在设置说明里写明：ClearType 让一个像素的红、绿、蓝各按不同比例和背景混合，而窗口交给系统合成时每个像素只有一个透明度。

磨砂的样子对标 iTerm2、macOS 自带的终端，以及 iOS 以前和最新版本的磨砂，不照 Windows 的亚克力。

- **macOS**：和 iTerm2 一样让系统模糊窗口后面的画面，模糊程度能调（它默认只模糊一点点，用的是未公开接口 `CGSSetWindowBackgroundBlurRadius`）。
- **Windows 透明**：窗口带透明度，由系统合成，不用取桌面画面，Windows Terminal 也是这样。Qt 建带透明度的窗口时已经走这条路（DirectComposition）。
- **Windows 磨砂**：由系统给出模糊好的背景（`CreateHostBackdropBrush`），自己调颜色、明暗和饱和度去贴近上面的样子，不用 DWM 配好的亚克力。系统给的已经比较糊，没法更清楚。要做 iTerm2 默认那种轻微的模糊，得自己[取窗口后面的画面](phase-8-ui-quality.md#取窗口后面的画面)；终端窗口又大又一直开着，实测开销小才用。

---

## 7.10 启动时恢复会话

设计见 [启动时恢复会话设计](../design/session-restore-design.md)。要点：恢复的是布局、连接目标、终端历史和工作目录；连接**重新建立**，看不见的标签也一样。

设置、排队和按次序启动已经有了（`src/app/session_restore.cpp`）；连接状态显示在标签上是 [8.18](phase-8-ui-quality.md#818-窗格活动的显示)。

### 7.10c 全部跳过

登录的输入框加一个“全部跳过”按钮（[设计 §4.1](../design/session-restore-design.md#41-需要输入密码或验证码的会话)），用 [8.6](phase-8-ui-quality.md#86-统一对话框) 的多个按钮。做好之前，取消一个，同一台服务器的其他终端会接着问。

**测试**：两个终端等着输入时按它，两个都停下，其他会话不受影响。

---

## 7.11 终端命令补全

设计见 [终端命令补全设计](../design/command-autocomplete-design.md)（参考 Termius 的 Autocomplete）。可选功能，默认关闭；关闭时不加载任何相关代码和数据。

**前置**：7.5；路径来源复用 7.7 的 SFTP 通道（没有时用 `exec` 通道）；只有弹窗要等 8.4（快速输入的列表样式），命令行识别、历史和远端来源可以先做。

命令行识别、命令历史记录、bash／zsh／fish 历史解析与常用命令的参数规格与多来源合并（`src/completion/command_history.hpp`、`src/completion/shell_history.hpp`、`src/completion/command_completion.hpp`）以及远端辅助 `exec` 通道和路径读取（`src/ssh/remote_completion.hpp`）已经就绪。剩余工作：

1. **弹窗、按键与设置接入**：弹窗控件、只发送按键的接受方式、`Enter` 不替换、行内提示；快捷键上下文 `terminalAutocompleteVisible`；把 `src/completion/command_completion.hpp` 和 `src/ssh/remote_completion.hpp` 接入应用设置与“打开补全”“清除补全历史”“清除当前主机的补全历史”命令。执行过的命令由 `TerminalSession::commandFinished` 给出，其中没有命令文字的和广播输入的（`FinishedCommand::broadcast`）不记。
2. **动态参数**：经本地进程或辅助 `exec` 通道执行 `src/completion/command_specs.hpp` 给出的只读命令（`Completion::commands`），把输出的每一行并进 `CommandCompletion` 的候选；规格说只要文件或文件夹时，不再列其他路径。
3. **Shell 集成注入**：bash、zsh、fish 的内联注入，不写远端文件；失败退回普通 shell。
4. **片段、密码提示与 Lua 来源**。

**验证**：设计文档 §5；真实主机为本机 Windows OpenSSH、WSL、Ubuntu 虚拟机，测试中对 `~/.ssh/config` 和服务器的任何临时改动在结束后还原。

---

## 7.14 Muxora SSH 代理的界面

**要求来源**：[SSH 私钥存放设计](../design/ssh-key-storage-design.md) §5.1、§6。代理本身在 `src/agent/`，由 `src/app/agent_control.hpp` 启动和停止。

- 设置页显示代理是否在运行，并提供“启动”按钮。设置页现在只能放由声明生成的设置项。
- 会话设置里提示“其他程序不能用这个会话的密钥”时，直接给出“开启代理”和“导出到 `~/.ssh`”两个操作；做好之前只有文字提示。
