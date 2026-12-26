// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Effects
import GlassUi

// The tabs of a window or a part of it, after Finder and Safari of macOS 27,
// moving as those of iPadOS. At the top it draws the troughs that the tabs lie
// in; at the side they lie on what the bar lies on.
//
// The model has the roles of TabFace. The bar changes nothing in it, it asks.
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
    // The width that it is about to have, where that changes in between.
    property real restWidth: width
    property alias leastWidth: flow.leastWidth
    property alias greatestPinnedWidth: flow.greatestPinnedWidth
    property alias greatestHeight: flow.greatestHeight
    readonly property alias dragging: flow.dragging
    readonly property alias openTrough: flow.openTrough
    readonly property TabFlow flow: flow
    readonly property bool column: arrangement === TabFlow.Column

    signal chosen(tab: int)
    signal closeWanted(tab: int)
    signal unpinWanted(tab: int)
    signal menuWanted(tab: int)
    // Where a drag has brought a tab to: to a place in the model, or out of
    // the bar, to a point of this item.
    signal dropped(tab: int, index: int, pinned: bool)
    signal detached(tab: int, at: point)

    implicitHeight: flow.implicitHeight
    Accessible.role: Accessible.PageTabList

    component Trough: RoundRect {
        property rect place
        x: place.x
        y: place.y
        width: place.width
        height: place.height
        visible: !root.column && opacity > 0
        radius: Math.min(height / 2, 14 * GlassTheme.unit)
        color: GlassTheme.ink(GlassTheme.dark ? 0.1 : 0.07)
        borderWidth: 1
        borderColor: GlassTheme.ink(GlassTheme.dark ? 0.05 : 0.04)
    }
    Trough { place: flow.pinnedTrough; opacity: flow.pinnedTroughOpacity }
    Trough { place: flow.openTrough; opacity: flow.openTroughOpacity }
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
        onDropped: (tab, index, pinned) => root.dropped(tab, index, pinned)
        onDetached: (tab, at) => root.detached(tab, at)
        delegate: TabFace { bar: root }
        pill: Item {
            id: pill
            RectangularShadow {
                anchors.fill: parent
                radius: height / 2
                visible: !root.column || flow.lift > 0
                blur: (3 + 21 * flow.lift) * GlassTheme.unit
                offset.y: (0.5 + 5.5 * flow.lift) * GlassTheme.unit
                color: Qt.rgba(0, 0, 0, (root.column ? 0 : 0.12) + (GlassTheme.dark ? 0.35 : 0.14) * flow.lift)
            }
            RoundRect {
                anchors.fill: parent
                radius: height / 2
                // At the side only a shade of what is below, until it is lifted.
                readonly property color solid: GlassTheme.dark ? "#4a4a50" : "#fdfdfd"
                color: root.column ? Qt.tint(GlassTheme.ink(GlassTheme.dark ? 0.14 : 0.09), Qt.alpha(solid, flow.lift)) : solid
                borderWidth: 1
                borderColor: GlassTheme.dark ? Qt.rgba(1, 1, 1, root.column ? 0.05 : 0.1) : Qt.rgba(0, 0, 0, root.column ? 0 : 0.05)
            }
        }
    }
    Shortcut { sequence: "Escape"; enabled: flow.dragging; onActivated: flow.cancel() }
    WheelHandler {
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        orientation: Qt.Vertical
        // A wheel goes by a tab or so, a touch pad says how far.
        onWheel: event => {
            const fine = event.pixelDelta.x !== 0 || event.pixelDelta.y !== 0
            const by = fine ? event.pixelDelta.x + event.pixelDelta.y : (event.angleDelta.x + event.angleDelta.y) / 120 * 80 * GlassTheme.unit
            event.accepted = flow.scrollBy(-by, Qt.point(event.x, event.y), !fine)
        }
    }
    ScrollBar {
        visible: root.arrangement !== TabFlow.Row && !root.slim && size < 1
        orientation: Qt.Vertical
        x: root.width - width
        y: flow.view.y
        height: flow.view.height
        size: flow.view.height / Math.max(1, flow.view.height + flow.range)
        position: flow.scroll / Math.max(1, flow.view.height + flow.range)
        onPositionChanged: if (pressed) flow.scroll = position * (flow.view.height + flow.range)
    }
}
