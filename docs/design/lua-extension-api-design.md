# Lua 扩展 API 设计

实现步骤见 [阶段 9](../plan/phase-9-lua-extension-api.md)。现有能力见 [Lua 使用说明](../lua-guide.md)，运行时设计见 [Lua 脚本与组件扩展](lua-scripting-design.md)。

## 1. 目标

Lua 是 Muxora 的主要扩展方式。目标是让脚本能做到用户在界面里能做的几乎所有事，并且能补充界面里没有的功能：

- 弹出对话框（模态、非模态）、输入框、选择列表、系统通知；
- 打开新窗口、标签和窗格，按需要排布（现有窗口 API 已经能做大部分）；
- **自定义界面**：用 Lua 描述一个界面里有哪些控件、怎么排布，放在工作区标签、侧栏或对话框中，响应用户操作；
- **读写终端**：读取任意标签、任意窗格中终端某个位置或某个范围的文字，订阅输出，发送输入；
- 操作会话、文件传输、剪贴板、持久化存储、网络请求；
- 读写文件、执行命令、加载模块：直接使用完整的 Lua 标准库（`io`、`os`、`require` 等），与 Neovim 一致，不另造接口（[现行决定：本地脚本使用完整标准库](../decisions.md#本地脚本使用完整标准库)）。

## 2. 不变的原则

1. **Lua 不在界面线程运行**。解释器在独立线程（现有设计），脚本卡住或死循环不会冻结界面；Qt 对象不暴露给 Lua，脚本只拿到 ID 和值。
2. **界面由宿主创建**：自定义界面用“描述”（Lua 表）表示，宿主按描述创建 Muxora 自己的控件。因此脚本做出来的界面与 Muxora 其他界面外观一致，跟随主题，符合 [界面设计规范](ui-design-system.md)，键盘操作和无障碍名称也一致。
3. **有上限**：每类资源（控件数量、更新频率、订阅数、读取的文字量、存储大小）都有上限，超出时明确报错，不会拖垮程序。
4. **重载安全**：脚本重载或卸载时，它创建的界面、订阅、计时器、对话框全部撤销（现有机制扩展）。
5. **本地脚本可信，使用完整标准库**：用户自己放在 `User/` 下的脚本与 Neovim 的 Lua 一样，可以使用全部 Lua 标准库，不做权限管理，也不弹确认；不设执行时间、指令数和内存预算，失控的脚本由“停止正在运行的 Lua 脚本”命令、重载或退出停下（[现行决定：本地脚本使用完整标准库](../decisions.md#本地脚本使用完整标准库)，实现见阶段 9.8）。以后如果支持安装别人发布的扩展包，再为扩展包加权限声明。
6. **不用就不加载**：没有任何脚本需要运行时，Lua 的线程和解释器都不创建，不占内存，见 [§9](#9-按需加载)。

## 3. 多任务挂起与交互调用

所有脚本任务共用同一个 Lua 解释器，每个任务在独立协程中运行：

1. **多个任务同时挂起**：任务等待宿主回复时让出执行权，其他任务继续运行；可恢复任务优先于新任务，同类按到达先后恢复或启动。同时挂起的任务数有上限（默认 64），普通延迟宿主调用各自按 30 秒截止时间检查超时。（不设执行预算，见 [现行决定：本地脚本使用完整标准库](../decisions.md#本地脚本使用完整标准库)；挂起中的任务同样可以被停止命令结束。）
2. **交互调用不设超时**：宿主把“等待用户操作”的调用（对话框、输入框、选择列表等）标记为交互调用，不受 30 秒限制；脚本停止、重载、卸载或对应窗口关闭时取消，宿主收到取消通知关闭界面，Lua 端收到取消错误。

同一个功能提供两种写法，脚本按习惯选择：

```lua
-- 等待写法：在当前任务中等待用户回答（任务挂起，不阻塞其他脚本和界面）
local answer = muxora.ui.confirm{ title = '重启服务', text = '确定在 3 台服务器上重启 nginx？' }
if answer then ... end

-- 回调写法：立即返回，用户回答后调用回调
muxora.ui.confirm({ title = '重启服务', text = '...' }, function(answer) ... end)
```

## 4. 弹窗与通知

| API | 说明 |
| --- | --- |
| `ui.notify{ title, text }` | Windows 系统通知（[界面规范 §4.4](ui-design-system.md#44-通知使用-windows-系统通知)）；可选 `on_click` 回调 |
| `ui.message{ title, text, severity, buttons, modal }` | 统一对话框（界面规范 §4.3）；`buttons` 为按钮文字列表，返回被点按钮的序号；`modal` 取 `false`（默认）、`"window"`（只挡住当前窗口）、`"app"`（挡住整个程序） |
| `ui.confirm{ title, text, modal }` | 确认／取消，返回布尔值 |
| `ui.input{ title, prompt, value, password, validate }` | 快速输入的输入框模式（界面规范 §4.1）；`validate` 是 Lua 函数，返回错误文字或 `nil`；返回输入值，取消返回 `nil` |
| `ui.pick{ title, items, multiple, placeholder }` | 快速输入的列表模式；`items` 为 `{ label, description, detail, id }`；返回选中项 |
| `ui.dialog{ title, content, buttons, modal, size }` | 内容为自定义界面描述（§5）的对话框 |
| `ui.status(text, timeout_ms)` | 在状态栏显示一条消息 |

## 5. 自定义界面

### 5.1 放在哪里

| 位置 | API | 说明 |
| --- | --- | --- |
| 工作区标签 | `ui.panel{ id, title, content, icon }` 返回标签 ID | 和其他标签一样可以拆分、拖动、浮动、固定到侧栏、跟随布局保存（保存的是面板 ID，重启后由脚本重新提供内容） |
| 对话框 | `ui.dialog{ ... }` | 见 §4 |
| 工具条、状态栏、右键菜单 | 现有 API | 已经支持 |

一个面板就是一个普通的工作区标签，所以“打开一个新窗口，左边放会话列表、右边放自定义面板、底下放两个终端”这样的布局，用现有的 `windows.new`、`tabs.new`、`panes.split`、`groups.move` 加上 `ui.panel` 就能组合出来。

### 5.2 怎么描述

界面用嵌套的 Lua 表描述，每个节点有类型、可选的 `id` 和属性：

```lua
local view = {
  type = 'column', spacing = 8, children = {
    { type = 'row', children = {
        { type = 'label', text = '主机' },
        { type = 'input', id = 'host', placeholder = 'user@host', stretch = 1 },
        { type = 'button', id = 'go', text = '连接', primary = true },
    }},
    { type = 'table', id = 'results', columns = { '主机', '状态', '耗时' }, rows = {} , stretch = 1 },
    { type = 'progress', id = 'progress', value = 0, max = 100 },
  }
}

local panel = muxora.ui.panel{ id = 'user.health', title = '健康检查', content = view }

muxora.ui.on(panel, 'go', 'clicked', function(event)
  local host = muxora.ui.get(panel, 'host').text
  muxora.ui.update(panel, 'results', { rows_append = { { host, '检查中', '' } } })
end)
```

**控件**（第一批）：`label`、`button`、`input`（单行，可设为密码）、`textarea`、`number`、`checkbox`、`switch`、`radio`、`select`（下拉）、`slider`、`progress`、`separator`、`link`、`image`（只接受本地文件或内置图标名）、`list`、`table`、`tree`、`code`（只读或可编辑的代码文本，复用阶段 5 的编辑器控件）、`terminal`（嵌入一个已有终端会话的视图）。

**布局**：`row`、`column`、`grid`、`form`（标签与控件两列对齐）、`group`（带标题的分组）、`tabs`、`split`（可拖动的分隔）、`scroll`。每个节点可设 `stretch`、`min_width`、`min_height`、`align`、`visible`、`enabled`、`tooltip`。

**不允许**：任意样式表、绝对坐标、任意颜色值（颜色只能用主题颜色 ID，例如 `color = 'errorForeground'`）。这样保证脚本界面与程序其他部分风格一致，深色主题下也协调。

### 5.3 交互与更新

- **事件**：`ui.on(panel, id, event, fn)`。事件类型：`clicked`、`changed`（附新值）、`submitted`（输入框回车）、`selected`（列表、表格、树的选择变化）、`activated`（双击或回车）、`closed`（面板或对话框关闭）。同一控件的 `changed` 事件合并到下一帧，避免连续输入时产生大量回调。
- **读取**：`ui.get(panel, id)` 返回控件当前值；`ui.values(panel)` 返回全部带 `id` 控件的值。
- **更新**：`ui.update(panel, id, props)` 只改变给出的属性；列表、表格支持增量操作（`rows_append`、`rows_update`、`rows_remove`、`rows_set`），不必每次传整张表。`ui.replace(panel, id, subtree)` 替换一个子树。
- **大数据**：`table` 和 `list` 用 Qt 的 model/view 显示，十万行也只创建可见行的绘制；数据保存在宿主侧。

### 5.4 上限

| 项目 | 默认上限 |
| --- | --- |
| 每个面板或对话框的节点数 | 2000 |
| 嵌套深度 | 32 |
| 表格或列表的行数 | 100000（数据总量另受值传输上限约束，分批追加） |
| 每个脚本同时打开的面板 | 32 |
| 每秒更新次数（每个面板） | 60，超出的更新合并 |

### 5.5 为什么不用 QML 或网页

QML 或嵌入浏览器（WebView）都能做任意界面，但会带来另一套渲染和运行时：网页内核一个进程就是上百 MB 内存，与“开成百上千个会话”的内存目标冲突；而且界面风格很难与 Muxora 统一。声明式控件树复用 Muxora 自己的控件，成本低、风格一致，能覆盖工具类扩展绝大多数需要。

## 6. 终端接口

### 6.1 定位

- `terminal.list()`：全部终端（窗格 ID、标签 ID、窗口 ID、标题、类型、连接状态、尺寸）。
- 终端用窗格 ID 指定；`terminal.current()` 返回 `muxora.context()` 所指的窗格，通常就是焦点所在的；那里不是终端时为 `nil`。

### 6.2 读取

| API | 说明 |
| --- | --- |
| `terminal.size(pane)` | 列数、行数、回滚历史行数 |
| `terminal.cursor(pane)` | 光标行列 |
| `terminal.text(pane, { from, to })` | 读取一段行（行号：0 为屏幕第一行，负数为回滚历史，例如 `-100`），返回字符串数组，每项一行；行尾空白去掉 |
| `terminal.cell(pane, row, col)` | 一个单元格的文字和属性（前景、背景、粗体等；颜色为 `#rrggbb`，终端自己的前景和背景色为 `foreground`、`background`） |
| `terminal.region(pane, { row, col, rows, cols })` | 一个矩形区域的文字 |
| `terminal.screen(pane)` | 当前整屏文字 |
| `terminal.selection(pane)` | 当前选中的文字 |
| `terminal.find(pane, pattern, { regex, case, from })` | 在屏幕和历史中查找，返回匹配位置列表 |

宽字符（中文）占两列：按列定位时第二列返回空字符串，读取整行时按字符拼接。一次读取最多 10000 行，且受值传输的字节上限约束；需要更多时分批读取。读取是一个时间点的快照，不会读到半行更新。

### 6.3 写入

- `terminal.send(pane, text)`：发送文字（与用户键入相同的编码）；
- `terminal.send_keys(pane, keys)`：发送按键，例如 `'ctrl+c'`、`'enter'`；
- `terminal.paste(pane, text)`：按粘贴发送（遵守括号粘贴模式）；
- `terminal.clear(pane)`：清掉历史和屏幕，光标所在的行移到第一行，正在输入的命令还在；全屏程序运行时不清，它不知道屏幕变了；
- `terminal.scroll(pane, lines)`。

### 6.4 订阅

| API | 说明 |
| --- | --- |
| `terminal.on_output(pane, fn, { pattern })` | 有新输出时回调；给出 `pattern`（正则）时，只在新输出的行匹配时回调，匹配在 C++ 中完成，Lua 只处理命中的行。同一终端的输出按 100 ms 合并成一批 |
| `terminal.on_command(pane, fn)` | Shell 集成（OSC 133）报告的命令结束：命令文字、退出码、耗时、输出范围 |
| `terminal.on_title(pane, fn)`、`terminal.on_cwd(pane, fn)`、`terminal.on_bell(pane, fn)`、`terminal.on_exit(pane, fn)` | 标题、目录、响铃、进程退出 |
| `terminal.expect(pane, pattern, timeout_ms)` | 等待写法：等到输出匹配或超时（用于登录脚本和自动化）。从最近一次输入之后的输出找起，没写完的行（例如密码提示）也算 |
| `terminal.add_completion_provider(spec)` | 注册终端命令补全提供者，见 [终端命令补全设计 §3.6](command-autocomplete-design.md#36-lua-扩展) |

数百个终端同时订阅时，回调频率按全局上限合并（默认每秒最多 200 批），超出时把多批合成一批并标记 `dropped_batches`，保证界面和终端处理不被脚本拖慢；脚本始终能通过 `terminal.text` 读到完整内容。

## 7. 其他接口

| 分组 | 能力 |
| --- | --- |
| `windows`／`tabs`／`groups`／`panes`／`sidebar`／`layout` | 已有：创建、移动、拆分、合并、固定、保存与恢复布局 |
| `sessions` | 列出、查询、新建、修改（受 SSH config 开关约束）、删除、连接、断开、重连；事件：连接、断开、需要登录、失败 |
| `local_terminals` | 本地终端配置列表，用某个配置打开终端 |
| `sftp` | 列目录、新建目录、改名、删除、上传、下载；经 `events.on('sftp.progress', ...)` 发布传输进度事件（见 §7.1） |
| `files` | 监听文件和目录变化（`watch`）。读写文件、列目录用标准库 `io`／`os`，不提供重复接口 |
| `clipboard` | 读写剪贴板文字 |
| `storage` | 每个脚本独立的持久化键值存储（JSON 值，每脚本上限 10 MiB），按脚本相对 `User` 的路径保存在 `User/lua-storage/` 下 |
| `http` | 异步网络请求（GET／POST 等，超时、响应大小上限），基于 Qt Network |
| `app` | 启动外部程序（已有）、读取其输出（新增：`app.run` 等待结束并返回输出，大小有上限）、播放声音（已有） |
| `commands`／`keymap`／`context` | 已有命令和快捷键；新增 `when` 条件与上下文键（阶段 3） |
| `settings`／`theme` | 已有读写与声明设置项；新增主题颜色覆盖（阶段 2.8） |
| `events` | 统一事件：窗口、标签、焦点、布局、主题、设置变化、会话、终端、传输 |
| `timers`／`clock` | 已有 |

### 7.1 SFTP 接口

操作服务器和本机上的文件，全部异步执行，不阻塞界面线程和其他脚本任务。`place` 传 `'local'`、服务器引用（OpenSSH 主机别名、`'host::别名'`、`'session:<id>'` 或 `'user@host[:port]'`）或文件／终端窗格 ID；传 `nil`（或在 `sftp.list` 中省略）时取来源窗口当前活动的文件或终端窗格，没有时为 `'local'`。相对路径按该窗格的当前目录解析，没有窗格时按该地点的主目录解析。目标服务器需要用户先在界面完成登录时立即报错，说明正在等待用户登录，不无限挂起任务。

| API | 说明 |
| --- | --- |
| `sftp.list(place, path, { mask, from, limit })` | 列出目录（`path` 省略或空字符串时为当前目录或主目录；`mask` 为 WinSCP 文件掩码，`from` 为 0 基起始下标，`limit` 为 `1..10000`，默认 `10000`），返回 `{ place, path, pane?, files, total, from? }`。`files` 每项为 `{ name, kind, size, modified?, permissions?, unreadable_name? }`（`kind` 取 `'file'`、`'directory'`、`'link'`、`'other'`，`modified` 为 UTC ISO 8601 时间，`permissions` 为八进制字符串） |
| `sftp.make_folder(place, path)` | 创建目录及缺失的上级目录，返回 `{ place, path, pane? }` |
| `sftp.rename(place, path, to)` | 在同一地点内改名或移动（`to` 为新名称、新路径或已存在的目标目录），返回 `{ place, path, to, pane? }` |
| `sftp.delete(place, path)` | 删除文件或目录（本机非网络路径移入系统回收站，服务器和网络路径直接删除），返回 `{ place, path, recoverable, pane? }` |
| `sftp.upload(place, from, to, { when_exists, mask, wait })` | 将本机单个路径或路径列表 `from` 上传到 `place` 的目标目录或文件路径 `to`（省略或为空时为当前目录或主目录），加入用户的传输队列 |
| `sftp.download(place, from, to, { when_exists, mask, wait })` | 将 `place` 上的单个路径或路径列表 `from` 下载到本机目标目录或文件路径 `to`（省略或为空时为本机主目录），加入用户的传输队列 |

`upload` 与 `download` 的 `when_exists` 取 `'ask'`、`'skip'`、`'replace'`、`'keep_both'`、`'replace_older'`、`'replace_other_size'` 或 `'continue'`（省略时跟随传输设置），`mask` 省略时跟随全局排除掩码。`wait` 默认为 `true`，等待传输完成、失败、暂停或等待用户处理同名冲突后返回传输状态表；设为 `false` 时入队后立即返回。传输状态表含 `{ id, state, from_place, to_place, from, to, bytes, total_bytes, files, total_files, bytes_per_second }` 及按需出现的 `items`、`counting`、`skipped`、`error`、`failed_files`、`failures`（`{ file, error }` 列表），`state` 取 `'waiting'`、`'running'`、`'paused'`、`'asking'`、`'retrying'`、`'failed'`、`'done'` 或 `'cancelled'`。

传输进度通过 `events.on('sftp.progress', fn)` 订阅，`event.data` 与上述传输状态表结构一致。进度事件每秒最多发送 10 次，同一传输在间隔内的多次变化合并为最新状态；完成时以 `state = 'done'`（或 `'failed'`／`'cancelled'`）结束。脚本停止、重载或卸载后不再触发回调，也不取消用户在传输面板中看得到的传输任务。

## 8. 开发体验

- `modules/window-system-lua/src/api_catalog.cpp` 的接口目录和 `User/types/muxora.d.lua` 类型声明文件覆盖全部新接口；[阶段 5](../plan/phase-5-lua-tools.md) 的内置编辑器、控制台和补全共用同一份描述。
- `lua-guide.md` 为每个分组给出可直接运行的示例；“工具 → Lua → 示例”可以把示例复制到 `User/scripts/` 并打开。
- 脚本出错时，错误堆栈中的位置可点击，在编辑器中打开。

## 9. 按需加载

**什么时候加载**：只在下面任一情况发生时才创建 Lua 线程和解释器：

- 启动时存在 `User/init.lua`，或 `User/scripts/` 下有启用的脚本；
- 用户执行“运行 Lua 脚本”、打开 Lua 控制台、在编辑器中运行或检查脚本；
- 恢复的布局中有 Lua 面板标签（§5.1），需要脚本提供内容；
- 用户通过 [命令行启动请求](settings-and-commands-design.md#71-命令行启动) 运行 Lua 文件，或用 `--command` 执行脚本注册的命令。

**没有加载时**：“工具 → Lua”菜单里的命令照常可用（它们是 C++ 命令，执行时才加载）；用户快捷键文件照常读取，不依赖 Lua。

**什么时候卸载**：加载过配置脚本、有任务没结束，或者还有命令、事件订阅、计时器、面板等会回到脚本里的注册时，解释器常驻：之后运行的代码可以用配置里定义的函数和变量。都没有时（例如只临时运行过一段代码，或者删掉脚本后重新加载），空闲 5 分钟后释放解释器并结束线程，下次需要时再加载。

**代价**：第一次需要 Lua 时创建线程、解释器并执行引导脚本，只要几毫秒到十几毫秒，用户感觉不到。
