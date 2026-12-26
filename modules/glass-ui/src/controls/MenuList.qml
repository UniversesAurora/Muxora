// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T

// The items of a menu, which scroll when there are more than fit.
ListView {
    id: root
    // Not while the menu goes away: it must not take another click then.
    required property bool open
    property real titleColumn: 11 * GlassTheme.unit
    // Of a separator.
    property real gap: 11 * GlassTheme.unit
    property real lineEnd: 11 * GlassTheme.unit
    property real lineOpacity: GlassTheme.dark ? 0.14 : 0.1
    // Where the pointer is, in the window, and the item that can be chosen there.
    signal pointed(row: Item, at: point)
    signal unpointed()

    implicitHeight: contentHeight
    interactive: contentHeight > height
    clip: interactive
    boundsBehavior: Flickable.StopAtBounds
    // The menu moves with the keys. The list would take them from it whenever it
    // can be scrolled, which it also believes for a moment before it is laid out.
    keyNavigationEnabled: false
    function pointAt(place: point) {
        const at = contentItem.mapFromItem(root, place)
        const row = itemAt(at.x, at.y)
        pointed(row?.enabled && !(row instanceof T.MenuSeparator) ? row : null, mapToItem(null, place))
    }
    // Qt gives it to what scrolls in the list. On an item over the rows it
    // would keep the pointer from them, and those of a pop-up button light up
    // themselves.
    HoverHandler {
        property point last
        function check() {
            last = point.scenePosition
            if (hovered) root.pointAt(root.mapFromItem(null, point.scenePosition))
            else root.unpointed()
        }
        onHoveredChanged: check()
        // Rows that move under a pointer at rest are not chosen by it, as
        // while the menu still grows.
        onPointChanged: if (point.scenePosition !== last) check()
    }
    T.ScrollBar.vertical: ScrollBar {}
    MouseArea {
        parent: root
        anchors.fill: parent
        z: 1
        visible: !root.open
        hoverEnabled: true
        acceptedButtons: Qt.AllButtons
    }
}
