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

设计见 [本地终端设计](../design/local-terminal-design.md)。支持 Windows PowerShell、PowerShell 7、cmd、各 WSL 发行版、Git Bash、VS 开发者命令行、MSYS2、Cygwin。WSL 通过 `wsl.exe` 在 ConPTY 中运行，**不经过 SSH**。

**为什么先做本地终端**：不依赖网络和服务器，就能在真实应用中验证终端显示、输入、选区、复制粘贴、标题、链接、搜索，以及窗口系统的按键优先级、可见性通知、跨窗口移动不重建会话。SSH 终端复用这里的终端内容控件，只替换传输层。

### 7.3e 界面入口

**实现**：

1. “+”旁的下拉加上“设置…”。
2. 每个配置的详情／设置页：自建配置可编辑全部字段；其他来源只读显示命令行与来源，只能编辑附加的界面设置。现在的设置页只能改 `settings`，还要能改自建配置的字段；附加设置里还要加分组；拖动排序写 `terminal.profileOrder`；合并掉的相同配置在详情里列出它们的来源。

**测试**：只读配置的设置页没有可编辑的命令行字段。

### 7.3g 管理员权限配置（后续）

`elevate: true` 的配置在一个以管理员身份运行的新 Muxora 进程中打开（设计 §4.1）。需要先设计两个进程之间的布局与设置共享方式，再拆分步骤。

---

## 7.4 会话目录与 SSH config

**要求来源**：[V0 设计 §5](../design/v0-design.md#5-会话管理与-ssh-config) 与 §15，以及 [SSH config 修改与同步设计](../design/ssh-config-sync-design.md)。核心是：**SSH config 不是导入，而是动态读取的来源；默认只读**。两个可选开关 `ssh.config.allowEditing`、`ssh.config.syncAppSessions` 打开后才写文件。以下默认规则在两个开关都关闭时成立：Muxora 不修改 `.ssh/config` 及其 `Include` 文件，不提供任何修改入口，也不用自己的设置覆盖其中的地址、用户、端口、密钥、代理或认证参数；只能按“配置源 ID + 原始别名”在 Muxora 自己的目录中附加界面设置。

### 7.4d 别名附加设置

`src/sessions/host_settings.hpp` 读取附加设置里的 `settings`，别名消失时删掉它的记录。还要加显示名、分组、快捷键方案、文件浏览器偏好；不包含任何连接参数。

### 7.4f 会话树与快速连接

会话列表（`src/app/sessions_page.hpp`）、主机详情和各自的设置页都能用了。还缺：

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

### 背景磨砂

终端背景[透出桌面](../design/local-terminal-design.md#颜色和光标)时，可以再选磨砂。不做 Liquid Glass：终端用不上高光和折射，苹果也只把它用在内容上面的控件上。

样子对标 iTerm2、macOS 自带的终端，以及 iOS 以前和最新版本的磨砂，不照 Windows 的亚克力。

- **macOS**：和 iTerm2 一样让系统模糊窗口后面的画面，模糊程度能调（它默认只模糊一点点，用的是未公开接口 `CGSSetWindowBackgroundBlurRadius`）。
- **Windows**：由系统给出模糊好的背景（`CreateHostBackdropBrush`），自己调颜色、明暗和饱和度去贴近上面的样子，不用 DWM 配好的亚克力。系统给的已经比较糊，没法更清楚。要做 iTerm2 默认那种轻微的模糊，得自己[取窗口后面的画面](phase-8-ui-quality.md#取窗口后面的画面)；终端窗口又大又一直开着，实测开销小才用。

---

## 7.10 启动时恢复会话

设计见 [启动时恢复会话设计](../design/session-restore-design.md)。要点：恢复的是布局、连接目标、终端历史和工作目录；连接**重新建立**，看不见的标签也一样。

设置、排队和按次序启动已经有了（`src/app/session_restore.cpp`）；连接状态显示在标签上是 [8.18](phase-8-ui-quality.md#818-窗格活动的显示)。

---

## 7.11 终端命令补全

设计见 [终端命令补全设计](../design/command-autocomplete-design.md)（参考 Termius 的 Autocomplete）。可选功能，默认关闭；关闭时不加载任何相关代码和数据。

弹窗、行内提示、历史、路径、参数规格、只读命令列出的参数、密码提示、Shell 集成注入和 Lua 来源都能用了（`src/completion/`、`src/app/terminal_autocomplete.hpp`、`src/ssh/remote_completion.hpp`）。剩余工作：

1. **片段来源**：等 [7.12](#712-补齐同类终端的功能) 的命令片段做好后接上。
2. 在 tmux 里不自动弹出，只能手动打开；要不要另想办法，试用后再定。
3. 在下面的真实主机上验证。

**验证**：设计文档 §5；真实主机为本机 Windows OpenSSH、WSL、Ubuntu 虚拟机，测试中对 `~/.ssh/config` 和服务器的任何临时改动在结束后还原。

---

## 7.12 补齐同类终端的功能

同类终端有、放到我们这里合理的都要有，能开关、能调的做成设置。做之前逐个看同类怎么做，默认值多数一样的照多数，不一样的优先照 VS Code 和 Windows Terminal。设计写在 [本地终端设计](../design/local-terminal-design.md)，各节见下表。

| 步骤 | 内容 | 设计 |
| --- | --- | --- |
| a | 文字和光标：光标样式、粗细、没有焦点时的样子、闪烁和移动的动画；自动对比度；粗体用亮色；粗细；行高和字距 | [§8](../design/local-terminal-design.md#8-文字怎么显示) |
| b | 粘贴、鼠标、键盘：去掉空白、大段粘贴先问、`Alt+单击` 移动光标、左中右键和滚轮、选词分隔符、AltGr | [§18](../design/local-terminal-design.md#18-鼠标键盘和粘贴的习惯) |
| c | 命令片段、按键录制和回放 | [§19](../design/local-terminal-design.md#19-命令片段和录制) |
| d | 滚动条上的标记、不活动的窗格变暗、改大小时显示行列数 | [§20](../design/local-terminal-design.md#20-滚动条标记和窗格提示) |
| e | 带格式复制、用网页搜索选中的文字 | [§18](../design/local-terminal-design.md#18-鼠标键盘和粘贴的习惯) |
| f | 应用锁 | [§21](../design/local-terminal-design.md#21-锁定应用) |
| g | 定时发送字符、`trzsz` | [§15](../design/local-terminal-design.md#15-在终端里传文件)、[§22](../design/local-terminal-design.md#22-防止空闲断开) |
