// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// The capsule that the tabs of Finder lie in. They share its width, down to a
// least one; then they scroll, or go on in the next row.
Item {
    id: root
    required property TabSet tabs
    property bool pinnedShown: true  // small, before the others
    property bool openShown: true
    property bool wrapped: false
    property bool natural: false     // as wide as the titles
    property real leastWidth: 120
    readonly property real rowHeight: 28
    readonly property int pinnedCount: pinnedShown ? tabs.pinned.count : 0
    readonly property int openCount: openShown ? tabs.open.count : 0
    readonly property real pinnedWidth: natural ? 116 : 38
    readonly property real room: width - 4
    readonly property real rest: room - (wrapped ? 0 : pinnedCount * pinnedWidth)
    readonly property int columns: wrapped ? Math.max(1, Math.min(count, Math.floor(room / leastWidth))) : Math.max(1, openCount)
    readonly property int count: pinnedCount + openCount
    readonly property int rows: wrapped ? Math.max(1, Math.ceil(count / columns)) : 1
    readonly property real tabWidth: wrapped ? room / columns : Math.max(leastWidth, rest / columns)
    property bool changing: false

    implicitWidth: natural ? pinnedCount * pinnedWidth + 4 : 400
    implicitHeight: rows * rowHeight
    onCountChanged: { changing = true; settle.restart() }
    Timer { id: settle; interval: 400; onTriggered: root.changing = false }

    RoundRect {
        anchors.fill: parent
        radius: root.rowHeight / 2
        color: GlassTheme.ink(GlassTheme.dark ? 0.1 : 0.055)
        borderWidth: 1
        borderColor: GlassTheme.ink(GlassTheme.dark ? 0.07 : 0.045)
    }
    Flickable {
        id: view
        anchors.fill: parent
        anchors.margins: 2
        contentWidth: root.wrapped ? width : root.pinnedCount * root.pinnedWidth + root.openCount * root.tabWidth
        contentHeight: height
        boundsBehavior: Flickable.StopAtBounds
        interactive: contentWidth > width + 1
        acceptedButtons: Qt.NoButton
        clip: interactive
        Behavior on contentX { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }
        WheelHandler {
            enabled: view.interactive
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            onWheel: event => view.contentX = Math.max(0, Math.min(view.contentWidth - view.width, view.contentX - (event.angleDelta.y + event.angleDelta.x)))
        }

        // The selected capsule slides from tab to tab.
        RoundRect {
            readonly property Item over: {
                for (const pills of [pinnedPills, openPills])
                    for (let i = 0; i < pills.count; ++i)
                        if ((pills.itemAt(i) as TabPill)?.current) return pills.itemAt(i)
                return null
            }
            onOverChanged: if (over && view.interactive) Qt.callLater(show)
            function show() {
                if (!over) return
                if (over.x < view.contentX) view.contentX = over.x
                else if (over.x + over.width > view.contentX + view.width) view.contentX = over.x + over.width - view.width
            }
            visible: over !== null
            x: over?.x ?? 0
            y: over?.y ?? 0
            width: over?.width ?? 0
            height: root.rowHeight - 4
            radius: height / 2
            color: GlassTheme.dark ? Qt.rgba(1, 1, 1, 0.16) : "#ffffff"
            borderWidth: 1
            borderColor: GlassTheme.dark ? Qt.rgba(1, 1, 1, 0.14) : Qt.rgba(0, 0, 0, 0.06)
            Behavior on x { SpringAnimation { spring: 5; damping: 0.42; mass: 0.9; epsilon: 0.2 } }
            Behavior on y { SpringAnimation { spring: 5; damping: 0.42; mass: 0.9; epsilon: 0.2 } }
            Behavior on width { enabled: root.changing; NumberAnimation { duration: 260; easing.type: Easing.OutCubic } }
        }
        component Placed: TabPill {
            tabs: root.tabs
            property int place: index
            x: root.wrapped ? (place % root.columns) * root.tabWidth : 0
            y: root.wrapped ? Math.floor(place / root.columns) * root.rowHeight : 0
            height: root.rowHeight - 4
            Behavior on x { enabled: root.changing || root.wrapped; NumberAnimation { duration: 260; easing.type: Easing.OutCubic } }
            Behavior on y { NumberAnimation { duration: 260; easing.type: Easing.OutCubic } }
            Behavior on width { enabled: root.changing; NumberAnimation { duration: 260; easing.type: Easing.OutCubic } }
            // A line between two that are neither chosen nor under the pointer.
            Rectangle {
                x: -0.5
                anchors.verticalCenter: parent.verticalCenter
                width: 1
                height: 12
                color: GlassTheme.separator
                visible: parent.x > 1 && !parent.current && !parent.lit && !before?.current && !(before as TabPill)?.lit
                readonly property Item before: parent.parent.childAt(parent.x - 4, parent.y + 4)
            }
        }
        Repeater {
            id: pinnedPills
            model: root.pinnedShown ? root.tabs.pinned : null
            Placed {
                list: root.tabs.pinned
                compact: !root.natural && !root.wrapped
                Binding on x { when: !root.wrapped; value: index * root.pinnedWidth }
                width: root.wrapped ? root.tabWidth : root.pinnedWidth
            }
        }
        Repeater {
            id: openPills
            model: root.openShown ? root.tabs.open : null
            Placed {
                list: root.tabs.open
                place: root.pinnedCount + index
                Binding on x { when: !root.wrapped; value: root.pinnedCount * root.pinnedWidth + index * root.tabWidth }
                width: root.tabWidth
            }
        }
    }
}
