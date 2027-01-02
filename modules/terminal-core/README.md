# TerminalCore

终端核心：接收程序输出，维护屏幕和历史，把按键、鼠标、粘贴编码成程序要的字节。只依赖 Qt Core，不知道字节从哪来（ConPTY、SSH），也不管怎么画。

链接 `TerminalCore::Core`，创建 `Terminal`，用 `Events` 接收它要告诉宿主的事。发给程序的字节，包括输入和对查询的应答，都从 `Events::output` 按顺序给出，宿主只需要一条发送队列。

- 同一时刻只能有一个线程使用一个 `Terminal`。`frame()` 返回的 `Frame` 是值，可以交给别的线程画。
- 没变的行在前后两个 `Frame` 里是同一个对象，滚动之后也是，显示一方按指针判断哪些行要重画。
- 程序用同步输出（mode 2026）憋着画面时，`frame()` 停在上一个完整画面，最多一秒。
- 按键默认用传统编码，和 xterm 一致；程序协商了 Kitty 键盘协议、`modifyOtherKeys` 或 Windows 控制台的按键记录后才用新的。Windows 把 `AltGr` 报成 `Ctrl+Alt`，能打出字符时当作 `AltGr`；`KeyInput::isCtrlAlt` 说明按的就是这两个键。
- `setListener()` 给出程序写的原始字节，以及一行行写完的文字（光标离开那一行才算写完），日志和按内容触发的功能用它。不用时没有开销。
- Shell 输出语义提示符（`OSC 133`）时，`commandLine()` 按需从屏幕读出正在输入的命令行和起点；没有集成时可按手动方式读出光标所在行左侧的文字，`cursorRowLine()` 读出当前行的左侧文字，`localEcho()` 报告 ANSI 本地回显模式。
- `SharedTerminal` 在内容不再变化后把看不见的历史分小步压缩，读到时自动还原；它所在的线程要有事件循环。直接用 `Terminal` 的，自己在空闲时调用 `compressHistory()`。
- 图片（Kitty、Sixel 和 iTerm2 图片协议）只在 `Options::imageBytes` 不为零时接收，否则忽略并告诉程序不支持；要解码 PNG 和其他图片文件，先用 `setImageDecoder()` 给出解码函数。像素不变时前后两个 `Frame` 里是同一个 `Image`。
- 剪贴板只能写不能读，写之前问宿主；不回报标题，防止程序借它伪造输入。

协议解析用 [libghostty-vt](../../docs/decisions.md#终端核心用-libghostty-vt)，它的类型只出现在 `src/` 里。
