// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T

// The items of a menu, which scroll when there are more than fit.
ListView {
    id: root
    // Not while the menu goes away: it must not take another click then.
    required property bool open
    property real titleColumn: 11

    implicitHeight: contentHeight
    interactive: contentHeight > height
    clip: interactive
    boundsBehavior: Flickable.StopAtBounds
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
