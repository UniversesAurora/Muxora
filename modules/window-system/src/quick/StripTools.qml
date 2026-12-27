// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi
import WindowSystem.Internal

// Buttons for commands. It is as wide as some of them are, never cuts one off.
ToolGroup {
    id: root
    required property StripItem strip
    readonly property real least: steps[0] ?? 32 * GlassTheme.unit
    readonly property real natural: steps[steps.length - 1] ?? least
    readonly property int keep: 2
    readonly property list<double> steps: {
        const widths = []
        for (let index = 0, sum = 0; index < tools.count; ++index) {
            sum += tools.itemAt(index)?.implicitWidth ?? 0
            widths.push(sum)
        }
        return widths
    }
    signal menuWanted(at: real)
    signal opensHeld()
    buttonHeight: height
    Repeater {
        id: tools
        model: root.strip.content
        ToolButton {
            id: tool
            required property string command
            required property string title
            required property string symbol
            required property bool available
            required property bool on
            required tip
            readonly property real room: Math.max(0, Math.min(1, (root.width - x) / width * 2 - 1))
            objectName: command
            icon.name: symbol
            text: symbol ? "" : title
            implicitWidth: symbol ? 32 * GlassTheme.unit : Math.ceil(implicitContentWidth) + 24 * GlassTheme.unit
            horizontalPadding: symbol ? 0 : 12 * GlassTheme.unit
            focusPolicy: Qt.NoFocus
            enabled: available
            checked: on
            opacity: room
            visible: room > 0
            onClicked: root.strip.run(command)
            onPressAndHold: {
                root.opensHeld()
                root.menuWanted(x + width / 2)
            }
        }
    }
}
