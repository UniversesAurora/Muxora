# 业务功能对标

本文是对标清单，哪些已经做了见 [计划](../plan.md)。已定的技术选择以 [V0 设计](../design/v0-design.md) 为准（Ghostty VT 核心、libssh；要不要再加 OpenSSH 后端见 [等用户](../plan.md#等用户)、默认 `TERM=xterm-256color`、VcXsrv 等），这里不重复论证。每项都要等实际实现和验证后，才能在预览说明里写成“已支持”。

## 1. 终端

对标 Windows Terminal、iTerm2、Alacritty、WezTerm、kitty、Ghostty，以及带 SSH 的 Tabby、electerm。

| 能力 | 方案要点 |
| --- | --- |
| TERM | 可以按会话选，见 [V0 设计](../design/v0-design.md#72-term-与通用现代能力) |
| 字体、连字、抗锯齿 | 都能改，见 [本地终端设计](../design/local-terminal-design.md#8-文字怎么显示) |
| PuTTY 风格选择 | 选中即复制（可关）；右键粘贴（可选“右键菜单”或“右键粘贴”）；中键粘贴；多行粘贴确认；括号粘贴模式 |
| 链接 | OSC 8 超链接；正则识别 URL、路径；`Ctrl+单击` 打开；悬停下划线 |
| 标签标题 | 模板，例如 `${profile}`、`${title}`、`${host}`、`${cwd}`；默认显示会话配置名；写不写 `${title}` 决定远端能不能通过 OSC 0/2 修改；模板按会话配置保存 |
| Shell 集成 | OSC 133 提示符标记：在提示符之间跳转、选中整条命令输出、记录退出码和耗时 |
| 完成通知 | 长命令结束（OSC 133 测得超过阈值）、OSC 9 / OSC 777 通知、OSC 9;4 进度（任务栏进度条）；窗口不在前台时发系统通知。设计见 [窗格活动](../design/pane-activity-design.md) |
| 锁定 | 离开时锁住整个程序，连接不断（Xshell、SecureCRT 的锁定，MobaXterm 的主密码），见 [设计](../design/local-terminal-design.md#21-锁定应用) |
| 触发器 | 参照 iTerm2：正则匹配输出后高亮、通知、输入文字、执行命令，见 [设计](../design/local-terminal-design.md#10-触发器和登录脚本) |
| 搜索 | 回滚内搜索，支持正则、大小写；结果高亮；与 Normal／Visual 模式（[设计](../design/terminal-mark-mode-design.md)）共用 |
| 图形 | Kitty、Sixel 和 iTerm2 图片协议，见 [设计](../design/local-terminal-design.md#16-显示图片) |
| 会话日志 | 按会话写日志文件，可选时间戳与纯文本／原始字节，见 [设计](../design/local-terminal-design.md#9-日志和保存文字) |
| 广播输入 | 几个终端同时输入，见 [设计](../design/local-terminal-design.md#11-同时输入) |
| 外观 | [配色方案、背景图、透明背景和光标样式](../design/local-terminal-design.md#颜色和光标)；[背景磨砂](phase-7-terminal-and-sessions.md#背景磨砂)；铃声（视觉、声音、任务栏闪烁） |
| 下拉终端 | 全局热键呼出的下拉窗口，见 [设计](../design/local-terminal-design.md#17-下拉终端) |
| XMODEM、YMODEM、ZMODEM、trzsz | `rz`、`sz`（Xshell、MobaXterm、Tabby 都支持）、`trz`、`tsz`（electerm、trzsz 自己的客户端）和给设备刷固件（Tera Term、electerm），见 [设计](../design/local-terminal-design.md#15-在终端里传文件) |
| 性能 | 以 vtebench 和 alacritty 的 benchmark 为基准；解析不占 GUI 线程，按帧合并绘制 |

### 取舍

同类终端有、放到我们这里也合理的都做，能开关、能调的做成设置；还没做的在 [7.12](phase-7-terminal-and-sessions.md#712-补齐同类终端的功能)。下面这些不做：

| 功能 | 谁有 | 为什么不做 |
| --- | --- | --- |
| 窗口大小对齐到整行整列 | Windows Terminal、Ghostty、kitty | 我们的窗口里同时有几个分栏、面板，对齐了一个就对不齐别的 |
| 自己写着色器 | Windows Terminal、Ghostty、kitty | 依赖显卡接口的写法，换个系统或升级 Qt 就会坏；大家拿它做的光标拖尾直接做成设置 |
| 歧义宽度字符按两格算 | Windows Terminal、iTerm2 | 终端核心不支持，只改显示会和程序算的位置对不上 |

## 2. SSH 会话管理

对标 Xshell、MobaXterm、SecureCRT、Tabby。

| 能力 | 方案要点 |
| --- | --- |
| 会话树 | 文件夹、标签、颜色、搜索；拖动排序；快速连接栏（`user@host:port`） |
| SSH config | **不是导入**：按 [V0 设计 §5](../design/v0-design.md#5-会话管理与-ssh-config) 动态读取 `~/.ssh/config` 及其 `Include`，运行中监听变化，只读使用；Muxora 不修改该文件，也不用自己的设置覆盖其中的连接参数，只按“配置源 + 别名”附加界面设置。另有两个可选开关：允许修改并写回原文件、应用会话与 SSH config 双向同步，见 [修改与同步设计](../design/ssh-config-sync-design.md) |
| 导入（一次性） | PuTTY、Xshell、MobaXterm 的会话导入为应用自建会话，见 [V0 设计 §5](../design/v0-design.md#5-会话管理与-ssh-config) |
| 认证 | 密码（存 Windows 凭据管理器，只保存引用）、私钥、OpenSSH agent 与 Pageant、keyboard-interactive、多因素 |
| 跳板 | `ProxyJump` 多级链；每一级单独显示状态和失败原因 |
| 代理 | SOCKS4/5、HTTP CONNECT、`ProxyCommand` |
| 端口转发 | 本地、远程、动态；会话内转发列表，显示状态和流量；独立的隧道管理；让服务器用这台电脑的网络。见 [端口转发](../design/v0-design.md#66-端口转发)和[隧道](../design/v0-design.md#67-隧道) |
| 保活与重连 | keepalive；断线后按退避策略自动重连，可设最大次数；重连后重新执行登录脚本 |
| 登录脚本 | 固定的问答写在设置里，见 [设计](../design/local-terminal-design.md#10-触发器和登录脚本)；复杂的用 Lua，带超时和取消 |
| 自定义 shell | 登录后执行的命令、远端 shell 路径、环境变量、工作目录 |
| 主机密钥 | `known_hosts` 管理界面；首次连接和密钥变化的明确提示 |
| 会话操作 | 复制会话、在新标签／新窗口打开、批量连接文件夹 |
| 本地终端 | 见 [本地终端设计](../design/local-terminal-design.md)：ConPTY 运行 Windows PowerShell、PowerShell 7、cmd、各 WSL 发行版（不经过 SSH）、Git Bash、VS 开发者命令行；自动检测、自建配置、可选读取 Windows Terminal 配置（只读） |
| Telnet 和串口 | 和 SSH 一样存成会话、快速连接、自动重连，见 [设计](../design/v0-design.md#68-telnet不经协议的-tcp-和串口) |
| 不经协议的 TCP 连接（Raw） | 字节原样收发，导入时也认，见 [设计](../design/v0-design.md#68-telnet不经协议的-tcp-和串口) |

## 3. SFTP

对标 MobaXterm（终端旁随目录跟随的文件面板）、WinSCP、FileZilla（传输队列）、Cyberduck（macOS 上的样子）和 electerm（终端里带文件管理）。

| 能力 | 方案要点 |
| --- | --- |
| 目录跟随 | OSC 7 优先（V0 设计）；本地终端启动 shell 时自动带上报告（[本地终端设计 §5](../design/local-terminal-design.md#5-当前目录与文件面板)），不改用户的文件 |
| 呈现 | 侧栏紧凑列表、独立标签、双栏（本地／远端或远端／远端），共用同一个文件端点模型 |
| 列表 | model/view，按需加载，大目录分批；排序、过滤、掩码；书签 |
| 传输队列 | 并发数、暂停／继续／重试、断点续传、限速、冲突策略（覆盖、跳过、按时间或大小）；内存不随文件大小增长 |
| 同步 | 比较目录（时间、大小，可选校验和）后预览再执行；“保持远端最新”监听本地目录，变化后上传 |
| 远程编辑 | 下载到临时目录，用内置或外部编辑器打开，保存后自动上传；冲突时提示 |
| 属性 | 权限（chmod）、所有者、符号链接、时间戳保留 |
| 资源管理器拖放 | 上传直接拖入；下载拖到资源管理器需要延迟渲染（`CFSTR_FILEDESCRIPTOR`／`CFSTR_FILECONTENTS`），放在平台层实现 |
| sudo | 支持 `sudo` 启动 `sftp-server`（WinSCP、MobaXterm 都提供） |
| 回退 | 服务器不提供 SFTP 时改用命令，见 [设计 §9](../design/file-transfer-design.md) |
| 远端到远端 | V0 设计已有方案（经本机中转，按块背压） |

## 4. X11

对标 MobaXterm 的内置 X server 体验。

转发和启动已有的 VcXsrv 见 [V0 设计](../design/v0-design.md#11-x11-图形应用)，还没做的：

- **组件**：把 VcXsrv 做成可选组件，不用用户自己装；分发前核对其许可证和随包义务。
- **体验细节**：按显示器设置 DPI、键盘布局同步、间接 GLX 的兼容提示。
- **高延迟网络**：X11 协议在高延迟链路上本来就慢，不能靠调参解决。作为可选后端评估 Xpra（GPL，独立进程，许可单独核对），在设置里说明两者的区别。
