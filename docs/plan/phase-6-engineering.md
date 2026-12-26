# 阶段 6：工程

**目的**：降低构建和测试成本，让问题更早暴露，为业务接入准备结构。

---

## 6.6 持续集成

**目标**：`.github/workflows/ci.yml` 构建并跑 `model`、`widget` 层，正式发布前只能手动启动，开始发布时改回每次推送都跑。除此之外，再查静态问题和内存错误，每日跑 `desktop` 层和部署夹具。

**实现**：

1. aqtinstall 出了支持 Qt 6.12 的正式版后，`ci.yml` 改用正式版，不再指定它主分支的提交。
2. 按 [格式和静态检查](../code.md#格式和静态检查) 跑 `clang-tidy`，再用 `-Configuration Asan` 跑一遍 `model`、`widget` 层。太慢就放进每日工作流。
3. 每日工作流 `.github/workflows/nightly.yml`：全量 `ctest`、`tools/verify.ps1` 的独立模块与外部宿主部分、`-Package` 加部署夹具。桌面层在托管 runner 上可能因没有交互桌面而失败；如果失败原因是环境，结果单独标注，不与代码失败混在一起。

---

## 6.8 `WindowManager` 领域门面（后续）

**目标**：减少 `WindowManager` 的公开方法数量，按领域分组。

**实现要点**：增加轻量门面对象（值类型，内部只保存 `WindowManager*`），例如 `manager.layout().moveTab(...)`、`manager.chrome().registerToolbar(...)`、`manager.view().setZenMode(...)`；同步替换现有调用方，不保留转发接口。门面必须在外部宿主夹具中使用。这一步改变公开 API，需要先写设计说明并经过评审，再拆分实现。

**状态**：未开始（需要设计评审）。

---
