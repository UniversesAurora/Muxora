# 阶段 10：AI 通过 MCP 操作 Muxora

设计见 [AI 通过 MCP 操作 Muxora](../design/mcp-design.md)。

**阶段约束**：

- `ai.access` 为 `off` 时不监听、不创建任何对象。
- 功能写在 `src/control/`，Lua 接口和 AI 工具只做转换。现在写在 Lua 接口里的，用到哪块就把哪块搬过去。
- 新工具写进 `src/mcp/tools.json`（名称、说明、参数、是否只读），实现用 `AiAccess::addTool` 登记。
- 每个工具的测试都从 MCP 请求开始、检查用户能看到的结果，不只测处理函数。

| 步骤 | 内容 | 前置 |
| --- | --- | --- |
| 10.4 | 操作时的标记和操作记录 | 等 Mac 开机 |
| 10.11 | Lua 取终端文字也用共用的那一层 | |

## 10.4 操作时的标记和操作记录

设计 §6 里标签上的标记、状态栏的显示，以及点开后的操作记录和断开。样子先对照 macOS，见 [等用户](../plan.md#等用户)，再画出来给用户看。

## 10.11 Lua 取终端文字也用共用的那一层

`src/app/script_services/terminal_api.cpp` 里取格子、区域和查找的部分改用 `src/control/terminal_text`，删掉它自己的一份。Lua 接口的样子不变。
