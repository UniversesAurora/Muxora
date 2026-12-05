# Windows 平台经验

适用于 Windows 11（26200），自绘标题栏的窗口。

## 输入法

### 输入法状态要把 TSF 配置和 IMM 模式一起保存

- **现象**：TSF 输入法在两个标签里设成不同的输入模式，切回后没有恢复。最初只保存键盘布局和 IMM 模式。
- **原因**：活动输入处理器只能从 TSF 配置接口取得；Qt 的编辑控件不一定有可读的 TSF 转换模式隔离区，这时准确的模式位只在输入窗口的 IMM 上下文里。只保存一层，换一种输入法就缺一部分状态。另外，读得到模式不等于写得回去：[ImmSetConversionStatus](https://learn.microsoft.com/en-us/windows/win32/api/imm/nf-imm-immsetconversionstatus) 说明 Windows 8 起部分日文 IME 按用户保持模式，获得焦点时可能拒绝修改。
- **做法**：平台层把活动 TSF 配置、键盘布局、TSF 隔离区和 IMM 开关／转换／句子模式作为一个不透明状态整体保存，不简化成中英文布尔值。恢复时先激活 TSF 配置，再写隔离区，缺的项用 IMM 补；写入被拒绝时不报错，也不改用户的系统设置。IMM 上下文取顶层窗口已有的句柄，不对编辑器调用 `winId()`，否则会建出原生子窗口（见 [原生子窗口会破坏命中测试](#窗口里出现原生子窗口会破坏命中测试)）。复现要用真实的标签点击和编辑器点击，不用直接调用管理器 API 代替。
- **验证**：`InputMethodNativeTest::installedLayoutsRoundTripAndTabsRestore` 检查已装布局和模式往返；`inputProcessorModeFollowsTabScope` 遍历系统里的 TSF 输入处理器，取第一个能写模式的，在两个真实标签之间切换并逐次读取。候选窗和实际输入效果要用户试用。
- **出处**：2026-10-24，`26696f8`、`91956aa`、`a13a17c`。

## 标题栏与命中测试

### 只有最大化 / 还原按钮返回 `HTMAXBUTTON`

- **现象**：最大化按钮悬停时不出现 Win11 的 Snap 布局浮窗；或者最大化后悬停最小化、关闭按钮，系统黄底黑边的经典提示和 Qt 的主题提示同时出现。
- **原因**：Snap 浮窗只在 `WM_NCHITTEST` 返回 `HTMAXBUTTON` 时出现，由系统处理，普通窗口和最大化窗口都一样。而只要返回原生标题按钮命中（`HTMINBUTTON`、`HTCLOSE` 等），Windows 就会显示自己的经典提示；拦截 `WM_NCMOUSEHOVER` 等悬停消息也挡不住。
- **做法**：最大化 / 还原按钮返回 `HTMAXBUTTON` 以保留 Snap；最小化和关闭在任何状态下都返回 `HTCLIENT`，交给 Qt 处理点击和提示。原生命中只集中在 `platform/windows/window_frame.cpp`。
- **验证**：`CaptionStripTest::maximizedCaptionButtonsShowThemedToolTips`，以及边缘、角落命中测试。
- **出处**：`944a9c6`。

### 窗口里出现原生子窗口会破坏命中测试

子控件变成原生窗口后，鼠标所在位置的 `WM_NCHITTEST` 发给子窗口而不是顶层窗口，顶层窗口的 `HTMAXBUTTON` 不再生效，Snap 浮窗消失。原因和避免方法见 [Qt Widgets：不要对还没有句柄的弹窗调用 `winId()`](qt-widgets.md#不要对还没有句柄的弹窗调用-winid)。排查时先枚举子窗口，见 [调试方法](debugging.md#枚举原生子窗口)。

## 窗口框架

### 自绘标题栏要保留系统缩放边框，就不能设 Qt 的无边框标志

- **现象**：想让左、右、下的缩放区像普通窗口一样落在可见边框外，只在 `WM_NCCALCSIZE` 里把客户区缩小一圈，窗口右边和下边的内容被裁掉。
- **原因**：Qt 6.12 对没有最大化的 `Qt::FramelessWindowHint` 窗口跳过边距计算（`qwindowswindow.cpp` 的 `shouldOmitFrameAdjustment()`），始终把整个窗口矩形当成客户区。不带这个标志时，Qt 直接从 `WM_NCCALCSIZE` 的结果读出边距（`qWindowsWndProc`），之后在 `WM_SIZE` 里还会用 `AdjustWindowRectEx` 按当前样式重算一次（`calculateFullFrameMargins()`，顶部取实际差值）。
- **做法**：窗口不带无边框标志；`WM_NCCALCSIZE` 在左、右、下按 `AdjustWindowRectExForDpi` 给出的边框内缩，顶部不缩，这样和 Qt 的重算结果一致。Qt 建窗口时按带标题栏的样式留了边距，而且建窗口的过程中和之后的标志修改都会触发边框重算：在程序自己换边框之前，`WM_NCCALCSIZE` 交给系统默认处理；换边框时用一次 `SetWindowPos` 同时改边框和外框，让客户区不动，并在 HWND 上记一个属性（`SetPropW`）表示已经换过，Qt 改标志、Windows 复用句柄号都不会弄错。`QWidget` 缓存了边框偏移（`pos()` 与 `geometry()` 的差），只在窗口报告移动或大小变化时刷新；换边框后客户区没动，要给 `QWindow` 发一个位置不变的 `QMoveEvent`，否则 `pos()`、`move()` 一直按建窗口时的标题栏高度偏移。拖动预览保留 `WS_BORDER`，但不保留实际外侧缩放边框，原因见下一条。
- **验证**：`NativeFrameTest::nativeCaptionDoesNotConsumeClientSpace` 检查客户区与窗口矩形的关系和 Qt 几何；`EdgeTabInteractionTest::railTitleLengthChangesKeepTheLeadingTabInPlace` 在建窗口时客户区被加高标题栏高度（700×500 变成 700×529）时失败；`reorderedWholeWindowDragCannotRestoreTheStockCaption` 拖动预览来回后检查窗口位置，去掉 `WS_CAPTION` 时偏 1 像素失败；`CaptionStripTest::clientEdgesBelongToContent` 检查客户区边缘归内容、外侧是缩放命中。
- **出处**：2026-10-24，8.1。

### 不规则拖动预览不能沿用普通窗口的外侧边框

- **现象**：把标签拖回标签条时，预览顶部和四周出现亮线，标签旁本应透明的区域也被一条白线贯穿。
- **原因**：普通窗口的客户区在系统边框内，预览虽然应用了不规则 region，却仍沿用这一层边框。Qt 控件不画它，修改 QSS 或重复写 DWM 边框颜色都不能解决。
- **做法**：正常窗口和紧凑预览分别计算非客户区；保持客户区几何，切换时重新算外框。Qt 6.12 的 `calculateFullFrameMargins()` 会在客户区和外框大小完全相同时保留 `WM_NCCALCSIZE` 给出的零边距（`QTBUG-117704`，见 [Qt 源码](https://code.qt.io/cgit/qt/qtbase.git/tree/src/plugins/platforms/windows/qwindowswindow.cpp?h=6.12)），不需要切换 Qt flags、换 HWND 或修改 DWM 合成策略。
- **验证**：`compactPreviewHasNoFrameAcrossItsTransparentGap` 检查六种预览的原生客户区、外框和透明缺口像素；旧实现六行均因客户区仍有外侧边距而失败。原有捕获、内容身份和往返位置断言保留。
- **出处**：2026-10-25，见 [验证记录](../verification-log/2026-10.md#81-紧凑拖拽预览的白边2026-10-25)。

### 自绘边框的窗口不能用 Qt 的 normalGeometry

- **现象**：Quick 窗口设好位置后立刻最大化，保存的普通位置是窗口创建时的尺寸；改用 Qt 的平台普通位置后，又比实际位置偏下 7 像素、矮 6 像素。
- **原因**：`QWindow` 的移动和尺寸事件经窗口系统队列异步到达，`showMaximized()` 却立刻改掉 `windowStates()`，所以按“当前是普通状态”过滤事件的缓存会错过最大化前的位置（`QWidget` 的 `setGeometry` 同步发事件，没有这个问题）。Qt 6.12 的 `QWindowsWindow::normalGeometry()` 从 `GetWindowPlacement` 的外框里减去当前状态的边距，而本项目的普通窗口只在左、右、下留系统缩放边框，顶部没有。
- **做法**：读 `GetWindowPlacement` 的 `rcNormalPosition`，按工作区偏移换成屏幕坐标，减去 `sizingFrame()`，再从物理像素换成逻辑坐标（`nativeNormalGeometry()`）。
- **验证**：`WindowPlacementTest::maximizedAndMinimizedPreserveNormalPlacement` 的两行“先最大化再最小化”；只用缓存或只用 Qt 的换算时都失败。
- **出处**：2026-12-03，见 [验证记录](../verification-log/2026-11.md#quick-窗口位置的保存与通知2026-12-03)。

### 全屏切换中途按原生样式判断是否全屏

- **现象**：浮动窗口进入全屏后高度占满，左右两边却各留一道缝；退出全屏后窗口比原来小一圈（`Unable to set geometry` 警告）。
- **原因**：Qt 6.12 用没有 `WS_THICKFRAME` 的弹出样式模拟全屏，并且先改原生样式、后更新 `QWindow` 的状态（`QWindow::setWindowStates` 先调平台再赋值）；进入全屏时它在中途同步处理几何变化，会顺带补发此前排队的旧窗口状态事件，`QWidget` 和 `QWindow` 短暂地报告“最大化”“普通”。按这些状态决定边框，就会在全屏中途套回普通边框，或在退出时按无边框计算客户区。
- **做法**：`WM_NCCALCSIZE` 和 `WM_STYLECHANGING` 只看原生样式：有 `WS_POPUP`、没有 `WS_THICKFRAME` 就是 Qt 的全屏样式，不改它、不留边框。其他地方判断全屏时把原生样式也算进去。
- **验证**：`NativeFrameTest::expandedModesFillNativeClientWithoutFrameOrRoundCorners` 的浮动窗口三行，以及 `FocusModeTest::paneScopePreservesNestedSplitsAndBars` 退出全屏后的窗格位置；按 Qt 状态判断时两者都失败。
- **出处**：2026-10-24，8.1。

## 字体

### 多字体的界面字体会在第一次量字时加载全部字体族

- **现象**：Muxora 从建管理器到第一个窗口出第一帧约 1.5 秒。菜单栏冷创建约 1 秒，而且改成按需创建条目后也没变快。
- **原因**：Qt 6.12 的 Windows DirectWrite 字体库分两步加载。第一次用字体时枚举全部字体族名，本机约 0.3 秒。字体请求列了不止一个字体（`QFont::setFamilies`，应用的默认界面字体就是 “Segoe UI, Microsoft YaHei, sans-serif”）时，`QFontDatabasePrivate::loadEngine` 会立刻算后备字体表；`QPlatformFontDatabase::fallbacksForFamily` 对数据库里每个字体族调用 `ensurePopulated()`，本机 720 个字体族，约 0.9 秒。单个字体时这一步推迟到第一次遇到缺字，中文界面一般很快就会遇到；系统默认的“微软雅黑 UI”自带中英文，要等到遇见 ✓ 这类符号才触发。耗时与装的字体族数量成正比，每个进程只付一次，每个字体族约 1.2 毫秒。
- **做法**：启动慢、第一次量字慢时，先单独计时 `QFontMetrics` 的第一次调用，不要先怀疑 QML 或控件数量。界面字体变化时由 `prefillFontFallbacks` 预先填好 Qt 的后备字体表，见 [ADR 0014](../../adr/0014-prefill-font-fallbacks.md)。Qt 会以表里的字体为键再查一次表（例如经后备找到 Segoe UI Emoji 后，以它为键再查），所以只填界面字体自己的键不够。新增其他多字体列表（例如以后的编辑器字体）时，也要为它预填。
- **验证**：`font-fallback` 检查各类文字都找到字形、第一次排版后仍有字体族没有加载；去掉预填时它失败（721 个字体族全部加载）。数字见 [归因记录](../verification-log/2026-11.md#quick-启动和顶部远距切换的耗时归因2026-11-07) 和 [预填记录](../verification-log/2026-11.md#windows-界面字体的后备字体表预填2026-11-07)。
- **出处**：2026-11-07，Claude 排查 10.5 后续第 4 项的冷创建耗时，同日按用户要求改成预填。

## DPI

### 最大化时屏幕最后一个物理像素落在所有子控件之外

- **现象**：窗口最大化后，鼠标顶到屏幕右上角点关闭按钮没有反应，左上角正常。200% 的显示器和 150% 的笔记本屏幕（1920×1200，位于主屏左侧）都出现过。
- **原因**：客户区最后一列物理像素换算成逻辑坐标时会超过最后一个整数像素：200% 时 3839 → 1919.5，150% 时 1919 → 1279.33。只要超过“宽度 − 1”，哪怕只多 0.33，Qt 就找不到子控件，把移动和按下事件交给窗口本身，按钮收不到。`QWidget::childAt(QPoint)` 用取整后的点仍会返回按钮，所以用它检查不出问题。最左、最上的像素是 0，不受影响，所以只有右边和下边出问题。按钮由系统原生命中（`HTCLOSE`）时不经过这一步，改成 Qt 处理后才暴露。
- **做法**：窗口最大化或全屏时，在平台层（`window_frame.cpp` 的 `keepEdgePointerInside`）把客户区鼠标消息的坐标向内收，直到换算后不超过最后一个整数逻辑像素。滚轮消息带的是屏幕坐标，不处理。第一版只在“舍入后落到窗口外”时才收，200% 下有效，150% 下 1279.33 舍入后仍在窗口内，于是没有收，问题依旧。
- **验证**：`CaptionStripTest::expandedCaptionControlsReachEveryScreenCorner` 和 `maximizedCaptionControlsOwnTheActualScreenEdge` 向窗口发送 `WM_LBUTTONDOWN` / `WM_LBUTTONUP`，由 Qt 自己换算物理坐标。ctest 条目 `window-system.caption-strip-scaled` 设置 `QT_SCALE_FACTOR=0.75`，在 200% 的显示器上按 1.5 倍率再跑一遍这两组测试；第一版修复在这个条目下失败 16 条，现在通过。用 `QT_SCALE_FACTOR` 可以在一台机器上模拟其他缩放比例的换算，但模拟不了 Windows 本身的 DPI 和多屏布局。
- **排查**：`tools/diagnostics/window-frame-probe.ps1` 只读地列出窗口、客户区、工作区、DPI，以及四个角像素的命中结果和像素下面实际是哪个窗口，可以在别的机器上运行后对比。
- **出处**：2026-10-20。

### 没有声明 DPI 感知的工具拿到的是虚拟化坐标

- **现象**：用 PowerShell 读到的窗口坐标是实际值的一半（200% 缩放时）。
- **原因**：`pwsh.exe` 没有声明 DPI 感知，Windows 对它返回按 96 DPI 虚拟化后的坐标。
- **做法**：在 PowerShell 里比较坐标时，先确认对方是否感知 DPI；需要物理坐标时，在测试进程内用 Win32 API 读取，或在脚本里调用 `SetThreadDpiAwarenessContext`。不要按主屏 DPR 统一换算所有屏幕。

## 窗口句柄

### `Process.MainWindowHandle` 可能是工具提示窗口

- **做法**：按窗口类名（Qt 6.12 为 `Qt6120QWindowIcon`）和可见性枚举进程的顶层窗口，不依赖 `MainWindowHandle`。

### 前台锁会阻止测试窗口抢到前台

- **现象**：测试调用 `activateWindow()` 后窗口仍不是前台窗口，依赖前台的断言失败，或者真实按键落到别的程序上。
- **原因**：Windows 只允许满足条件的进程设置前台窗口（最近接收过输入等）。
- **做法**：依赖前台的测试先等 `QTest::qWaitForWindowActive`，再在发送真实输入前确认前台窗口属于本进程，见 [桌面测试](desktop-testing.md#真实输入只能发给本进程的窗口)。

### 系统移动循环交还鼠标后，再按实际光标位置更新一次

- **现象**：Release 下拖出的标签窗口拖到别的标签栏上、再移开时，窗口一直隐藏，没有回到系统移动；Debug 下不出现。
- **原因**：标签拖到标签栏上时，拖动结束系统的移动循环，在 `WM_EXITSIZEMOVE` 之后排队调 `setMouseGrabEnabled(true)` 拿回鼠标。诊断确认：失败时，拿回鼠标之后测试发出的那一次移动没有变成任何窗口的鼠标事件，测试只发一次移动，所以一直等不到。为什么丢失没有查明，推测与捕获换手的时机有关：加一行诊断输出改变时序后就不再复现。“拿回时循环还占着捕获”这个推测用 `GetCapture()` 查过，排除了。
- **做法**：拿回鼠标后除了立即按 `QCursor::pos()` 更新，再排队按光标位置更新一次，补上换手期间漏掉的移动。
- **验证**：`QuickNativeDragTest::carriedWindowsMoveInTheSystemLoopAndDropIntoStrips`，修之前 Release 下连续 3 次失败，修之后连续 5 次通过。
- **出处**：2026-12-05，10.6 收尾的全量测试，见 [记录](../verification-log/2026-11.md#全量测试和它查出的三个问题2026-12-05)。
