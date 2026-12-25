# 阶段 6：工程（CI、拆分大文件）

**目的**：降低构建和测试成本，让问题更早暴露，为业务接入准备结构。

**阶段约束**：

- 纯重构步骤（6.7）不改变任何行为，验证以现有测试和部署夹具为准；提交说明写明“无行为变化”。

---

## 6.6 持续集成

**目标**：在每次推送都构建并跑 `model`、`widget` 层的 `.github/workflows/ci.yml` 之外，再查静态问题和内存错误，每日跑 `desktop` 层和部署夹具。

**实现**：

1. aqtinstall 出了支持 Qt 6.12 的正式版后，`ci.yml` 改用正式版，不再指定它主分支的提交。
2. 按 [格式和静态检查](../code.md#格式和静态检查) 跑 `clang-tidy`，再用 `-Configuration Asan` 跑一遍 `model`、`widget` 层。太慢就放进每日工作流。
3. 每日工作流 `.github/workflows/nightly.yml`：全量 `ctest`、`tools/verify.ps1` 的独立模块与外部宿主部分、`-Package` 加部署夹具。桌面层在托管 runner 上可能因没有交互桌面而失败；如果失败原因是环境，结果单独标注，不与代码失败混在一起。

---

## 6.7 布局模型按职责拆开

**目标**：`model/layout_model.cpp` 同时管查询、窗口和标签组、标签夹、边栏与固定、一致性检查、JSON 读写。按职责分成几个文件，让改一件事时只读那一件。行为不变。

**实现**（逐个文件、各自提交）：

1. JSON 读写（`toJson`、`fromJson` 及其辅助）、`validate()` 及其辅助、标签夹操作、边栏与固定操作各成一个源文件，和已有的 `pinned_layout.cpp`、`tab_ordering.cpp` 并列；查询和核心操作留在原文件。
2. 共用的匿名命名空间函数移到内部头文件 `model/layout_model_p.hpp`。
3. 其他源文件只在也混了不相干的事时才拆，标准见 [代码规范](../code.md#写最直接的实现)。

**验证**：每次拆分后全部相关套件通过；`toJson()` 输出不变；外部宿主夹具通过。

---

## 6.8 `WindowManager` 领域门面（后续）

**目标**：减少 `WindowManager` 的公开方法数量，按领域分组。

**实现要点**：增加轻量门面对象（值类型，内部只保存 `WindowManager*`），例如 `manager.layout().moveTab(...)`、`manager.chrome().registerToolbar(...)`、`manager.view().setZenMode(...)`；同步替换现有调用方，不保留转发接口。门面必须在外部宿主夹具中使用。这一步改变公开 API，需要先写设计说明并经过评审，再拆分实现。

**状态**：未开始（需要设计评审）。

---
