// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi
import WindowSystem.Internal

// What the window shows, and the way into the command panel.
ToolGroup {
    id: root
    required property StripItem strip
    readonly property real least: 120 * GlassTheme.unit
    readonly property real natural: 260 * GlassTheme.unit
    readonly property real most: 420 * GlassTheme.unit
    buttonHeight: height

    T.AbstractButton {
        id: button
        objectName: "WindowTitle"
        width: root.width
        implicitWidth: width
        height: root.height
        focusPolicy: Qt.NoFocus
        Accessible.name: root.strip.text
        onClicked: root.strip.run("workbench.showCommandPalette")
        background: RoundRect {
            anchors.fill: parent
            anchors.margins: 2 * GlassTheme.unit
            radius: height / 2
            color: GlassTheme.ink(0.06)
            visible: opacity > 0
            opacity: button.hovered ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: GlassTheme.hoverFade } }
        }
        contentItem: Item {
            Row {
                anchors.centerIn: parent
                height: parent.height
                spacing: 7 * GlassTheme.unit
                Symbol {
                    y: (parent.height - height) / 2
                    name: "search"
                    size: 13 * GlassTheme.unit
                    color: GlassTheme.secondaryLabel
                }
                Text {
                    width: Math.min(Math.ceil(implicitWidth), root.width - 50 * GlassTheme.unit)
                    height: parent.height
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                    text: root.strip.text
                    textFormat: Text.PlainText
                    font: GlassTheme.fontOf(GlassTheme.Regular)
                    color: GlassTheme.glassLabel
                }
            }
        }
    }
}
