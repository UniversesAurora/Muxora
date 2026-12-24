// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T

// The items of a menu, which scroll when there are more than fit.
ListView {
    id: root
    // Not while the menu goes away: it must not take another click then.
    required property bool open
    property real titleColumn: 11 * GlassTheme.unit
    // The pointer went to where nothing can be chosen.
    signal hoveredNothing()

    implicitHeight: contentHeight
    interactive: contentHeight > height
    clip: interactive
    boundsBehavior: Flickable.StopAtBounds
    HoverHandler {
        function check() {
            const at = root.contentItem.mapFromItem(root, point.position)
            const row = hovered ? root.itemAt(at.x, at.y) : null
            if (!row?.enabled || row instanceof T.MenuSeparator) root.hoveredNothing()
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
