// SPDX-License-Identifier: MIT
import QtQuick

// A row of a Card: a title, a line of explanation and a control at the end,
// with an optional error line below when validation fails.
Item {
    id: root
    property string title
    property string detail
    property string problem
    readonly property alias titleWidth: name.implicitWidth
    default property alias control: slot.data
    readonly property bool first: parent?.visibleChildren[0] === root
    readonly property real mainHeight: Math.max(38 * GlassTheme.unit, texts.implicitHeight + 20 * GlassTheme.unit, slot.implicitHeight + 14 * GlassTheme.unit)

    width: parent?.width ?? 0
    implicitWidth: texts.implicitWidth + 16 * GlassTheme.unit + slot.implicitWidth
    implicitHeight: mainHeight + (error.visible ? error.implicitHeight + 8 * GlassTheme.unit : 0)
    Rectangle {
        visible: !root.first
        width: parent.width
        height: 1
        color: GlassTheme.rowSeparator
    }
    Column {
        id: texts
        width: parent.width - slot.width - 16 * GlassTheme.unit
        y: ((error.visible ? root.mainHeight : root.height) - height) / 2
        spacing: 2 * GlassTheme.unit
        Label {
            id: name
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
        y: ((error.visible ? root.mainHeight : root.height) - height) / 2
        implicitWidth: childrenRect.width
        implicitHeight: childrenRect.height
    }
    Label {
        id: error
        y: root.mainHeight - 2 * GlassTheme.unit
        width: parent.width
        visible: root.problem.length > 0
        text: root.problem
        font: GlassTheme.fontOf(GlassTheme.Small)
        color: GlassTheme.destructive
        wrapMode: Text.Wrap
    }
}
