// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// The symbol and the text of a button, in its middle.
Item {
    id: root
    required property T.AbstractButton button
    required property color color
    // Whose light falls on them when it is pressed.
    property Glass glass
    readonly property color litColor: {
        if (!glass?.lit) return color
        const glare = glass.glareAt(mapToItem(glass, width / 2, height / 2))
        return Qt.tint(color, Qt.rgba(1, 1, 1, glare))
    }
    readonly property bool hasSymbol: button.icon.name !== "" && button.display !== T.AbstractButton.TextOnly
    readonly property bool hasText: button.text !== "" && button.display !== T.AbstractButton.IconOnly
    // As large as SF Symbols are beside text of this size.
    readonly property real symbolSize: Math.round(button.font.pixelSize * 16 / 13)
    readonly property real textStart: hasSymbol ? symbolSize + button.spacing : 0

    implicitWidth: hasText ? textStart + title.implicitWidth : symbolSize
    implicitHeight: title.implicitHeight

    Item {
        anchors.centerIn: parent
        width: Math.min(parent.width, root.implicitWidth)
        height: parent.height
        Symbol {
            anchors.verticalCenter: parent.verticalCenter
            visible: root.hasSymbol
            name: root.button.icon.name
            size: root.symbolSize
            color: root.litColor
        }
        Text {
            id: title
            x: root.textStart
            width: parent.width - x
            height: parent.height
            visible: root.hasText
            text: root.button.text
            font: root.button.font
            color: root.litColor
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
    }
}
