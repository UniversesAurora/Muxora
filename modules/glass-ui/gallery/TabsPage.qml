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
    readonly property bool upright: look >= 4
    readonly property bool floating: look === 4
    property bool narrow: false
    property real sideWidth: narrow ? 58 : 220
    Behavior on sideWidth { NumberAnimation { duration: 260; easing.type: Easing.OutCubic } }
    readonly property real barHeight: 52
    property real tabsTop: upright || look === 1 ? barHeight
        : barHeight + (look === 2 && tabSet.pinned.count > 0 ? 34 : 0) + under.height + 8
    Behavior on tabsTop { NumberAnimation { duration: 240; easing.type: Easing.OutCubic } }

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
        // The terminal, which goes on below a floating side bar.
        RoundRect {
            x: root.floating ? 0 : root.upright ? root.sideWidth + 1 : 8
            y: root.tabsTop
            width: parent.width - x - (root.upright ? 0 : 8)
            height: parent.height - y - (root.upright ? 0 : 8)
            radius: root.upright ? 0 : 12
            color: GlassTheme.dark ? "#16171a" : "#ffffff"
            borderWidth: 1
            borderColor: GlassTheme.ink(0.08)
            Text {
                x: (root.floating ? root.sideWidth + 16 : 0) + 14
                y: 12
                font.family: "Cascadia Mono"
                font.pixelSize: 13
                lineHeight: 1.25
                color: GlassTheme.dark ? "#d4d6da" : "#2a2c30"
                text: "$ git status\nOn branch main\nYour branch is up to date with 'origin/main'.\n\nnothing to commit, working tree clean\n$ cmake --build out/build\n[182/182] Linking CXX executable muxora.exe\n$ ls src\napp  completion  devices  editor  platform  sessions  ssh  terminal\n$ _"
            }
        }
    }

    // The title bar, after Safari: groups at both sides and the field between.
    ToolGroup {
        id: leading
        x: 10
        y: 8
        backdrop: scenery
        ToolButton { icon.name: "sidebar"; tip: "侧栏"; onClicked: root.narrow = !root.narrow }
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
        visible: root.look !== 1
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

    // 1: In the row of the title bar.
    Item {
        visible: root.look === 1
        x: splits.x + splits.width + 12
        y: 12
        width: trailing.x - x - 12
        height: 28
        TabTrough { width: parent.width - 34; tabs: tabSet; leastWidth: 92 }
        TabPlus { tabs: tabSet; window: root.backdrop; backdrop: scenery; openAtOnce: root.open === "drop"; x: parent.width - 28; visible: root.look === 1 }
    }
    // 2: The pinned ones in a row of their own.
    TabTrough {
        id: pinnedRow
        visible: root.look === 2 && tabSet.pinned.count > 0
        x: 8
        y: root.barHeight
        width: Math.min(implicitWidth, parent.width - 16)
        tabs: tabSet
        openShown: false
        natural: true
    }
    // 0, 2, 3: Below the title bar.
    Item {
        id: under
        visible: !root.upright && root.look !== 1
        x: 8
        y: root.barHeight + (pinnedRow.visible ? 34 : 0)
        width: parent.width - 16
        height: trough.height
        TabTrough {
            id: trough
            width: parent.width - 34
            height: implicitHeight
            tabs: tabSet
            pinnedShown: root.look !== 2
            wrapped: root.look === 3
            leastWidth: root.look === 3 ? 190 : 120
            Behavior on height { NumberAnimation { duration: 240; easing.type: Easing.OutCubic } }
        }
        TabPlus { tabs: tabSet; window: root.backdrop; backdrop: scenery; openAtOnce: root.open === "drop"; x: parent.width - 28; visible: under.visible }
    }
    // 4 and 5: At the side, as a sheet of glass or as a part of the window.
    Glass {
        id: sheet
        visible: root.floating
        x: 8
        y: root.barHeight + 8
        width: root.sideWidth
        height: parent.height - y - 8
        backdrop: scenery
        material: GlassMaterial.Sidebar
        radius: 18
        dark: GlassTheme.dark
        opaqueness: GlassTheme.opaqueness
    }
    TabSide {
        id: side
        visible: root.upright
        x: root.floating ? sheet.x : 0
        y: root.floating ? sheet.y : root.barHeight
        width: root.sideWidth
        height: parent.height - y - (root.floating ? 8 : 0)
        narrow: root.narrow
        tabs: tabSet
        TabPlus { tabs: tabSet; window: root.backdrop; backdrop: scenery; openAtOnce: root.open === "drop";
            x: 14
            y: side.height - 40
            visible: root.upright
            alignRight: false
        }
    }
}
