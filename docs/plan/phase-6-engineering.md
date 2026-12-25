# 阶段 6：工程（CI、拆分大文件）

**目的**：降低构建和测试成本，让问题更早暴露，为业务接入准备结构。

**阶段约束**：

- 纯重构步骤（6.7）不改变任何行为，验证以现有测试和部署夹具为准；提交说明写明“无行为变化”。

---

## 6.6 持续集成

**目标**：每个 PR 自动构建并运行 `model`、`widget` 层；每日运行 `desktop` 层和部署夹具。

**涉及文件**：新建 `.github/workflows/ci.yml`、`.github/workflows/nightly.yml`。

**实现**：

1. Runner：`windows-2025`（或当时最新的 Windows 镜像）。
2. Qt 获取：先验证可行性——aqtinstall 稳定版对 Qt 6.11 之后的仓库布局有[兼容问题](https://github.com/miurahr/aqtinstall/issues/1007)。依次尝试：(1) 新版 `install-qt-action`／aqtinstall 是否已支持 6.12 的 `msvc2022_64` 套件；(2) 官方在线安装器的无人值守模式（需要 Qt 账号，凭据放在仓库机密中）。两者都不可行时，CI 只构建不依赖 Qt 的部分是没有意义的——记录为“环境阻塞”，不要用其他 Qt 版本代替。
3. 工具链按 [开发环境](../development.md#工具链) 准备，依赖由 `tools/build.ps1` 安装。缓存：Qt kit（按版本和编译器做键）、`FetchContent` 的下载目录、vcpkg 的二进制缓存。
4. PR 工作流：安装 Qt 和 Python 3 → 按 [格式和静态检查](../code.md#格式和静态检查) 跑 `clang-tidy` → 用 `tools/build.ps1` 构建并运行 `model`、`widget` 层，再用 `-Configuration Asan` 跑一遍（含翻译检查 `translations.coverage` 和 `translations.checker`，[用法](../testing.md)） → 上传 `out/test-results/` 和失败时的 `out/diagnostics/`。
5. 每日工作流：全量 `ctest`、`tools/verify.ps1` 的独立模块与外部宿主部分、`-Package` 加部署夹具。桌面层在托管 runner 上可能因没有交互桌面而失败；如果失败原因是环境，结果单独标注，不与代码失败混在一起。
6. CI 结果与本地结果分开记录；本地验证仍按 [README](../plan.md) 执行。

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
