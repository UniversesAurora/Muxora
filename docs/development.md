# 开发环境

## 工具链

需要 PowerShell 7、Python 3.10 以上、Git、Go（最新版即可，最低版本写在 `src/mcp/go.mod`），Visual Studio 2022 的 C++ 桌面开发工作负载，以及 Qt 6.12 的 MSVC 2022 64-bit 套件。Qt 用 Qt Online Installer 装在仓库外，安装时勾选 Qt 6.12 下的 MSVC 2022 64-bit、Additional Libraries 下的 Qt Shader Tools 和 Qt Serial Port，以及 Build Tools 下的 CMake（3.25 以上）和 Ninja：脚本只用 Qt 目录里的 `Tools/CMake_64` 和 `Tools/Ninja`。

新电脑第一次构建时用 `-QtRoot` 指到套件目录，以后不用再写：

```powershell
git config core.hooksPath tools/hooks
$qtKit = "换成 Qt 安装目录/6.12.0/msvc2022_64"
pwsh tools/build.ps1 -Configuration Debug -QtRoot $qtKit -Test -TestLabel "model|widget"
```

`tools/toolchain.ps1` 供各脚本共用。它按 `-QtRoot` 参数、环境变量 `QT_ROOT`、仓库旁的 `../sdk/Qt/<版本>/msvc2022_64`、不提交的 `.local/sdk.json` 的顺序找套件，载入 Visual Studio 环境，核对编译器版本，编译器换了会先清空构建目录。首次配置会下载固定版本的 Lua 源码和 libghostty-vt。找到工具后，脚本把位置写进 `.local/sdk.json`。

libssh 由 vcpkg 按 `vcpkg.json` 编译，装在 `out/vcpkg/`，各构建目录共用。脚本用 Visual Studio 自带的 vcpkg（安装时勾选“vcpkg 包管理器”），设了 `VCPKG_ROOT` 就用那一份。第一次要几分钟，之后只在 `vcpkg.json`、`vcpkg-configuration.json` 或 `third_party/vcpkg-ports/` 改动后重编。

升级 Qt 时与旧版本并行安装，核对 `modules/window-system/tests/support/test_runner_main.cpp` 的初始化是否仍与新版本 `qtest.h` 中 `QTEST_MAIN` 的展开一致，用单独的构建目录验证，通过后再切换。

`.local/` 不提交，新克隆里没有，缺了也能构建和开发。`.local/environment.md` 由助手在每台电脑上自己写，写明本机的 Qt 源码、调试符号、离线文档、编译器、调试器和 `reference/` 里各项目的位置。没有这个文件时到 Qt 根目录下找：`<版本>/Src/`、`Docs/`、`Examples/`，套件的 `bin/*.pdb`；`reference/` 里的同类项目需要时再浅克隆。

## 构建和运行

```powershell
pwsh tools/build.ps1 -Configuration Debug -Run
```

| 参数 | 作用 |
| --- | --- |
| `-Configuration Debug` / `Release` / `Asan` | 构建类型，产物在 `out/build/dev-debug`、`out/build/dev-release`、`out/build/dev-asan`。`Asan` 在读写越界、用了已释放的内存时当场停下并说明在哪，查不出泄漏；怀疑这类问题时，和测试一起跑 |
| `-QtRoot <path>` | 指定 Qt 套件 |
| `-Test`、`-TestLabel <正则>`、`-TestName <正则>` | 构建后跑测试；只跑某一层；只跑某几个套件，见 [测试](testing.md#怎么跑) |
| `-Run`、`-RunArguments <参数>` | 构建后启动并传参数。构建目录里的程序不带 Qt 运行库，要经 `-Run` 启动 |
| `-Package` | 更新本机的预览，见 [部署和打包](#部署和打包) |

程序的启动参数见 [命令行启动](design/settings-and-commands-design.md#71-命令行启动)。试新功能或排查时用 `--state-dir <path>` 指定单独的状态目录：不动用户的布局，也不会把参数交给正在运行的那个程序。

`compile_commands.json` 和 `.pdb` 在构建目录里。

## 部署和打包

```powershell
pwsh tools/build.ps1 -Configuration Release -Package
```

换掉 `out/package/muxora-preview/` 里的程序，那里别的文件不动；程序正在运行时脚本会停下说明。用户在这台电脑前时从这里试用。

```powershell
pwsh tools/package.ps1
```

给另一台电脑用时打成 `out/dist/Muxora.7z`：解压到任何地方，运行 `muxora.exe`，不用另装东西。压缩包和里面的文件夹固定叫 `Muxora`，不带版本号，新的直接覆盖旧的；发布时才用 `-Name` 换成带版本的名字。`-OutputDirectory` 换掉存放的地方，同名的直接覆盖。脚本会把压缩包解开、在没有开发环境的情况下启动一次，不跑测试。

两条命令装的是同一套文件，要带什么写在 `src/app/install.cmake`：CMake 的安装规则、Qt 自带的部署脚本和 CPack，加了运行时要用的文件就改那里。包里没有设置和布局，它们在系统规定的位置（[用户文件](design/settings-and-commands-design.md#83-界面语言)）；只有程序旁边有 `data/` 目录时才改存到那里，那是用户自己建的。

`tools/verify.ps1` 是发布前的完整验证：翻译检查、Debug 和 Release 测试、模块独立构建、安装后的 C++ 和 Lua 外部宿主、部署程序的启动、退出和恢复。`-ReleaseOnly` 省去 Debug。

GitHub Actions 工作流通过 `.github/actions/setup/action.yml` 安装 Qt 6.12 并缓存 vcpkg 二进制包：`.github/workflows/ci.yml` 检查文档与未用文件、构建 Debug 并跑 `model` 和 `widget` 层测试及 `clang-tidy`；`.github/workflows/nightly.yml` 并行跑 `Asan` 的 `model`、`widget` 层和 `tools/verify.ps1 -ReleaseOnly`。触发方式见 [6.6 持续集成](plan/phase-6-engineering.md#66-持续集成)。

## 测量性能

- `pwsh tools/bench.ps1 -Name <名字> -Scenario <场景>`：大量标签下的布局操作，结果在 `out/test-results/bench-<名字>.json`。
- `pwsh tools/bench.ps1 -Frames`：测每种操作的帧率和漏掉的刷新次数：在完整工作区里切换标签、展开多行、拖分栏、拖标签、拉窗口大小、两个窗口同时动。只报数字，不判失败：明显低于刷新率，或比改动前低，就查原因并优化。约一分钟，不占用屏幕和鼠标。屏幕关着时 Windows 不给刷新信号，测不了：脚本会说明没测；加 `-WakeDisplay` 就先点亮屏幕（把指针挪一个像素再挪回来），测完由 Windows 按用户的设置关掉。用户在休息时不加。各场景做什么写在 `quick_workspace_benchmark.cpp` 开头；`-Scene` 只测其中几个；`-Scene carry` 测把浮窗拖进标签栏的耗时，不写它就不测。
  - **什么时候跑**：改了绘制、动画、拖动或布局的热路径之后；一整块界面功能做完、交审查之前；发布之前。功能测试不查帧率，它们通过不说明流畅。
  - **在平常的环境里测**：屏幕亮着、电脑正常使用。屏幕关着时 Windows 不发刷新信号，命令会直接说测不了；记进 [计划](plan.md#进行中)，有条件了补测。
  - **测到哪里**：程序交出新画面的速度，不是屏幕实际显示的时刻。内容是空白项，新增会画东西的内容（例如终端）时要加上对应的场景。
- `pwsh tools/bench.ps1 -Terminal`：终端画一帧要多久（一个大的，和 50 个同时在输出的）、每秒能吃下多少输出、占多少显存，结果在 `out/test-results/bench-terminal.json`。画进纹理，不需要屏幕亮着。同一个程序每次测的数会差几个百分点，单测一次看不出变快还是变慢：把改动前后各编译一份，轮流各跑几次，比中位数，两边的范围重叠就不算有差别。两份测的内容也要一样，基准程序里新打开的功能会算进新版的时间。
- 用 Release，同一台机器，改动前后交替各跑几轮，期间不编译。轮与轮之间的波动比要比较的差别还大时，结果不算数，加轮次或加大负载。
- 看哪一帧慢、慢在哪：`QT_LOGGING_RULES=qt.scenegraph.time.*=true`。先分开记录命令、同步、资源准备和提交间隔，再下结论。

## 排查

- **测试崩溃**：不加 `-o`，把标准输出和标准错误都存到文件，末尾有异常地址和调用栈。
- **程序一启动就崩，加 `-functions` 也没有任何输出**：可能是增量链接写坏了程序，不是代码的问题。删掉构建目录里它的 `.exe` 和 `.ilk` 再构建；还崩才查代码。
- **谁触发了某个事件**：在临时代码里装应用级事件过滤器，遇到目标事件时 `DebugBreak()`，用 `cdb -g -c "k 40; q" <程序> <用例>` 看调用栈。装了 Qt 调试符号时能看到 Qt 内部的函数。
- **悬停、命中或绘制异常，重启才恢复**：先用 `EnumChildWindows` 看有没有出现原生子窗口。正常只有一个顶层窗口。
- **点击没反应**：先看窗口有没有 `WS_DISABLED`，再看 `QGuiApplication::modalWindow()` 和 `GetCapture()`。
- **只能手动复现**：复现一次后，改写成用模块 API 按同样顺序操作的测试，再逐步删掉不必要的步骤。
- **同一套件单独通过、整批失败**：保留整批的原始报告，围绕失败的边界记录状态，不加额外输入。
