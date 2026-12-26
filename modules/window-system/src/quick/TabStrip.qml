// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Effects
import GlassUi
import WindowSystem.Internal

// The tabs of a group above or below its page, or in the title bar, and the
// buttons at their end.
Item {
    id: root
    required property GroupItem group
    readonly property groupLook look: group.look
    readonly property alias bar: bar

    // Of several rows only one may be shown, until the others are opened.
    readonly property bool folds: look.rows && !look.allRows
    property bool open: false
    property bool openedByWheel: false
    onFoldsChanged: open = false
    onCrowdedChanged: if (!crowded) open = false
    function show(all: bool, byWheel: bool) { openedByWheel = byWheel; open = all }
    // Tabs that are dragged can go into every row.
    readonly property bool allShown: open || (folds && bar.dragging)
    readonly property bool lies: folds && (look.overContent || !open)
    // What it takes from the page, right now and when nothing moves any more.
    readonly property real takenHeight: lies ? foldedHeight : bar.implicitHeight
    readonly property real restHeight: lies ? foldedHeight : bar.flow.restHeight
    property real foldedHeight: 28 * GlassTheme.unit
    Binding on foldedHeight { when: !root.allShown; value: bar.flow.restHeight; restoreMode: Binding.RestoreNone }
    implicitHeight: takenHeight
    // Of the bar, also where it lies over the page, for what is dragged there.
    readonly property Item area: area
    Item {
        id: area
        y: root.look.atEnd ? root.height - height : 0
        width: root.width
        height: bar.implicitHeight
    }

    readonly property real gap: 6 * GlassTheme.unit
    // In a narrow panel at a side the tabs come before the buttons, what those
    // do is in the menus as well.
    readonly property bool roomForPlus: width >= 140 * GlassTheme.unit
    readonly property bool roomForPanel: width >= 200 * GlassTheme.unit
    // The button for the tabs that are not in sight takes room itself, so
    // whether it is needed must not depend on that.
    readonly property bool crowded: bar.flow.neededWidth > width - endWidth
    readonly property bool more: crowded && (folds || !look.rows)
    readonly property real endWidth: (name.visible ? name.width + gap : 0) + (panel.visible ? panel.width + gap : 0)
        + (plus.visible ? plus.width + gap : 0)

    // Over the page the rows need a ground of their own.
    Item {
        id: sheet
        anchors.fill: area
        anchors.margins: -root.gap
        visible: root.lies && bar.implicitHeight > root.foldedHeight + 0.5
        RectangularShadow {
            anchors.fill: parent
            radius: ground.radius
            blur: 24 * GlassTheme.unit
            offset.y: 6 * GlassTheme.unit
            color: Qt.rgba(0, 0, 0, GlassTheme.dark ? 0.45 : 0.2)
        }
        RoundRect {
            id: ground
            anchors.fill: parent
            radius: 18 * GlassTheme.unit
            color: root.look.ground
            borderWidth: 1
            borderColor: GlassTheme.ink(0.08)
        }
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons }
    }

    TabBar {
        id: bar
        y: area.y
        width: Math.max(0, root.width - root.endWidth - (hidden.visible ? hidden.width + root.gap : 0))
        arrangement: root.look.rows && (root.look.allRows || root.allShown) ? TabFlow.Rows : TabFlow.Row
        pinnedApart: root.look.pinnedApart
        leastWidth: root.look.leastWidth * GlassTheme.unit
        greatestPinnedWidth: root.look.greatestPinnedWidth * GlassTheme.unit
        greatestHeight: root.group.height * (root.lies ? 0.5 : 0.4)
        wheelScrolls: !(root.folds && root.look.wheelOpens) || (root.open && flow.range > 0)
        strong: root.look.strong
        model: root.group.tabs
        current: root.group.current
        onCurrentChanged: if (root.lies) root.open = false
    }
    TabAnswers { group: root.group; bar: bar }

    GlassBackdrop {
        id: below
        anchors.fill: end
        Rectangle { anchors.fill: parent; color: root.look.ground }
    }
    Row {
        id: end
        anchors.right: parent.right
        y: bar.y + bar.openTrough.y + bar.openTrough.height - height
        spacing: root.gap
        Text {
            id: name
            objectName: "TabGroupName"
            visible: root.look.name !== ""
            height: 28 * GlassTheme.unit
            width: Math.min(Math.ceil(implicitWidth), 160 * GlassTheme.unit, root.width / 4)
            verticalAlignment: Text.AlignVCenter
            text: root.look.name
            textFormat: Text.PlainText
            elide: Text.ElideRight
            color: GlassTheme.secondaryLabel
            font: {
                const font = ControlFont.sized(GlassTheme.baseFont, 12 * GlassTheme.unit)
                font.weight = Font.Medium
                return font
            }
        }
        ToolGroup {
            id: panel
            visible: root.look.panel && root.roomForPanel
            buttonHeight: 28 * GlassTheme.unit
            backdrop: below
            GroupButton { owner: root.group; asks: GroupItem.UnpinCurrent; icon.name: "unpin"; tip: qsTranslate("WindowSystem", "Unpin current tab") }
            GroupButton { owner: root.group; asks: GroupItem.UnpinAll; icon.name: "sidebar"; tip: qsTranslate("WindowSystem", "Unpin all sidebar tabs") }
        }
        ToolGroup {
            id: hidden
            visible: root.more
            buttonHeight: 28 * GlassTheme.unit
            backdrop: below
            GroupButton {
                objectName: root.look.rows ? "TabRowsButton" : "TabListButton"
                owner: root.group
                asks: root.look.rows ? -1 : GroupItem.TabList
                icon.name: root.open === root.look.atEnd ? "down" : "up"
                tip: !root.look.rows ? qsTranslate("WindowSystem", "All tabs")
                    : root.open ? qsTranslate("WindowSystem", "Collapse other rows") : qsTranslate("WindowSystem", "Show all rows")
                onClicked: if (root.look.rows) root.show(!root.open, false)
            }
        }
        NewTabButton { id: plus; visible: root.look.plus && root.roomForPlus; owner: root.group; backdrop: below }
    }

    // Towards the page the wheel opens the rows, and closes them away from it.
    WheelHandler {
        enabled: root.folds && root.look.wheelOpens
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onWheel: event => {
            const towards = event.angleDelta.y < 0 !== root.look.atEnd
            if (event.angleDelta.y !== 0 && towards !== root.open) root.show(towards, true)
        }
    }
    HoverHandler { id: within; margin: 12 * GlassTheme.unit }
    Timer {
        running: root.open && root.openedByWheel && !within.hovered && !bar.dragging && !root.group.busy
        interval: 400
        onTriggered: root.open = false
    }
    Shortcut { sequence: "Escape"; enabled: root.open && root.lies && !bar.dragging; onActivated: root.open = false }
    // A press anywhere else closes them too, and still does what it does.
    MouseArea {
        parent: root.Window.contentItem
        anchors.fill: parent
        z: 1000
        visible: root.open && root.lies
        acceptedButtons: Qt.AllButtons
        onPressed: event => {
            if (!sheet.contains(sheet.mapFromItem(this, event.x, event.y))) root.open = false
            event.accepted = false
        }
    }
}
