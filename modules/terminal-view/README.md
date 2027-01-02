# TerminalView

终端显示：一个 `QQuickItem`，画出 `SharedTerminal` 的内容，把键盘、输入法、鼠标和滚轮交给它。依赖 Qt Quick 和 [TerminalCore](../terminal-core/README.md)，不知道输出从哪来，也不碰剪贴板和菜单。

链接 `TerminalView::View`，创建 `TerminalView`，用 `setTerminal()` 换上要显示的终端。可执行文件要用 `terminal_core_deploy(<目标>)` 带上终端核心的 DLL。

- 列数和行数由控件大小决定。变了之后终端已经是新大小，`gridSizeChanged` 用来通知另一头的程序。
- 鼠标先给要用它的程序，按住 Shift 时留给选择文字。两边都不用的点击从 `clicked` 给出，由宿主决定粘贴还是开菜单。滚轮、键盘和指针的习惯由 `setInputOptions()` 给出。
- Ctrl+单击链接时给出 `linkActivated`，地址原样来自程序，怎么打开由宿主决定。
- `setCompanions()` 给出别的终端，键盘和输入法的输入也交给它们，各按自己的方式编码。
- 自己不画滚动条。看到哪一段、是不是在末尾由属性给出，`scrollTo()` 滚过去，宿主据此放自己的滚动条。
- 光标的样子、闪烁和移动由 `setCursorOptions()` 决定。动画只改光标那几个节点，不重画文字；停下来后不再要新的一帧。系统要不要动画由宿主判断。
- `setMinimumContrast()` 让文字和背后的颜色至少差那么多，在 `shownColors()` 里和反色、变暗一起算。
- 控件隐藏后不取画面、不留节点，终端继续接收输出。

## 怎么画

[自己画字形](../../docs/decisions.md#终端自己画字形)：每个窗口一张字形图集（`GlyphAtlas`），字符第一次出现时用 Qt 画进去，画满了就换一张新的，没有重画的终端继续用旧的；背景、下划线和光标也从图集里取一个纯色像素，所以整个终端只用一种材质。制表符、方块、盲文和 Powerline 符号不用字体里的，按格子大小自己画（`box_glyphs`），行高改变后仍然接得上；`setGlyphOptions()` 可以改回用字体里的，也用来打开连字和选抗锯齿方式。连字由 `RowBuilder` 找出一行里样子相同的连续字符一起排版，和单独排版不同的字形才当成连字画，结果按“字体 × 文字”缓存。ClearType 的每个像素有三个覆盖率，片段着色器用双源混合和下面的背景合成。每行一个节点，行没变就只移动。位置都落在物理像素上，字形不经过缩放。

图片是 Qt 的图片节点，分三层夹在底色和文字之间；同一张图只有一张纹理。只有图片夹在文字和底色之间时，每行才拆成底色和文字两个节点。`decodeImage()` 交给终端核心解码 PNG 和其他图片文件。

量速度用 [`tools/bench.ps1 -Terminal`](../../docs/development.md#测量性能)。
