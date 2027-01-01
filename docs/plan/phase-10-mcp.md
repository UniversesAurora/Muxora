# 阶段 10：AI 通过 MCP 操作 Muxora

设计见 [AI 通过 MCP 操作 Muxora](../design/mcp-design.md)。

**阶段约束**：

- `ai.access` 为 `off` 时不监听、不创建任何对象。
- 工具尽量转给 Lua 接口背后已有的处理函数（`ScriptHost` 的 `handlers` 和 `AppScriptServices::invoke`），缺的能力先补进那里，Lua 也跟着能用。
- 每个工具的测试都从 MCP 请求开始、检查用户能看到的结果，不只测处理函数。

| 步骤 | 内容 | 前置 |
| --- | --- | --- |
| 10.1 | 连接、协议和最基本的工具 | |
| 10.2 | 终端 | 10.1 |
| 10.3 | 命令的参数声明 | |
| 10.4 | 询问、标记和暂停 | 10.2 |
| 10.5 | 会话 | 10.1 |
| 10.6 | 设置、Lua 和截图 | 10.1 |
| 10.7 | 文件和传输 | 10.5 |
| 10.8 | 读和操作界面控件 | 10.4 |
| 10.9 | 设置页里的接入说明 | 10.4 |

## 10.1 连接、协议和最基本的工具

- `src/mcp/`：`muxora-mcp` 命令行程序。逐行读写 JSON-RPC，回答 `server/discover`、`initialize`、`ping`、`tools/list`、`tools/call` 和取消。工具的名字、说明、参数和类别写在一份目录里，Muxora 也用它判断类别。
- Muxora 里：设置 `ai.access`、只限当前用户的本机管道、把请求交给处理函数。`ask` 在 10.4 之前不提供。
- 工具：`app_start`、`state_read`、`command_list`、`command_run`。

**测试**：新旧两种协议的开头；不认识的版本、方法和工具；取消；每一档权限能用和不能用什么；没在运行时的错误；两个 AI 程序同时接着。

## 10.2 终端

`terminal_read`、`terminal_wait`、`terminal_run`、`terminal_input`，以及环境变量 `MUXORA_TERMINAL`。

**测试**：有和没有 Shell 集成；到时间还在运行；正在运行或用户打了一半时拒绝；输出太长；全屏程序；执行途中终端关闭或断线；中文。

## 10.3 命令的参数声明

`Command` 加上参数的声明：名称、类型、说明、可选值、是否必填。现在已经接受参数的命令补上声明；现在只会弹出选择框的命令也接受参数。快捷键文件的补全以后用同一份。

## 10.4 询问、标记和暂停

设计 §5 的 `ask`、§6 的全部。询问的窗口和状态栏的样子先画出来给用户看。

## 10.5 会话

`session_list`、`session_open`、`session_save`、`session_delete`。登录时要密码、要确认服务器身份的由用户在窗口里回答，调用返回“等用户登录”。[9.7](phase-9-lua-extension-api.md#97-会话本地终端sftp-接口) 的 `sessions` 接口一起做。

## 10.6 设置、Lua 和截图

`setting_read`、`setting_write`、`lua_run`、`screenshot`。

## 10.7 文件和传输

`file_list`、`file_read`、`file_write`、`file_change`、`transfer_start`、`transfer_list`，用文件页和传输队列在用的类。

## 10.8 读和操作界面控件

从 `QAccessible` 读出控件树，按编号点击、填写、选择。读屏软件看不到名字的控件，在这一步补上名字。

## 10.9 设置页里的接入说明

`ai.access` 的说明、各家 AI 程序的接入命令和复制按钮。设置页现在只能放由声明生成的设置项，和 [7.14](phase-7-terminal-and-sessions.md#714-muxora-ssh-代理的界面) 是同一个限制，一起解决。
