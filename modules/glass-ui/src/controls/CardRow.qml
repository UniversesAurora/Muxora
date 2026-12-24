// SPDX-License-Identifier: MIT
import QtQuick

// A row of a Card: a title, a line of explanation and a control at the end.
Item {
    id: root
    property string title
    property string detail
    default property alias control: slot.data
    readonly property bool first: parent?.visibleChildren[0] === root

    width: parent?.width ?? 0
    implicitWidth: texts.implicitWidth + 16 + slot.implicitWidth
    implicitHeight: Math.max(40, texts.implicitHeight + 16, slot.implicitHeight + 12)
    Rectangle {
        visible: !root.first
        width: parent.width
        height: 1
        color: GlassTheme.separator
    }
    Column {
        id: texts
        width: parent.width - slot.width - 16
        anchors.verticalCenter: parent.verticalCenter
        spacing: 2
        Label {
            width: parent.width
            text: root.title
            wrapMode: Text.Wrap
        }
        Label {
            width: parent.width
            visible: text.length > 0
            text: root.detail
            font: GlassTheme.fontOf(GlassTheme.Small)
            color: GlassTheme.secondaryLabel
            wrapMode: Text.Wrap
        }
    }
    Item {
        id: slot
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        implicitWidth: childrenRect.width
        implicitHeight: childrenRect.height
    }
}
