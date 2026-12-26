// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// Ways to lay out the tabs and the title bar of the main window of Muxora, to
// choose from. The chosen one goes into its design, and this page away.
Item {
    id: root
    required property BackdropItem backdrop // Of the whole window, for the menu.
    property int look: 0
    property string open: ""
    readonly property bool upright: look === 4
    // What the bar at the top looks like, also while it goes to the side.
    property int above: 0
    onLookChanged: if (!upright) above = look
    Component.onCompleted: if (!upright) above = look
    readonly property bool inTitle: above === 1
    property bool folded: false
    property real sideWidth: 240
    readonly property real barHeight: 52

    // All that a change of the look moves goes as the tabs do.
    component Share: SpringValue { response: 0.344; tolerance: 0.001; enabled: !GlassTheme.reduceMotion }
    Share { id: aside; target: root.upright ? 1 : 0 }
    Share { id: raised; target: root.inTitle ? 1 : 0 }
    function between(from: real, to: real, share: real): real { return from + (to - from) * share }

    TabSet {
        id: tabSet
        onMenuWanted: (tab, pinnedTab) => {
            tabMenu.tab = tab
            tabMenu.pinnedTab = pinnedTab
            tabMenu.popup()
        }
    }
    Menu {
        id: tabMenu
        property int tab: 0
        property bool pinnedTab: false
        MenuItem { text: tabMenu.pinnedTab ? "取消置顶" : "置顶标签"; icon.name: "pin"; onTriggered: tabSet.pin(tabMenu.tab, !tabMenu.pinnedTab) }
        MenuItem { text: "向右拆分"; icon.name: "splitRight" }
        MenuSeparator {}
        MenuItem { text: "关闭"; icon.name: "close"; onTriggered: tabSet.close(tabMenu.tab) }
    }

    GlassBackdrop {
        id: scenery
        anchors.fill: parent
        Rectangle { anchors.fill: parent; color: GlassTheme.dark ? "#26272b" : "#f3f3f4" }
        // The terminal, which goes on below the sheet at the side.
        RoundRect {
            id: terminal
            readonly property real inset: 8 * (1 - aside.value)
            x: inset
            y: root.between(root.between(bar.y + bar.height + 8, root.barHeight, raised.value), root.barHeight, aside.value)
            width: parent.width - 2 * x
            height: parent.height - y - inset
            radius: 1.5 * inset
            color: GlassTheme.dark ? "#16171a" : "#ffffff"
            borderWidth: 1
            borderColor: GlassTheme.ink(0.08)
            Text {
                x: root.between(0, sheet.takenWidth + 16, aside.value) + 14
                y: 12
                font.family: "Cascadia Mono"
                font.pixelSize: 13
                lineHeight: 1.25
                color: GlassTheme.dark ? "#d4d6da" : "#2a2c30"
                text: "$ git status\nOn branch main\nYour branch is up to date with 'origin/main'.\n\nnothing to commit, working tree clean\n$ cmake --build out/build\n[182/182] Linking CXX executable muxora.exe\n$ ls src\napp  completion  devices  editor  platform  sessions  ssh  terminal\n$ _"
            }
        }
        // Below glass as well: the button beside it, and the menu out of that.
        TabBar {
            id: bar
            readonly property real titleX: splits.x + splits.width + 12
            visible: aside.value < 0.999
            opacity: 1 - aside.value
            x: root.between(8, titleX, raised.value)
            y: root.between(root.barHeight, 12, raised.value)
            width: root.between(parent.width - 16, trailing.x - 12 - titleX, raised.value) - 34
            arrangement: root.above === 3 ? TabFlow.Rows : TabFlow.Row
            pinnedApart: root.above === 2
            greatestHeight: root.height * 0.4
            model: tabSet.list
            current: tabSet.current
            onChosen: tab => tabSet.current = tab
            onCloseWanted: tab => tabSet.close(tab)
            onUnpinWanted: tab => tabSet.pin(tab, false)
            onMenuWanted: tab => tabSet.showMenu(tab)
            onDropped: (tab, before, pinned) => tabSet.placeBefore(tab, before, pinned)
            onDetached: (tab, at) => root.detach(tab, bar.mapToGlobal(at))
        }
    }

    // The title bar, after Safari: groups at both sides and the field between.
    ToolGroup {
        id: leading
        x: 10
        y: 8
        backdrop: scenery
        ToolButton { icon.name: "sidebar"; tip: "侧栏"; onClicked: root.folded = !root.folded }
    }
    ToolGroup {
        id: splits
        x: leading.x + leading.width + 8
        y: 8
        backdrop: scenery
        ToolButton { icon.name: "splitRight"; tip: "向右拆分" }
        ToolButton { icon.name: "splitDown"; tip: "向下拆分" }
    }
    Glass {
        id: field
        visible: opacity > 0
        opacity: 1 - raised.value
        x: Math.max(splits.x + splits.width + 12, (parent.width - width) / 2)
        y: 10
        width: Math.min(420, trailing.x - splits.x - splits.width - 24)
        height: 32
        backdrop: scenery
        dark: GlassTheme.dark
        opaqueness: GlassTheme.opaqueness
        Row {
            anchors.centerIn: parent
            spacing: 6
            Symbol { size: 13; name: tabSet.currentTab?.symbol ?? "terminal"; color: GlassTheme.secondaryLabel; anchors.verticalCenter: parent.verticalCenter }
            Text { text: tabSet.currentTab?.title ?? "Muxora"; font.pixelSize: 13; color: GlassTheme.label }
        }
        Symbol { x: field.width - 26; anchors.verticalCenter: parent.verticalCenter; size: 14; name: "search"; color: GlassTheme.secondaryLabel }
    }
    ToolGroup {
        id: trailing
        x: captions.x - width - 12
        y: 8
        backdrop: scenery
        ToolButton { icon.name: "transfers"; tip: "文件传输" }
        ToolButton { icon.name: "settings"; tip: "设置" }
    }
    Row { // The window's own buttons, only drawn.
        id: captions
        anchors.right: parent.right
        y: 0
        Repeater {
            model: ["\ue921", "\ue922", "\ue8bb"]
            Text {
                required property string modelData
                width: 46
                height: root.barHeight
                text: modelData
                font.family: "Segoe Fluent Icons"
                font.pixelSize: 10
                color: GlassTheme.label
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
        }
    }

    // The same glass as the bar has at its end.
    TabPlus {
        id: plus
        tabs: tabSet
        window: root.backdrop
        backdrop: scenery
        openAtOnce: root.open === "drop" && !root.upright
        visible: opacity > 0
        opacity: 1 - aside.value
        x: bar.x + bar.width + 6
        y: bar.y + bar.openTrough.bottom - 28
    }

    TabSheet {
        id: sheet
        visible: aside.value > 0.001
        x: 8 - (1 - aside.value) * (width + 24)
        y: root.barHeight + 8
        height: parent.height - y - 8
        backdrop: scenery
        folded: root.folded
        fullWidth: root.sideWidth
        busy: tabMenu.visible
        onWidthChosen: width => root.sideWidth = width
        bar {
            model: root.upright || sheet.visible ? tabSet.list : null
            current: tabSet.current
            onChosen: tab => tabSet.current = tab
            onCloseWanted: tab => tabSet.close(tab)
            onUnpinWanted: tab => tabSet.pin(tab, false)
            onMenuWanted: tab => tabSet.showMenu(tab)
            onDropped: (tab, before, pinned) => tabSet.placeBefore(tab, before, pinned)
            onDetached: (tab, at) => root.detach(tab, sheet.bar.mapToGlobal(at))
        }
        TabPlus {
            tabs: tabSet
            window: root.backdrop
            backdrop: scenery
            openAtOnce: root.open === "drop" && root.upright
            x: 12
            y: sheet.height - 40
            alignRight: false
        }
    }
    Shortcut { sequences: ["Ctrl+Tab", "Ctrl+PgDown"]; onActivated: tabSet.step(1) }
    Shortcut { sequences: ["Ctrl+Shift+Tab", "Ctrl+PgUp"]; onActivated: tabSet.step(-1) }

    Component {
        id: ownWindow
        Window {
            id: own
            visible: true
            width: 640
            height: 400
            color: GlassTheme.dark ? "#16171a" : "#ffffff"
            onClosing: destroy()
        }
    }
    function detach(tab: int, at: point) {
        const title = tabSet.list.get(tabSet.indexOf(tab)).title
        tabSet.close(tab)
        ownWindow.createObject(null, { title: title, x: at.x - 80, y: at.y + 10 })
    }
}
