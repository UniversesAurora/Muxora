# 阶段 7：终端与会话接入

**目的**：在窗口系统上接入真实业务：终端核心与显示、本地终端、SSH 会话、SFTP 文件面板、X11，以及命令行启动请求。技术选型以 [V0 设计](../design/v0-design.md) 第 2、6、7、9–11 节为准；对标清单见 [业务功能对标](feature-parity.md)。

本阶段除 7.3（本地终端）和 7.4（会话目录与 SSH config）已经展开到子步骤外，其余步骤比前几个阶段粗一级：每一步都会产出新的模块或子系统，开始前要先把该步骤展开成与阶段 1 同样粒度的子步骤，写在本文件里。下面给出每一步的边界、接口草案、验证方式和完成标准，作为展开的依据。

**阶段约束**：

- 遵守 [代码规范](../code.md)：协议与解析不占 GUI 线程；所有队列、缓存、历史有上限；异步结果携带实例 ID 和代次；跨窗口移动只转移归属，不重建连接。
- 每个第三方库通过一个适配层接入，第三方类型不出现在适配层之外的头文件中。
- 未完成真实协议验证的功能，不对用户说成“支持”。
- 前置：阶段 1.5–1.7（内容不再因无关操作改挂、可见性通知）。阶段 2 和 4 不是硬性前置，但终端配色和终端设置项依赖它们。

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

**要求来源**：[V0 设计 §5](../design/v0-design.md#5-会话管理与-ssh-config) 与 §15，以及 [SSH config 修改与同步设计](../design/ssh-config-sync-design.md)。核心是：**SSH config 不是导入，而是动态读取的来源；默认只读**。7.4d–7.4f 完成默认的只读行为；7.4j–7.4m 实现两个可选开关 `ssh.config.allowEditing`、`ssh.config.syncAppSessions`。以下默认规则在两个开关都关闭时成立：Muxora 不修改 `.ssh/config` 及其 `Include` 文件，不提供任何修改入口，也不用自己的设置覆盖其中的地址、用户、端口、密钥、代理或认证参数；只能按“配置源 ID + 原始别名”在 Muxora 自己的目录中附加界面设置。

### 7.4d 别名附加设置

`src/sessions/host_settings.hpp` 读取附加设置里的 `settings`，别名消失时删掉它的记录。还要加显示名、分组、收藏、排序、标签颜色、快捷键方案、文件浏览器偏好；不包含任何连接参数。

### 7.4f 会话树与快速连接

会话列表已有应用会话（文件夹、编辑、最近删除）和 SSH config 主机。还缺：

- 标签颜色、收藏、排序、拖动移动，以及“本地”分组（7.3）。
- 在界面里改会话自己的 `settings`，和本地配置、SSH config 主机的共用一种编辑方式。
- SSH config 主机的详情：只读显示来源文件、别名和有效的连接信息，只在打开详情时求值。

### 7.4j 接入 SSH config 的修改与写入

`src/sessions/ssh_config/ssh_config_writer.hpp` 和旁边的文件已经能无损读取、算出修改计划并安全写回，界面和命令还没有接上：

- [修改预览与确认](../design/ssh-config-sync-design.md#5-安全写入) 和命令 `ssh.config.undoLastWrite`，备份份数读 `ssh.config.backupCount`。
- 写入期间暂停文件监听，写完按新内容刷新一次，并验证不会被当成外部修改。
- 通配块在另一个文件里、又排在前面时，现在只能提示，不能移动。做界面时决定要不要支持。

### 7.4k 允许修改的界面（`allowEditing`）

**产出**：SSH config 会话的设置页、`src/sessions/ui/ssh_config_diff_view.{hpp,cpp}`（差异视图，基于阶段 8.6 的对话框）。

**实现**：

1. 开关关闭时保持只读的详情（7.4f）。打开后，SSH config 会话的设置页显示设计 §3.4 中的参数编辑控件，旁边标注当前值来自哪个文件的哪个块（`ssh::analyze` 的结果）。
2. 保存时生成计划；有提示项时按提示让用户选择（多步快速输入或对话框）；`ssh.config.confirmWrites` 打开时显示差异视图，确认后写入。
3. 会话树右键：新建主机（选择目标文件）、重命名、删除；SSH config 会话也有“复制为应用会话”。
4. 受保护文件中的主机显示为只读，说明原因。
5. 设置通过阶段 4 的注册表声明：`ssh.config.allowEditing`、`ssh.config.confirmWrites`、`ssh.config.protectedFiles`、`ssh.config.backupCount`。

**测试**：开关关闭时不出现编辑控件、所有写入入口被禁用；打开后编辑端口、增加跳板、重命名、删除各一次并检查文件；取消预览时不写入；受保护文件只读。

### 7.4m 同步的其余部分

- 设置 `ssh.config.managedFile`：修改时把管理文件移到新位置（新位置写入、更新 `Include`、旧文件删除前备份），先确认。
- `ssh.config.protectedFiles` 保护 `~/.ssh/config` 时，不加 `Include`，提示用户自己加。
- 两边冲突还没选完时退出程序：现在冲突对话框挡住所有窗口，系统关机时直接退出，下次启动再问。
- Lua：`muxora.ssh.config.hosts()`、`.get(alias)`、`.set(alias, options)`、`.add(alias, options, file)`、`.remove(alias)`；受两个开关约束，修改经过同样的计划、确认（`confirmWrites` 打开时在界面中确认）和写入器。

---

## 7.5 SSH 连接层（libssh）

`src/ssh/` 已经能登录（密钥代理、密钥、验证码、密码）、经过跳板、打开 Shell：每个连接在自己的线程里握手和登录，之后由少量共用线程收发；多个终端共用一条连接，同一个跳板也只连一次；断线后自动重连。还差：

- **7.5e 配置兼容**：还没照做的选项有 `PKCS11Provider` 和安全密钥（`sk-`）；需要时按 [V0 设计 §5.5](../design/v0-design.md#55-配置兼容策略) 改用 OpenSSH。`CertificateFile` 要对着真实服务器试一次。

**验证**：测试里的服务器用 libssh 自己起（`src/ssh/tests/ssh_test_server`）。发布前再对着真实的 OpenSSH 服务器试一遍各种认证、跳板和断线。

---

## 7.7 SFTP 与文件面板

按 [文件浏览与传输设计](../design/file-transfer-design.md) 做，代码在 `src/files/`，用到 libssh 的部分在 `src/ssh/`。

- **7.7e 三种呈现的样子**：页面、命令和传输列表都能用了（`src/app/files_page.hpp`、`src/app/transfers_page.hpp`），样子等新界面。

**验证**：在资源管理器和别的程序里拖放、粘贴服务器上的文件；真实的路由器一类没有 SFTP 的设备。

---

## 7.8 OpenSSH 后端与 X11

**产出**：`src/ssh/openssh_backend`。

**要点**：按 V0 设计第 6.3 节。需要它才能支持的只有几种登录方式：智能卡（`PKCS11Provider`）、安全密钥（`sk-` 密钥、`SecurityKeyProvider`）、公司里的 Kerberos 单点登录（`GSSAPIAuthentication`）和按主机登录（`HostbasedAuthentication`）。其余还没照做的选项不影响能不能连上，或者由 Muxora 自己的做法代替（例如 `ControlMaster` 对应共用连接）。先决定这几种要不要支持。会话的编辑界面里可以勾选 X11 转发和是否受信任。

**验证**：X11 转发还没试过的：xterm、GTK 和 Qt 程序，剪贴板，键盘布局，多显示器和 DPI 变化。

---

## 7.9 后续完善

ZMODEM（`rz`／`sz`）、Kitty 图形协议显示、下拉终端（全局热键）、背景透明与亚克力（这时 ClearType 无法正确合成，自动改用灰度，并在设置说明里写明）、ConPTY 之外的串口与 Telnet。每项展开为子步骤后再实现。

---

## 7.10 启动时恢复会话

设计见 [启动时恢复会话设计](../design/session-restore-design.md)。要点：恢复的是布局、连接目标、终端历史和工作目录；连接**重新建立**；会话对象在启动时为全部标签创建，界面控件按需创建（[1.8](phase-1-layout-performance.md#18-启动时恢复会话对象界面按需创建)）。

**前置**：1.8、7.3、7.4、7.5；阶段 4（设置注册表）、8.6（统一对话框）。

### 7.10a 窗口模块：标签状态标记

**产出**：`WindowManager` 新增通用 API（不含业务含义）：

```cpp
enum class TabIndicator { None, Activity, Bell, Busy, NeedsAttention, Warning, Error, Exited };
bool setTabIndicator(TabId tab, TabIndicator indicator, QString tooltip = {});
```

在中央标签、固定标签、收纳条标签和标签列表中以小标记显示（颜色来自主题颜色 ID `muxora.tabIndicator.*`，阶段 2）。宿主映射：等待连接、正在连接 → `Busy`；需要登录 → `NeedsAttention`；主机密钥变化 → `Warning`；失败 → `Error`；进程退出 → `Exited`；后台有新输出 → `Activity`。标签切到前台时 `Activity` 和 `Bell` 自动清除。

**测试**：每种标记在四种标签呈现中显示与清除；标签移动到其他窗口后标记保留；外部宿主夹具调用一次。

### 7.10c 全部跳过

登录的输入框加一个“全部跳过”按钮（[设计 §4.1](../design/session-restore-design.md#41-需要输入密码或验证码的会话)），给 `DialogRequest` 加第三个按钮。做好之前，取消一个，同一台服务器的其他终端会接着问。

**测试**：两个终端等着输入时按它，两个都停下，其他会话不受影响。

---

## 7.11 终端命令补全

设计见 [终端命令补全设计](../design/command-autocomplete-design.md)（参考 Termius 的 Autocomplete）。可选功能，默认关闭；关闭时不加载任何相关代码和数据。

**前置**：7.5；路径来源复用 7.7 的 SFTP 通道（没有时用 `exec` 通道）；阶段 3（快捷键上下文）、阶段 4（设置注册表）、8.4（快速输入的列表样式）。

开始前按本阶段开头的约定展开为子步骤文档，建议的切分：

1. **命令行识别**：从终端核心取得 `133;B`／`133;C` 之间的命令行文本与起点；备用屏幕、命令运行中、复制模式下的排除；没有集成时的手动模式。
2. **历史存储与索引**：按主机的历史文件、上限与淘汰、前缀索引、排序打分；“清除补全历史”命令。
3. **弹窗与按键**：弹窗控件、只发送按键的接受方式、`Enter` 不替换、行内提示；快捷键上下文 `terminalAutocompleteVisible`。
4. **远端来源**：辅助 `exec` 通道（每连接最多一个、空闲关闭、被拒绝后降级）、远端历史、路径。
5. **命令规格**：Fig autocomplete 规格的转换工具、按命令名按需加载、动态参数。
6. **Shell 集成注入**：bash、zsh、fish 的内联注入，不写远端文件；失败退回普通 shell。
7. **片段、密码提示与 Lua 来源**。

**验证**：设计文档 §5；真实主机为本机 Windows OpenSSH、WSL、Ubuntu 虚拟机，测试中对 `~/.ssh/config` 和服务器的任何临时改动在结束后还原。

---

## 7.14 Muxora SSH 代理的界面

**要求来源**：[SSH 私钥存放设计](../design/ssh-key-storage-design.md) §5.1、§6。代理本身在 `src/agent/`，由 `src/app/agent_control.hpp` 启动和停止。

- 设置页显示代理是否在运行，并提供“启动”按钮。设置页现在只能放由声明生成的设置项。
- 会话设置里提示“其他程序不能用这个会话的密钥”时，直接给出“开启代理”和“导出到 `~/.ssh`”两个操作；做好之前只有文字提示。
