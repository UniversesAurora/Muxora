// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi
import WindowSystem.Internal

// The tabs of a group above or below its page, or in the title bar, and the
// buttons at their end.
Item {
    id: root
    required property GroupItem group
    readonly property groupLook look: group.look
    readonly property alias bar: bar
    // What it lies on, where that is not the title bar of the window.
    property BackdropItem under: null

    // Of several rows only the one with the current tab may be shown, until
    // the others are opened.
    readonly property bool folds: look.rows && !look.allRows
    property bool open: false
    // It closes again when the pointer leaves.
    property bool passing: false
    onFoldsChanged: open = false
    onCrowdedChanged: if (!crowded) open = false
    function show(all: bool, passing: bool) { root.passing = passing; open = all }
    // Tabs that are dragged can go into every row.
    readonly property bool allShown: open || (folds && bar.dragging)
    // Whether the rows come out over the page, or push it away. It stays so
    // until they are gone again: the page would jump otherwise. For a drag the
    // page never moves.
    property bool over: true
    onAllShownChanged: if (allShown) over = look.overContent || !open
    readonly property bool lies: folds && over
    // What it takes from the page, right now and when nothing moves any more.
    readonly property real takenHeight: lies ? foldedHeight : bar.implicitHeight
    readonly property real restHeight: lies ? foldedHeight : bar.flow.restHeight
    property real foldedHeight: 28 * GlassTheme.unit
    Binding on foldedHeight { when: !root.allShown; value: bar.flow.restHeight; restoreMode: Binding.RestoreNone }
    implicitHeight: takenHeight
    // For what follows the pointer, also in rows over the page.
    containmentMask: area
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

    // Over the page the trough turns into a sheet of glass while it grows.
    Item {
        id: sheet
        readonly property rect place: bar.openTrough
        readonly property real out: Math.max(0, bar.implicitHeight - root.foldedHeight)
        x: place.x
        y: bar.y + place.y
        width: place.width
        height: place.height
        visible: root.lies && out > 0.5
        Glass {
            anchors.fill: parent
            id: glass
            opacity: Math.min(1, sheet.out / (14 * GlassTheme.unit))
            backdrop: root.under ?? contents
            material: GlassMaterial.Sidebar
            radius: 14 * GlassTheme.unit
            dark: GlassTheme.dark
            opaqueness: GlassTheme.opaqueness
            unit: GlassTheme.unit
        }
        // With a MouseArea there would be no menus here.
        T.Pane {
            anchors.fill: parent
            ContextMenu.onRequested: (globalPos, anchorRect, byKeyboard) =>
                bar.menuWanted(0, byKeyboard ? anchorRect : Qt.rect(globalPos.x, globalPos.y, 0, 0))
        }
        HoverHandler { blocking: true; cursorShape: Qt.ArrowCursor } // not that of the page
    }
    WindowContents {
        id: contents
        readonly property real reach: 60 * GlassTheme.unit
        readonly property point at: sheet.visible ? sheet.mapToItem(null, 0, 0) : Qt.point(0, 0)
        user: root
        inPopup: false
        x: at.x - reach
        y: at.y - reach
        width: sheet.width + 2 * reach
        height: sheet.height + 2 * reach
    }

    MouseArea {
        anchors.fill: area
        acceptedButtons: Qt.NoButton
        scrollGestureEnabled: true
        onWheel: event => event.accepted = root.wheel(event.angleDelta.y, event.pixelDelta.y)
    }

    TabBar {
        id: bar
        y: area.y
        width: Math.max(0, root.width - root.endWidth - (hidden.visible ? hidden.width + root.gap : 0))
        arrangement: root.look.rows ? TabFlow.Rows : TabFlow.Row
        folded: root.folds && !root.allShown
        pinnedApart: root.look.pinnedApart
        leastWidth: root.look.leastWidth * GlassTheme.unit
        greatestPinnedWidth: root.look.greatestPinnedWidth * GlassTheme.unit
        greatestHeight: Math.max(root.group.height * (root.lies ? 0.5 : 0.4), root.foldedHeight + 26 * GlassTheme.unit)
        strong: root.look.strong
        plain: root.look.plain
        // In the dark glass is lighter than what is around it by itself, and
        // the current tab would no longer stand out.
        troughStrength: sheet.visible && GlassTheme.dark ? 1 - glass.opacity : 1
        model: root.group.tabs
        current: root.group.current
        onCurrentChanged: if (root.lies && !dragging) root.open = false
    }
    TabAnswers { owner: root.group; bar: bar }

    GlassBackdrop {
        id: below
        anchors.fill: end
        Rectangle { anchors.fill: parent; color: root.look.ground }
    }
    Row {
        id: end
        anchors.right: parent.right
        // In the row that stays where it is when there are more.
        y: bar.y + bar.openTrough.y + (root.look.atEnd ? bar.openTrough.height - height : 0)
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
            HoverHandler { id: nameHover }
            ToolTip {
                visible: nameHover.hovered && name.truncated
                text: name.text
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
                // At rest on it is enough where the page stays as it is; a click
                // then keeps them open.
                onClicked: {
                    rest.stop()
                    if (root.look.rows) root.show(!root.open || root.passing, false)
                }
                onHoveredChanged: hovered && root.look.rows && root.look.overContent ? rest.start() : rest.stop()
                Timer { id: rest; interval: 250; onTriggered: if (!root.open) root.show(true, true) }
            }
        }
        NewTabButton { id: plus; visible: root.look.plus && root.roomForPlus; owner: root.group; backdrop: below }
    }

    // Towards the page the wheel opens the rows, and closes them away from it.
    function wheel(angleY: real, pixelY: real): bool {
        const turn = pixelY !== 0 ? pixelY : angleY
        if (!folds || !look.wheelOpens || turn === 0) return false
        const towards = turn < 0 !== look.atEnd
        // What scrolled the rows to their end does not close them as well: the
        // wheel has to rest first.
        const now = Date.now()
        const goesOn = open && bar.flow.range > 0 && now - bar.wheeled < 250
        if (goesOn) {
            bar.wheeled = now
            return true
        }
        if (towards === open || (!more && towards)) return false
        show(towards, true)
        return true
    }
    HoverHandler { id: within }
    Timer {
        running: root.open && root.passing && root.lies && !within.hovered && !bar.dragging && bar.naming === 0 && !root.group.busy
        interval: 400
        onTriggered: root.open = false
    }
    readonly property bool escapeOpen: open && lies && !bar.dragging
    Shortcut { sequence: "Escape"; enabled: root.escapeOpen; onActivated: root.open = false }
    // A press anywhere else closes them too, and still does what it does.
    MouseArea {
        // It stays there while the bar leaves the window, as in WindowContents.
        readonly property Item place: root.Window.contentItem
        onPlaceChanged: if (place) parent = place
        anchors.fill: parent
        z: 1000
        visible: root.open && root.lies
        acceptedButtons: Qt.AllButtons
        onPressed: event => {
            const has = item => item.contains(item.mapFromItem(this, event.x, event.y))
            if (!has(sheet) && !has(end)) root.open = false
            event.accepted = false
        }
    }
}
