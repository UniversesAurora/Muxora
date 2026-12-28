# GlassUi

照最新版 macOS 复刻的 Liquid Glass 材质和控件，QML 模块名 `GlassUi`。只依赖 Qt Quick，可以独立构建。

链接 `GlassUi::GlassUi`，在加载第一个组件之前调用一次 `glass_ui::registerModule()`，QML 里就能 `import GlassUi`。`GlassGallery` 把每种材质和控件都摆出来，`--save <文件>` 存一张图就退出。

## 玻璃

```qml
GlassBackdrop {              // 玻璃后面的内容放在这里
    id: page
    anchors.fill: parent
    Image { … }
}
Glass {                      // 玻璃放在它外面、上面
    backdrop: page
    width: 120; height: 36   // 默认是胶囊形，radius 指定圆角
    pressed: area.pressed    // 按下时放大、被拉动、指针下发光
    pressPoint: Qt.point(area.mouseX, area.mouseY)
}
```

- `material` 选材质，名字和用途见 [`GlassMaterial`](src/material/glass_recipe.hpp)。`opaqueness` 对应系统设置里 Liquid Glass 的滑杆，0 最透。`tint` 给玻璃本身上色，`formed` 从 0 到 1 让玻璃从背景里长出来。
- `GlassBackdrop` 可以套着用：里面放玻璃，外面再放一层，就是玻璃叠玻璃。
- 靠近时要融到一起的几块玻璃设同一个 `group: GlassGroup`，由它一次画出来，`softness` 是融合的程度：它们合起来的轮廓模糊多宽，不设就只是并在一起。最多 8 块，再多的不进组，自己画自己的。
- 背景里没画东西的地方，玻璃是半透明的一层，照样看得见更后面的内容。给了 `ground` 就把那里当成这种颜色。按住的开关和滑块要用它盖住原来的轨道，颜色取自它们所在的 `Surface.color`；`Card` 已经设好，自己做的有底色的容器也要设。
- 窗口本身是一块玻璃、要透出后面的桌面和别的窗口时，窗口背景设成透明，用 `WindowBackdrop` 当 `backdrop`。它的 `available` 说明系统能不能做到（要 Windows 11 24H2），`ready` 之前先别显示内容，`missing` 时没有取到画面，玻璃画不出来，要换成普通底色。没给 `backdrop` 的 `Menu` 和 `ComboBox` 自己就这样做，在单独的窗口里弹出，系统做不到时用普通底色。
- 玻璃和它的背景必须在同一个窗口里，中间不能隔着 `layer.enabled`：隔着就找不到玻璃在背景的哪个位置。

## 滚到栏下面的内容

`Toolbar` 里放不下的 `ToolButton` 自动收进“»”菜单，菜单里的名字取自 `tip`；要最后才收的设 `essential`。这些按钮自己不设 `visible`，不该出现时设 `wanted: false`。

`Toolbar` 的 `view` 指定紧接在它下面的滚动视图，滚出顶边的内容就在栏下面变模糊、变淡。视图不能自己裁剪（`clip`），列表还要把 `displayMarginBeginning` 设成栏的高度，那里才有行。`Table` 只要设 `bar`，表头也一起算进去。栏要自己画时用 `ScrollEdge`。

## 控件

| 类别 | 控件 |
| --- | --- |
| 图标 | `Symbol`、`SymbolTile` |
| 按钮 | `Button`、`ToolGroup` 里的 `ToolButton`、`Disclosure` |
| 窗口 | `WindowButtons`：关闭、最小化、最大化的红黄绿按钮 |
| 选择 | `CheckBox`、`RadioButton`、`Switch`、`SegmentedControl`、`ComboBox` |
| 数值和进度 | `Slider`、`SpinBox`、`NumberField`、`ProgressBar`、`BusyIndicator` |
| 文字 | `Label`、`TextField`、`SearchField`、`TextArea` |
| 标签 | `TabBar`、`TabSheet`（竖在一侧的面板，收起后鼠标移上去会展开） |
| 列表和布局 | `Table` 和 `TableColumn`、`ItemGrid` 和 `ItemGridCell`、`ItemDelegate`、`ScrollBar`、`ScrollEdge`、`Card` 和 `CardRow`、`RoundRect` |
| 弹出 | `Menu`、`MenuItem`、`MenuSeparator`、从玻璃按钮或整组按钮里展开的 `DropMenu` 和它的 `DropMenuItem`、`DropSubmenu`、顶上成排的图标 `DropTiles`、`Popover`、`ToolTip`、`Alert`、`Sheet`；自己开窗口的对话框用它们的里面 `AlertBody` 和 `SheetPanel` |

大多数是 Qt Quick Templates 的子类，属性和信号照旧，另外加了：

- `controlSize`：`GlassTheme.Mini`、`Small`、`Regular`、`Large`，和 macOS 的四档对应。
- `backdrop`：给了就是这块背景上的玻璃。不给时，按钮和气泡是普通的底色，菜单在单独的窗口里弹出。
- `Alert` 的 `attached`：只和所在窗口有关的提问设成 `true`，它像 `Sheet` 一样出现在窗口正中，窗口变淡；不设就是关系到整个程序的那种，直接弹出来。
- `Slider` 总是边拖边改 `value`，正按着时 `held` 为真；`Switch` 松开才改 `checked`。模板的 `live`、`snapMode`、`pressed` 和 `position` 在用鼠标拖动时不起作用。
- 列表的模型继承 [`ListModel`](include/glass_ui/list_model.hpp)，内容变了就把新的一整份交给 `update`：它只增删变了的行，视图留在原处，选中的行也还在。排序变了的行对视图来说是另一行，所以按内容记住选中项的页面在 `updated` 里重新找一次。
- `Table` 自己只管选中一行（`currentIndex`）。能选多行的由模型保管：`selectedRole` 写模型里哪个角色表示选中，再按 `selectionRequested` 去改。排序、按字母查找（`findsTyped`）、拖出去（`draggable`）也是这样，表格只告诉用户要什么。
- `TabBar` 不改模型，只说用户要什么：选中（`chosen`）、关闭、取消置顶、右键菜单、拖到哪里（`dropped`）、拖出去（`detached`），由程序去改。模型要有 `tabId`、`pinned`、`title`、`symbol` 四个角色，置顶的排在前面。它的高度（`implicitHeight`）随标签一起变化，下面的内容绑在上面就一起动。
- `highlighted` 的按钮是回车会按下的那个，`destructive` 表示会删东西。

按钮、工具按钮和菜单项的 `icon.name`（也可以来自 `Action`）写图标的名字，按含义起，都在 [`SymbolSet`](src/controls/SymbolSet.qml) 里。图标是随模块带的 Phosphor 字体，和 SF Symbols 最像，一样有线条、实心和双色几套；要加图标就在那里加一行，编码从它的 [图标页](https://phosphoricons.com) 查。

深浅色、强调色、字体、玻璃的透明度和减弱动态效果都在单例 `GlassTheme` 里设一次，所有控件跟着变；从 C++ 用 `glass_ui::setLook()` 设。字体（`baseFont`）只管用哪种字，大小和所有尺寸一样乘上 `GlassTheme.unit`。

控件自己的文字（文本菜单、搜索框）有中英文翻译，把 `glass_ui::translationCatalog()` 交给 `QTranslator` 装上。

圆角矩形都用 `RoundRect`（`ToolTip` 除外，系统画它时用的就是普通圆角），不用 `Rectangle` 的 `radius`：苹果的圆角从直边很早就开始慢慢弯，`Rectangle` 是直边直接接四分之一圆，看得出接口。`RoundRect` 和玻璃用的是同一条曲线（[`shape.glsl`](src/render/shape.glsl)），边不够长时变成正圆，所以胶囊和圆也用它。

用户的操作不会解除程序给 `value`、`currentIndex` 写的绑定，设置改了控件会继续跟着变。新控件里改这类属性时用 `ControlValue.set()`，不要在 QML 里直接赋值。

## 怎么画

背景只在有看得见的玻璃用它时才画进纹理。`BackdropTexture` 从它做出一串越来越模糊、每级缩小一半的纹理，同一个背景上的玻璃共用；背景没变就不重做。模糊多少就读哪一级，所以大半径的模糊和小的一样快，这也是 macOS 的做法，模糊核用的就是它的。

一个 `Glass` 或 `GlassGroup` 是一个四边形，形状、折射、模糊、调色、边光、阴影和按下的光都在 [`glass.frag`](src/render/glass.frag) 里一次算完，用到边缘的距离来算，和缩放无关。设了 `softness` 的 `GlassGroup` 先由 [`field.frag`](src/render/field.frag) 把合起来的轮廓（到边缘的距离和方向）画成一张模糊的纹理，玻璃再照它画。`DropMenu` 展开和收回时，菜单里的文字和按钮上的图标也照同一张纹理在 [`drops.frag`](src/render/drops.frag) 里弯曲和裁切，所以像隔着一滴水看过去；各部分怎么动在 [`MenuMotion`](src/motion/menu_motion.hpp)，它的子菜单怎么动在 [`SubmenuMotion`](src/motion/submenu_motion.hpp)，被按住拉动时怎么变形在 [`PressMotion`](src/motion/press_motion.hpp)。玻璃在背景的什么位置，是准备每一帧时从场景图的变换里算的，滚动和动画时不会慢一帧。

窗口后面的画面由 [`ScreenCapture`](src/platform/screen_capture.hpp) 抓取整个显示器，排除玻璃所在的窗口和比它后打开的玻璃窗口。画面一直留在显卡里，只有玻璃后面那一块真的变了才重画；窗口隐藏时停止抓取。

各材质的参数由 `glassRecipe()` 按玻璃的短边、深浅色和透明度算出，数值是 macOS 27 交给自己渲染器的那些。动画是弹簧的解析解，结果和帧率无关。
