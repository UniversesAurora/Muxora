# 数据存放

程序要保存的每一种数据放在哪个文件、为什么。文件怎么加载、校验和写入见 [设置与命令](settings-and-commands-design.md#4-作用域加载与写入)。

## 有哪些文件

**全局设置集中在一个文件，自建会话一会话一文件，快捷键和机器运行状态另存。** 不把所有内容堆进一个大 JSON，也不把每个设置项拆成一个文件。

```text
<UserConfigRoot>/User/
├── settings.json                  # 全局用户设置，JSONC
├── keybindings.json               # 用户快捷键覆盖，JSONC
├── snippets.json                  # 命令片段，JSONC
├── init.lua                       # Lua 启动脚本
├── lua-storage/<相对路径>.json    # 每个 Lua 脚本的持久化键值存储，严格 JSON
├── types/muxora.d.lua             # 供外部编辑器补全的 LuaLS 类型声明
├── sessions/
│   ├── catalog.json               # 会话文件夹和顺序
│   ├── items/<session-id>.json    # 每个自建会话，JSONC
│   └── deleted/<时间>_<session-id>.json
├── ssh-alias-overrides.json       # SSH config 主机的附加设置，JSONC
├── terminals/<名字>.json          # 每个自建的终端配置，JSONC
├── terminal-profile-overrides.json # 检测到的终端配置的附加设置，JSONC
├── tunnels/<id>.json              # 每条隧道，JSONC
├── keys/                          # 保管库里的私钥
└── key-uses.json                  # 私钥最近的使用

<LocalStateRoot>/
├── window-layout.json             # 窗口及工作区恢复，带版本的严格 JSON
├── runtime.json                   # 少量最近操作及界面状态，严格 JSON
├── transfers.json                 # 有界任务记录，严格 JSON
├── remote-systems.json            # 每个服务器运行什么系统
├── sessions-history/<窗格>.vt     # 终端上次的内容
├── command-history/host-<主机>.json # 按主机的终端命令补全历史，严格 JSON
├── edits/                         # 正在编辑或只读查看的服务器文件
└── ssh-config-backups/            # 改 SSH config 之前的内容
```

两个根目录由 Qt 按系统的规定给出：用户配置在 `AppConfigLocation`，机器状态在 `StateLocation` 下的 `window-preview/`，在 Windows 上都在当前用户的 `%LOCALAPPDATA%\Muxora\` 下面。不硬编码用户名或盘符，macOS 和 Linux 用各自的标准位置，公共服务只接收解析后的根目录。程序旁边有用户自己建的 `data/` 目录时，两者都改存到那里；`--state-dir` 指定的目录优先。[QStandardPaths](https://doc.qt.io/qt-6/qstandardpaths.html)

默认值由应用内配置定义提供，不复制一整套默认值到用户文件。缓存、日志和临时文件不混入用户设置。

## 新增的数据放哪里

按下面的顺序判断，第一条符合的就是答案，并在同一提交里把它加进 [现有数据](#现有数据) 的表：

1. **只在本次运行有用**，例如输入法状态、悬停、未完成的拖动：不保存。
2. **密码、口令、令牌等机密**：不写进这些文件，交给系统凭据存储或外部来源（例如 SSH agent）。私钥按 [SSH 私钥存放设计](ssh-key-storage-design.md) 放 `~/.ssh` 或 Muxora 保管库。
3. **用户在设置里明确选的值**，用户可能手改、备份或带到另一台电脑：`settings.json`，用 `<区域>.<名称>` 形式的设置 ID，在设置定义里声明；阶段 4 之前按现有方式加进设置页，并记进阶段 4 的 ID 表。按键规则这类成列表的用户数据有专门的文件（`keybindings.json`）。
4. **用户创建、数量不定、各有生命周期的对象**，例如自建会话：一个对象一个文件，放在用户配置目录下对应的子目录。
5. **程序跟着用户的操作记下的工作区状态**：窗口、标签、分割、尺寸、位置，以及靠拖动和右键菜单形成的排布和显隐：`window-layout.json`。用户不需要手改；部分无效时只丢无效的部分（见 [加载与写入](settings-and-commands-design.md#4-作用域加载与写入)）。
6. **丢了也不影响使用的记录**，例如最近使用、历史、某条提示是否看过：`runtime.json`，有数量上限；传输任务记录放 `transfers.json`。
7. **能重新生成的内容**，例如缓存、索引、日志：缓存或日志目录，不进上面任何文件。

拿不准是第 3 条还是第 5 条时，看这个值是用户在设置里选的，还是程序跟着操作记下的：新标签插在哪里是在设置里选的，算偏好；新窗口各栏是否显示跟着用户最后一次的操作走，算状态。仍然拿不准就问用户，用户不在时写进 [计划](../plan.md#等用户) 的“等用户”。

## 现有数据

| 数据 | 文件 | 理由 |
| --- | --- | --- |
| 界面语言 `workbench.language` | `settings.json` | 用户偏好 |
| 界面字体、字号与缩放（见 [界面字体与缩放](settings-and-commands-design.md#33-界面字体与缩放)） | `settings.json` | 应用级偏好，完整窗口与浮窗共用，不随布局保存 |
| 窗口行为 `window.*`：拖出方式、空窗口、拖动时唤起、新标签位置、单标签时隐藏标签栏、锁定时隐藏选项、窗口按钮样式、禅模式全屏范围、输入法记忆范围 | `settings.json` | 用户偏好，对所有窗口生效 |
| 各范围当前输入法和输入模式 | 不保存 | 只在本次运行中有效，见 [输入法状态](window-interaction-design.md#输入法状态) |
| 标签外观 `tabs.*`：位置、多行、图标、编号、标题裁切、置顶标签、配色列表 | `settings.json` | 同上；配色列表是用户定义的数据，跟着用户走 |
| 快捷键 | `keybindings.json` | 用户偏好，规则列表单独成文件 |
| [命令片段](local-terminal-design.md#19-命令片段和录制) | `User/snippets.json` | 用户定义的常用命令列表，单独成 JSONC 文件，方便手改和备份 |
| Lua 类型声明 | `User/types/muxora.d.lua` | 有 `init.lua` 时由程序按接口目录生成并随版本更新，外部编辑器打开 `User/` 就有补全 |
| Lua 脚本持久化键值存储 | `User/lua-storage/<相对路径>.json` | 按脚本相对 `User` 的路径分开保存 JSON 对象（单脚本上限 10 MiB），重载或卸载脚本后仍保留 |
| 自建 SSH 会话、文件夹、顺序、收藏、标签颜色和最近删除 | [`sessions/`](#应用自建会话) | 单个文件损坏时，其余会话仍可使用 |
| 本地终端配置，以及检测到的配置和 SSH config 主机的附加设置、自选图标、标签颜色与收藏 | `User/terminals/<名字>.json`、`User/terminal-profile-overrides.json`、`User/ssh-alias-overrides.json` | 用户自建的写在自身文件，外部来源不写回原文件；附加 `settings`、`icon`、`color` 与 `favorite` 存在对应覆盖文件 |
| [隧道](v0-design.md#67-隧道) | `tunnels/`，每条一个 JSONC 文件；代理的密码在系统凭据库 | 同上 |
| [锁定应用](local-terminal-design.md#21-锁定应用) 的密码 | 系统凭据库，只存 Argon2id 哈希 | 机密；用 Windows Hello 解锁时没有 |
| SSH 私钥 | `~/.ssh` 或 `User/keys/`（系统账户加密），由 `ssh.keys.storage` 决定 | 机密，按 [SSH 私钥存放设计](ssh-key-storage-design.md) |
| 每把私钥最近一次被外部程序使用的时间和程序 | `User/key-uses.json`，只由代理写 | 丢了不影响使用；代理和主程序不写同一个文件 |
| 文件页上次用的视图、各列的显隐／顺序／宽度／排序、最近用过的选择掩码 | `runtime.json` 的 `files` | 丢了不影响使用；每个文件页自己的视图、排序、两栏分割比例、目录树的开关和宽度随窗格保存 |
| 查找文件、目录比较、私钥、隧道页的表格列顺序／宽度／显隐与排序 | `runtime.json` 的 `tables` | 丢了不影响使用，同类页面共用一份并按页面分别保存 |
| 快捷键页的表格列顺序／宽度／显隐与排序 | `window-layout.json` 的 `shortcutsTable` | 属于窗口系统自带页面状态，关闭再打开和重启后保留；损坏时仅丢弃表格状态，不影响布局恢复 |
| 最近用过的服务器和会话列表排序方式 | `runtime.json` | 丢了不影响使用；设置里写的是菜单里列几个，会话排序存在 `sessions.sortOrder`（`manual`／`name`／`recent`） |
| 每个服务器[运行什么系统](v0-design.md#69-识别服务器系统) | `remote-systems.json` | 丢了下次连接会再认；删除会话或主机时一并删除 |
| 执行过的终端命令（补全历史） | `command-history/`，每台主机一个文件 | 丢了不影响使用；按主机分文件，用时才读 |
| 没传完的文件：会话、路径、进度、掩码、单次限速、传后删源与待清源目录 | `transfers.json` | 丢了只是要重新传 |
| 正在编辑或只读查看的服务器文件 | 机器状态目录下的 `edits/`，每个文件一个目录 | 传回或只读副本退出时删掉；未传上去的编辑留给用户，残留的只读副本启动时清理 |
| 窗口、标签组、分割、标签、置顶和侧栏收纳、单个标签选的颜色 | `window-layout.json` | 工作区状态；标签运行中由内容报出的图标不保存，恢复后由内容重新给出 |
| 每种窗口新开时各栏的默认显隐，以及每个窗口自己的显隐 | `window-layout.json` | 随窗口形态变化，属于布局，见 [设置与命令](settings-and-commands-design.md) |
| 工具条排布：有哪些工具条、在哪一行、宽度、锁定、隐藏的菜单项和状态项 | `window-layout.json` | 由拖动和右键菜单产生，结构复杂且和窗口形态绑定；和 VS Code 的视图位置一样存为状态 |

## 应用自建会话

`sessions/items/<会话 ID>.json` 中每份文件是一个 JSONC 对象，文件名去掉 `.json` 就是会话 ID。新建时生成不带花括号的 UUID，改名和恢复都沿用原 ID。

```jsonc
{
  "name": "构建服务器",
  "host": "build.example.com",
  "user": "dev",
  "port": 2222,
  "jumps": ["dev@bastion.example.com"],
  "options": {"IdentityFile": ["~/.ssh/build"], "ForwardAgent": ["yes"]},
  "settings": {"terminal.fontSize": 16},
  "icon": "os/ubuntu",
  "color": "blue",
  "favorite": true
}
```

`name` 和 `host` 必填。用 `user`、`port` 单独指定用户和端口，两者可省略，空用户和端口 0 表示采用 SSH 配置或默认值。省略 `jumps` 会沿用 SSH 配置，显式填写 `[]` 会直接连接。`proxy` 是连第一台服务器用的代理，写成 `socks5://用户@地址:端口`，也可以是 `socks4` 或 `http`；有用户时连接前问密码。省略时按 SSH 配置里的 `ProxyCommand`。`options` 是其他 OpenSSH 选项，每个关键字对应一组值，写法和配置文件里一样，优先于 SSH 配置；能写哪些见 [可编辑的参数](ssh-config-sync-design.md#34-可编辑的参数)。`settings` 是这个会话的终端[单独的设置](local-terminal-design.md#单独的设置)。`icon` 是用户为这个会话选择的图标（内置符号名、`os/<系统 ID>` 或本机图片路径），省略时按协议或已识别的服务器系统自动显示。`color` 是标签颜色 ID（取自标签配色表 `tabs.colors`），省略时沿用所属文件夹的颜色或主题默认色；`favorite` 为 `true` 时在会话列表中优先排在前面。会话文件没有保存密码或口令的字段，主机、跳板和代理地址也不能带密码。保存时局部修改已知字段，保留其余字段和注释。

不用 SSH 的会话写明 `kind`，没有上面那些只给 SSH 用的字段，也不参与 [SSH 配置同步](ssh-config-sync-design.md#4-同步应用会话syncappsessions)：

```jsonc
{"name": "交换机", "kind": "telnet", "host": "switch.example.com", "port": 23}
```

```jsonc
{"name": "串口服务器", "kind": "raw", "host": "device.example.com", "port": 4001}
```

```jsonc
{"name": "开发板", "kind": "serial", "port": "COM3", "baudRate": 115200, "dataBits": 8, "parity": "none", "stopBits": "1", "flowControl": "none"}
```

Telnet 省略 `port` 时为 23；`raw` 没有默认端口，`port` 必填；串口除 `port` 外都可以省略，默认就是上面这些。

`sessions/catalog.json` 的根是数组。每项是一个会话 ID，或一个用 `name`、`items`（以及可选的 `color`）表示的文件夹。下例把一个会话放进文件夹，另一个留在根目录。

```json
[
  {"name": "开发", "items": ["2d14994c-3e11-444e-97e2-c8c761fe53a6"]},
  "c70dc88e-6cef-46d1-bf49-f8ba9ad330cb"
]
```

找不到文件的 ID 跳过，重复的只算第一次，没列出的会话按 ID 排在根目录末尾。文件在外部增删或修改后自动刷新。损坏的文件单独报告，不影响其他会话：会话文件损坏时，运行中保留它上次有效的内容；目录文件损坏时，所有会话都在根目录，用户修好之前程序不改写它。编辑期间文件被别人改过时不覆盖，告诉用户。

删除会话时把原文件移到 `sessions/deleted/<UTC Unix 毫秒时间戳>_<会话 ID>.json`，恢复时移回，30 天后在启动时清掉。在外部直接删掉 `items/` 里的文件，不进“最近删除”。
