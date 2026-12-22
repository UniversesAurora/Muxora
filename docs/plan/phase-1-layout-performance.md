# 阶段 1：布局性能

**目的**：布局操作的成本只与“变化的部分”有关，而不是与标签总数成正比；内容控件不再因为无关操作改 parent。

**阶段约束**：

- 每一步都在改动前后运行 `tools/bench.ps1`，关键数字写进提交说明。`cycle` 场景很慢，不涉及时用 `-Scenario` 跳过。
- 行为不变：现有测试的断言、超时和负载一律不改。所有对外信号（`layoutChanged`、`allWindowsClosed`、`lastWindowAboutToClose`）的发出次数和顺序保持不变。
- 重入保护必须保留：宿主回调可能在任何 `emit` 或 `setFocus` 中同步销毁 `WindowManager`；每次回调后的 `QPointer` 检查不能删。
- 模型的“候选副本 + 校验”原子性是正确性基础。快速路径只能用于不改变成员关系（哪个标签在哪个组、哪个窗格在哪个标签）的操作，并且要证明不变量不会被破坏。

---

## 1.8 启动时恢复会话对象，界面按需创建

> 用户要求恢复后所有连接都在（[启动时恢复会话设计](../design/session-restore-design.md) §3），所以：**会话对象（连接、终端状态）在恢复时为全部标签立即创建，只有界面项按需创建。**

**目标**：恢复布局时，窗口系统把全部标签的内容描述一次性交给宿主，宿主据此立即创建全部会话对象；每个窗格的 Quick 内容项在第一次显示时才通过工厂创建。

**现状**（2026-12 核对）：标签页的外壳已按需创建，但内容项没有。恢复时 `QuickWorkspace` 的 `prepareRestoredContent()` 为快照里的每个窗格调用工厂，任何一个失败就整体回滚；之后 `sync()` 也为模型里每个还没有内容的窗格调用工厂。

**涉及文件**：`window_manager.hpp`、`layout_persistence.cpp`（`restoreLayout`）、`quick_workspace.{hpp,cpp}`（`prepareRestoredContent`、`commitRestoredContent`、`sync`）、`quick/content_host.*`、`src/app/layout_file.cpp`（启用）、`src/workspace_host/`（占位内容拆成“对象 + 视图”，用来验证路径）、外部宿主夹具。

**实现**：

1. `restoreLayout` 增加一个选项参数，带 `contentRestored` 回调：模型提交后、创建任何内容项之前调用一次，列出全部窗格的 `TabId`、`PaneId`、`TabOptions` 和恢复后是否立即显示；可见的在前，其余按访问时间从近到远。不传选项时行为不变。
2. 回调的约定写进头文件注释：宿主可以创建业务对象，但不能改布局，检测到 `stateId()` 变化时恢复失败并回滚；回调可能销毁管理器，按现有方式检查 `QPointer`。
3. 宿主打开“按需创建”后，恢复准备和 `sync()` 只为将要显示的窗格调用工厂，其余在标签页第一次显示时创建，每个窗格只调用一次。宿主用 `PaneId` 找到恢复时已建好的会话对象，返回它的视图。
4. 恢复的事务保证跟着变：可见内容创建失败仍整体回滚；之后按需创建失败时，窗格里显示“无法创建内容”，并通过 `commandFailed` 报告。
5. 关闭从未显示的标签时不调用工厂，宿主在关闭通知里按 `PaneId` 释放会话对象。取内容项的接口对这类窗格返回空，宿主不能用它判断会话是否存在。
6. 窗格第一次显示时，现有的内容可见性通知照常发出，宿主据此把该会话提到连接队列队首（阶段 7.10）。

**测试**（加进 `quick-workspace-content`，恢复的事务用例放在原套件）：

- 50 个标签、两个窗口的布局恢复时，回调只调用一次、包含全部窗格、顺序正确，工厂只为可见窗格调用；逐个激活后各调用一次，内容身份稳定。
- 关闭从未显示的标签不调用工厂，关闭通知包含它的 `PaneId`。
- 回调中修改布局时恢复失败、模型回到恢复前；回调中销毁管理器不崩溃。

**验证**：上述套件、`view-state`、`tab-creation`、应用部署夹具（重启恢复）；基准 `restore` 场景前后对比。

---

## 1.9 布局保存移出 GUI 线程（应用侧）

**目标**：保存时 GUI 线程只生成快照；JSON 编码与写盘在工作线程完成。

**先测**：看 `save` 场景的数据；若 2000 个标签时 `toJson` 加写盘仍低于 5 ms，可以只做紧凑格式，不做线程化，并在提交说明里写明理由。

**涉及文件**：`src/app/main.cpp`（`save`），或 6.1 之后的 `src/app/layout_store.cpp`。

**实现**：

1. 编码改为 `QJsonDocument::Compact`。读取端不受影响。
2. 新增 `LayoutStore` 类：`void saveAsync(QJsonObject snapshot)`、`bool saveNow(QJsonObject snapshot)`。
   - `saveAsync`：递增序号，把快照交给 `QThreadPool::globalInstance()->start()`；工作线程中编码、`QSaveFile` 写入。写完通过 `QMetaObject::invokeMethod(store, ..., Qt::QueuedConnection)` 回到 GUI 线程报告结果。
   - 序号保证新快照不会被旧任务覆盖：工作线程写入前检查 `latestSequence` 是否仍等于自己的序号，不是则放弃。用 `std::atomic<quint64>`。
   - 同一时间最多一个写任务在运行，新的请求只记录“最新快照”，当前任务结束后再写（容量为 1 的队列）。
   - `saveNow`：等待正在运行的任务结束（`QThreadPool::waitForDone` 不合适，因为线程池是全局的；用 `QFuture` 或自己的 `QMutex` + `QWaitCondition`，等待有超时），然后同步写入。
3. 自动保存（700 ms 定时器）用 `saveAsync`；`lastWindowAboutToClose`、`aboutToQuit`、`application.exit`、`layout.save` 命令用 `saveNow`，保持“退出前保存完成”的现有保证。

**测试**：应用侧新增 `muxora.layout-store`（model 层）：连续 100 次 `saveAsync` 后 `saveNow`，文件内容等于最后一次快照；模拟写入失败（只读目录）时报告失败且不崩溃；旧任务晚完成时不覆盖新内容（用可注入的延迟钩子）。

**验证**：新套件、`application-exit-test.ps1`、`lua-deployment-test.ps1`。

---

## 1.11 结构变化与同步批量关闭的成本（先测量）

**目标**：知道“新建／删除组”这类结构变化，以及没有事件循环时连续关闭大量标签的实际成本，再决定是否需要改实现。

**涉及文件**：`modules/window-system/benchmarks/layout_scale_benchmark.cpp`（`timed()`、`settleEventLoop()`、`recordCycle()`）、`tools/bench.ps1`；若决定优化，再加 `quick/dock_surface_item.cpp`（`sync()`、`syncGroup()`）和 `quick/quick_workspace.cpp`（`sync()`）。

**实现**：

1. 基准新增场景 `group`：100／500／1000 个标签时，把一个标签移到新组（新建组）再移回（删除组），各记录单次命令加工作区同步的 p50／p95。
2. 基准新增场景 `batch-close`：在同一个函数调用里连续关闭 200 个标签，期间不调用 `processEvents()`，记录关闭前、全部关闭后（尚未处理延迟删除）、`settleEventLoop()` 之后三个时刻的私有提交和 `QObject`／`QQuickItem` 数。现有 `settleEventLoop()` 每次都会处理延迟删除，覆盖不到这种情况。
3. 按 [代码规范](../code.md#性能) 的 p95 ≤ 50 ms 判断：`group` 在 1000 个标签时超过就把就地更新扩展到结构变化（只替换变化的分割子树），先在本节补写子步骤再实现；`batch-close` 的峰值若明显高于关闭后的稳定值（写出倍数和绝对值），评估在没有嵌套刷新时直接删除，写明生命周期理由。都没有超标时只记录数字，不改实现。

**测试**：基准场景本身；若改实现，按 1.6 的方式补“未变化的组和视图指针不变”的用例。

**验证**：`pwsh tools/bench.ps1` 的前后两次结果，写进提交说明。

---
