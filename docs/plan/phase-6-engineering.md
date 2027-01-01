# 阶段 6：工程

**目的**：降低构建和测试成本，让问题更早暴露，为业务接入准备结构。

---

## 6.6 持续集成

**目标**：完善 `.github/workflows/ci.yml` 和 `.github/workflows/nightly.yml` 的托管运行验证，并在开始正式发布时开启自动触发。当前两者均只保留 `workflow_dispatch` 手动启动，工作流内容见 [开发环境](../development.md#部署和打包)。

**剩下的事**：

1. aqtinstall 出了支持 Qt 6.12 的正式版后，`.github/actions/setup/action.yml` 改用正式版，不再指定它主分支的提交。
2. 清完现有的 `clang-tidy` 告警后把告警设为失败（例如 `.clang-tidy` 的 `WarningsAsErrors`），让新引入的告警能拦住 `ci.yml`。
3. 在 GitHub 托管 runner 上实际跑通 `ci.yml` 和 `nightly.yml`，核对桌面层与部署夹具的结果。如果因为那里没有交互桌面而失败，把它和代码的失败分开报告；开始正式发布时，`ci.yml` 改回推送和拉取请求自动运行，`nightly.yml` 加上每日定时运行。

---

## 6.8 `WindowManager` 领域门面（后续）

**目标**：减少 `WindowManager` 的公开方法数量，按领域分组。

**实现要点**：增加轻量门面对象（值类型，内部只保存 `WindowManager*`），例如 `manager.layout().moveTab(...)`、`manager.chrome().registerToolbar(...)`、`manager.view().setZenMode(...)`；同步替换现有调用方，不保留转发接口。门面必须在外部宿主夹具中使用。这一步改变公开 API，需要先写设计说明并经过评审，再拆分实现。

**状态**：未开始（需要设计评审）。

---
