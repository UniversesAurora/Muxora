# 测试

测试的目的是让后来的人放心改代码：用户会遇到的错误被改出来时，有用例失败；只换写法、行为没变时，没有用例失败。测试代码同样要维护，不是越多越好。

## 写什么

- 每个用例都能说出它防住了哪种用户会遇到的错误。说不出来就不写。已有的用例按 [删除和重写用例](#删除和重写用例) 处理。
- 检查能观察到的结果和设计写明的不变量：哪个标签活动、内容在哪一组、顺序、能不能点到、有没有丢内容。不检查私有成员、调用次数、中间状态和第几次重绘。
- 预期来自需求、协议或设计，不照抄实现里的公式和常量。
- 不写静态外观测试（尺寸、间距、颜色、圆角、阴影、字体像素、截图相等），外观由用户试用判断。几何只用于功能：不越界、不挡住点击、放下后进入正确的组。
- 不为测试写测试，不为用例在产品代码里加分支。夹具有两个以上套件用时才抽成公共的。

## 放在哪一层

放在能发现问题的最低一层，上一层只检查接线，不重复组合。

| CTest 标签 | 测什么 | 数量 |
| --- | --- | --- |
| `model` | 布局计算、模型操作、命中、状态机、解析。不创建界面对象 | 最多，组合和边界都放这里 |
| `widget` | 事件、命令和设置接到了实际界面对象上。不显示窗口，可以并行 | 每条接线几个代表情况 |
| `desktop` | 真实输入、原生窗口、捕获、输入法、DPI、需要显示窗口的场景图。独占桌面，逐个运行 | 最少 |

- 复杂逻辑先抽成纯函数或模型，再测。状态维度多时用数据表覆盖两两组合，加上边界（空、一个、刚好放下、超出一个像素、极长），再用有界的随机操作序列检查不变量，失败时输出种子和操作。
- 一个套件只带一个标签。显示窗口、发鼠标事件或调用 Win32 的是 `desktop`。并行时失败、单独跑通过，说明标签分错了。
- 一个测试源码对应一个功能，约 800 行以上按子功能拆。用例名写行为，例如 `dropIntoStickySection_makesWholeBlockSticky`。

## 修缺陷

先写能复现的用例，确认它在旧代码上失败，再修。用例按行为命名，最好是现有数据表里的一行。写不出能稳定复现的，在提交说明里写明凭什么判断修好了。

## 失败了怎么办

- 找到原因再改。不删用例、不删断言、不改预期、不放宽阈值、不减少负载、不靠重跑碰运气。
- 确实是用例写错了才改用例，依据必须来自需求或协议，不能来自现在的实现；写进提交说明。
- 确有理由要降低性能目标、减少覆盖或放宽发布要求时，可以改，但不能用来让失败的检查通过。理由写进提交说明，并在汇报里告诉用户。
- 分清是不是这次改坏的：在没有改动的版本上用同样的环境跑同一套件。
- 第一次失败的结果留着，不被重跑覆盖。偶发失败没查明的，记进 [计划](plan.md#已知问题)。

## 删除和重写用例

行为已经按设计取消、同层或更低层已有同等用例、检查的是实现细节、只检查静态外观，满足一条就可以删，单独提交，说明里写依据和由谁覆盖。看不出用途的先查设计、`git blame` 和提交说明，还不清楚就保留。正在失败的用例不能用这个办法处理。

## 怎么跑

平时跑相关套件。**全量测试要用户单独授权**；没有实质代码变化时沿用上一次的结果。

```powershell
pwsh tools/build.ps1 -Configuration Debug -Test -TestLabel "model|widget"                                        # 不占用桌面
pwsh tools/tests/quiet-desktop.ps1 -Elevate pwsh tools/build.ps1 -Configuration Release -Test -TestLabel desktop  # 桌面层，属于大回归
pwsh tools/tests/quiet-desktop.ps1 -Elevate pwsh tools/verify.ps1                                                 # 发布前的完整验证
pwsh tools/test-summary.ps1 -BuildDirectory out/build/dev-release -Output out/test-results/summary.json          # 统计用例数
```

只跑几个套件时直接用 CTest：

```powershell
. ./tools/toolchain.ps1; $tc = Enter-Toolchain (Resolve-QtKit "" (Get-Location).Path); try { & $tc.Ctest --test-dir out/build/dev-debug -R "tab-layout|pinned-layout" -LE desktop --no-tests=error --output-on-failure } finally { Exit-Toolchain $tc }
```

- `desktop` 套件一律经 `quiet-desktop.ps1 -Elevate` 整批运行：它收起已打开的窗口，等测试和子进程全部结束后恢复，全程保持屏幕亮着。脚本自己的选项写在被测命令前面。恢复失败时用 `-Restore`。
- 真实输入只经 `modules/window-system/tests/native_input.hpp` 发送，它会先确认目标窗口属于测试进程。
- 等待具体的状态或事件，不用固定时长。动画默认关闭，专门测动画的用例除外。
- 各套件的 `TIMEOUT` 只防挂死，默认 60 秒；Debug 下较慢的套件在 `modules/window-system/tests/CMakeLists.txt` 里单独放宽。要调整先实测。
- 改了界面文字后跑 `python tools/check-translations.py`。翻译目录只由 lupdate 目标生成，人只改译文；不是界面文字的候选写进 `tools/translation-exemptions.json`。

## 结果和证据

结论写在提交说明里：跑了哪些套件、哪个配置、几个通过、失败的原因。一个数字只对应一次运行和一个代码版本。`out/test-results/` 里的文件会被覆盖，只是工作文件。
