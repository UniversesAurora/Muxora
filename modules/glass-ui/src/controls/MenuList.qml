// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T

// The items of a menu, which scroll when there are more than fit.
ListView {
    id: root
    // Not while the menu goes away: it must not take another click then.
    required property bool open
    property real titleColumn: 11 * GlassTheme.unit
    // Where the pointer is, in the window, and the item that can be chosen there.
    signal pointed(row: Item, at: point)
    signal unpointed()

    implicitHeight: contentHeight
    interactive: contentHeight > height
    clip: interactive
    boundsBehavior: Flickable.StopAtBounds
    HoverHandler {
        function check() {
            if (!hovered) { root.unpointed(); return }
            const at = root.contentItem.mapFromItem(root, point.position)
            const row = root.itemAt(at.x, at.y)
            root.pointed(row?.enabled && !(row instanceof T.MenuSeparator) ? row : null, point.scenePosition)
        }
        onHoveredChanged: check()
        onPointChanged: check()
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
