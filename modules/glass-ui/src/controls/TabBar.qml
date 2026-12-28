// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Effects
import QtQuick.Templates as T
import QtQml.Models
import GlassUi

// The tabs of a window or a part of it, after Finder and Safari of macOS 27,
// moving as those of iPadOS. At the top it draws the troughs that the tabs lie
// in; at the side they lie on what the bar lies on.
//
// The model has the roles of TabFace. The bar changes nothing in it, it asks.
// With the focus, the arrow keys go through the tabs.
Item {
    id: root
    property alias model: flow.model
    property alias current: flow.current
    property alias arrangement: flow.arrangement
    property alias pinnedApart: flow.pinnedApart
    // At the side: the pinned ones below each other too, not as tiles, and
    // only the symbols of all.
    property alias stacked: flow.stacked
    property alias slim: flow.slim
    // On a capsule as wide or high as they are, which another item draws:
    // what a click opens and closes again, by symbol and name.
    property alias snug: flow.snug
    // The width that it is about to have, where that changes in between.
    property real restWidth: width
    property alias leastWidth: flow.leastWidth
    property alias greatestPinnedWidth: flow.greatestPinnedWidth
    property alias greatestHeight: flow.greatestHeight
    property alias folded: flow.folded
    readonly property alias dragging: flow.dragging
    // A wheel over the bar that scrolls nothing here, by its angle upwards. A
    // handler of what the bar is in gets none: this one takes them all.
    signal wheelLeft(turn: real)
    // When a wheel last scrolled the tabs, in milliseconds.
    property double wheeled: 0
    readonly property alias openTrough: flow.openTrough
    readonly property TabFlow flow: flow
    readonly property bool column: arrangement === TabFlow.Column

    // Whether it belongs to what the window is about right now. Where there
    // are more bars, the current tab of the others stands out less.
    property bool strong: true

    // At the side: that is the right one of the window.
    property bool onRight: false

    // The titles alone; a tab shows its symbol where it has no room for one.
    property bool plain: false

    // Longer names are cut off where they are snug.
    property real greatestNameWidth: 240 * GlassTheme.unit

    // Less where what the bar lies on takes the place of the trough.
    property real troughStrength: 1

    // The tab or folder whose name is being changed in its place, or 0.
    property int naming: 0
    signal named(tab: int, name: string)

    signal chosen(tab: int)
    signal closeWanted(tab: int)
    signal deletePressed(tab: int)
    signal middleClicked(tab: int)
    signal doubleClicked(tab: int) // where they are snug
    signal unpinWanted(tab: int)
    // 0 is the bar itself.
    signal menuWanted(tab: int, at: point)
    signal folderClicked(folder: int)
    signal newInFolderWanted(folder: int)
    // Where a drag has brought a tab to, see TabFlow.
    signal dropped(tab: int, before: int, pinned: bool, folder: int)
    signal detached(tab: int, at: point)

    implicitHeight: flow.implicitHeight
    Accessible.role: Accessible.PageTabList
    activeFocusOnTab: true
    Keys.onPressed: event => {
        const by = event.key === (column ? Qt.Key_Up : Qt.Key_Left) ? -1 : event.key === (column ? Qt.Key_Down : Qt.Key_Right) ? 1 : 0
        const tab = by !== 0 ? flow.tabBeside(current, by) : 0
        event.accepted = true
        if (tab !== 0) chosen(tab)
        else if (event.key === Qt.Key_Delete) deletePressed(current)
        else if (event.key === Qt.Key_F2) naming = current
        else if (event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && event.modifiers === Qt.ShiftModifier)) {
            const pill = flow.pill
            menuWanted(current, pill.mapToItem(root, pill.width / 2, pill.height))
        } else event.accepted = by !== 0
    }

    component Trough: RoundRect {
        property rect place
        x: place.x
        y: place.y
        width: place.width
        height: place.height
        visible: !root.column && !root.snug && opacity > 0
        radius: Math.min(height / 2, 14 * GlassTheme.unit)
        color: GlassTheme.ink(GlassTheme.dark ? 0.1 : 0.07)
        borderWidth: 1
        borderColor: GlassTheme.ink(GlassTheme.dark ? 0.05 : 0.04)
    }
    Trough { place: flow.pinnedTrough; opacity: flow.pinnedTroughOpacity }
    Trough { place: flow.openTrough; opacity: flow.openTroughOpacity * root.troughStrength }
    Rectangle {
        x: flow.pinnedLine.x
        y: flow.pinnedLine.y
        width: flow.pinnedLine.width
        height: flow.pinnedLine.height
        color: GlassTheme.ink(0.12)
    }

    TabFlow {
        id: flow
        width: root.width
        height: root.column ? root.height : implicitHeight
        unit: GlassTheme.unit
        leastWidth: 120 * GlassTheme.unit
        greatestPinnedWidth: 200 * GlassTheme.unit
        still: GlassTheme.reduceMotion
        onChosen: tab => root.chosen(tab)
        onDropped: (tab, before, pinned, folder) => root.dropped(tab, before, pinned, folder)
        onDetached: (tab, at) => root.detached(tab, at)
        delegate: root.snug ? snugFaces : faces
        pill: Item {
            id: pill
            readonly property real strength: root.strong ? 1 : 0.45
            RectangularShadow {
                anchors.fill: ground
                radius: height / 2
                visible: (!root.column && !root.snug) || flow.lift > 0
                blur: (3 + 21 * flow.lift) * GlassTheme.unit
                offset.y: (0.5 + 5.5 * flow.lift) * GlassTheme.unit
                color: Qt.rgba(0, 0, 0, (root.column || root.snug ? 0 : 0.12) + (GlassTheme.dark ? 0.35 : 0.14) * flow.lift)
            }
            RoundRect {
                id: ground
                anchors.fill: parent
                anchors.margins: root.snug ? 2 * GlassTheme.unit : 0
                radius: height / 2
                // At the side only a shade of what is below, until it is lifted.
                readonly property color solid: GlassTheme.dark ? "#4a4a50" : "#fdfdfd"
                opacity: Math.max(flow.lift, pill.strength)
                Behavior on opacity { NumberAnimation { duration: 150 } }
                color: root.column || root.snug ? Qt.tint(GlassTheme.ink(GlassTheme.dark ? 0.14 : 0.09), Qt.alpha(solid, flow.lift)) : solid
                borderWidth: 1
                borderColor: GlassTheme.dark ? Qt.rgba(1, 1, 1, root.column || root.snug ? 0.05 : 0.1) : Qt.rgba(0, 0, 0, root.column || root.snug ? 0 : 0.05)
            }
            FocusRing {
                shown: root.activeFocus
                cornerRadius: parent.height / 2
            }
        }
    }
    FocusRing {
        shown: root.activeFocus && root.current === 0
        cornerRadius: Math.min(root.width, root.height) / 2
    }
    DelegateChooser {
        id: faces
        role: "head"
        DelegateChoice { roleValue: true; FolderFace { bar: root } }
        DelegateChoice { TabFace { bar: root } }
    }
    Component { id: snugFaces; SnugTab { bar: root } }
    T.ContextMenu.onRequested: at => root.menuWanted(0, at)
    Shortcut { sequence: "Escape"; enabled: flow.dragging; onActivated: flow.cancel() }
    // Either way of a wheel or a touch pad goes along the tabs. A handler
    // passes over what turns only the other way, so each way has its own.
    component Wheel: WheelHandler {
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        // A wheel goes by a tab or so, a touch pad says how far.
        onWheel: event => {
            const along = turn => orientation === Qt.Horizontal ? turn.x : turn.y
            const fine = event.pixelDelta.x !== 0 || event.pixelDelta.y !== 0
            const by = fine ? along(event.pixelDelta) : along(event.angleDelta) / 120 * 80 * GlassTheme.unit
            if (flow.scrollBy(-by, Qt.point(event.x, event.y), !fine)) root.wheeled = Date.now()
            else if (orientation === Qt.Vertical) root.wheelLeft(event.angleDelta.y)
        }
    }
    Wheel { orientation: Qt.Vertical }
    Wheel { orientation: Qt.Horizontal }
    ScrollBar {
        visible: root.arrangement !== TabFlow.Row && !root.slim && !root.snug && size < 1
        orientation: Qt.Vertical
        x: root.width - width
        y: flow.view.y
        height: flow.view.height
        size: flow.view.height / Math.max(1, flow.view.height + flow.range)
        position: flow.scroll / Math.max(1, flow.view.height + flow.range)
        onPositionChanged: if (pressed) flow.scroll = position * (flow.view.height + flow.range)
    }
}
