// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// The tabs in a column: the pinned ones as tiles, the others as rows.
Item {
    id: root
    required property TabSet tabs
    property bool narrow: false
    readonly property int perRow: narrow ? 1 : Math.max(1, Math.floor((width - 14) / 48))
    readonly property real tileWidth: (width - 16 - (perRow - 1) * 6) / perRow

    Grid {
        id: tiles
        x: 8
        y: 8
        columns: root.perRow
        spacing: 6
        Repeater {
            model: root.tabs.pinned
            RoundRect {
                id: tile
                required property int tabId
                required property string symbol
                required property string title
                readonly property bool current: root.tabs.current === tabId
                width: root.tileWidth
                height: 34
                radius: 10
                color: current ? (GlassTheme.dark ? Qt.rgba(1, 1, 1, 0.2) : Qt.rgba(0, 0, 0, 0.13)) : GlassTheme.ink(tileHover.hovered ? 0.1 : 0.055)
                Symbol { anchors.centerIn: parent; size: 17; name: tile.symbol; color: tile.current ? GlassTheme.label : GlassTheme.secondaryLabel }
                HoverHandler { id: tileHover }
                ToolTip { visible: tileHover.hovered; text: tile.title }
                TapHandler { onPressedChanged: if (pressed) root.tabs.current = tile.tabId }
                TapHandler { acceptedButtons: Qt.RightButton; onTapped: root.tabs.showMenu(tile.tabId, true) }
            }
        }
    }
    ListView {
        id: rows
        anchors.fill: parent
        anchors.topMargin: tiles.y + tiles.height + 10
        anchors.leftMargin: 8
        anchors.rightMargin: 8
        anchors.bottomMargin: 48
        clip: true
        spacing: 2
        boundsBehavior: Flickable.StopAtBounds
        acceptedButtons: Qt.NoButton
        model: root.tabs.open
        add: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 200 } }
        displaced: Transition { NumberAnimation { property: "y"; duration: 240; easing.type: Easing.OutCubic } }
        move: displaced
        delegate: Item {
            id: row
            required property int index
            required property int tabId
            required property string title
            required property string symbol
            readonly property bool current: root.tabs.current === tabId
            width: ListView.view.width
            height: 30
            RoundRect {
                anchors.fill: parent
                radius: 9
                color: row.current ? (GlassTheme.dark ? Qt.rgba(1, 1, 1, 0.18) : Qt.rgba(0, 0, 0, 0.09)) : rowHover.hovered ? GlassTheme.ink(0.055) : "transparent"
            }
            Symbol {
                x: root.narrow ? (row.width - width) / 2 : 9
                anchors.verticalCenter: parent.verticalCenter
                size: 15
                name: row.symbol
                color: row.current ? GlassTheme.label : GlassTheme.secondaryLabel
            }
            Text {
                visible: !root.narrow
                x: 32
                width: row.width - x - (rowHover.hovered ? 28 : 8)
                height: row.height
                verticalAlignment: Text.AlignVCenter
                text: row.title
                elide: Text.ElideMiddle
                font.pixelSize: 13
                font.weight: row.current ? Font.Medium : Font.Normal
                color: GlassTheme.label
            }
            IconButton {
                anchors.right: parent.right
                anchors.rightMargin: 5
                anchors.verticalCenter: parent.verticalCenter
                visible: rowHover.hovered && !root.narrow
                size: 11
                icon.name: "close"
                onClicked: root.tabs.close(row.tabId)
            }
            HoverHandler { id: rowHover }
            TapHandler { onPressedChanged: if (pressed) root.tabs.current = row.tabId }
            TapHandler { acceptedButtons: Qt.MiddleButton; onTapped: root.tabs.close(row.tabId) }
            TapHandler { acceptedButtons: Qt.RightButton; onTapped: root.tabs.showMenu(row.tabId, false) }
            DragHandler {
                target: null
                onCentroidChanged: {
                    if (!active) return
                    const to = rows.indexAt(10, rows.contentItem.mapFromItem(row, centroid.position).y)
                    if (to >= 0 && to !== row.index) root.tabs.open.move(row.index, to, 1)
                }
            }
        }
    }
}
