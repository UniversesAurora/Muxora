// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// Any color, by its hue, how strong and how light it is, or by its number.
Popover {
    id: control
    signal picked(color: string)
    function take(color: color) {
        hue.value = Math.max(0, color.hsvHue)
        field.strength = color.hsvSaturation
        field.light = color.hsvValue
        number.text = color.toString()
    }
    function pick() {
        number.text = Qt.hsva(hue.value, field.strength, field.light, 1).toString()
        picked(number.text)
    }

    contentItem: Column {
        spacing: 10 * GlassTheme.unit
        Item {
            id: field
            property real strength: 0
            property real light: 0
            width: 200 * GlassTheme.unit
            height: 130 * GlassTheme.unit
            Rectangle {
                anchors.fill: parent
                radius: 7 * GlassTheme.unit
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: "white" }
                    GradientStop { position: 1; color: Qt.hsva(hue.value, 1, 1, 1) }
                }
            }
            Rectangle {
                anchors.fill: parent
                radius: 7 * GlassTheme.unit
                gradient: Gradient {
                    GradientStop { position: 0; color: "transparent" }
                    GradientStop { position: 1; color: "black" }
                }
            }
            RoundRect {
                x: field.strength * field.width - width / 2
                y: (1 - field.light) * field.height - height / 2
                width: 14 * GlassTheme.unit
                height: width
                radius: width / 2
                color: Qt.hsva(hue.value, field.strength, field.light, 1)
                borderWidth: 2 * GlassTheme.unit
                borderColor: "white"
            }
            MouseArea {
                anchors.fill: parent
                enabled: control.opened
                preventStealing: true
                onPositionChanged: mouse => take(mouse)
                onPressed: mouse => take(mouse)
                function take(mouse: MouseEvent) {
                    field.strength = Math.max(0, Math.min(1, mouse.x / width))
                    field.light = 1 - Math.max(0, Math.min(1, mouse.y / height))
                    control.pick()
                }
            }
        }
        Slider {
            id: hue
            width: field.width
            containmentMask: control.leaving ? MenuOpener.emptyMask() : null
            Accessible.name: qsTr("Hue")
            onMoved: control.pick()
            colors: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: 0; color: "#ff0000" }
                GradientStop { position: 1 / 6; color: "#ffff00" }
                GradientStop { position: 2 / 6; color: "#00ff00" }
                GradientStop { position: 3 / 6; color: "#00ffff" }
                GradientStop { position: 4 / 6; color: "#0000ff" }
                GradientStop { position: 5 / 6; color: "#ff00ff" }
                GradientStop { position: 1; color: "#ff0000" }
            }
        }
        TextField {
            id: number
            width: field.width
            readOnly: control.leaving
            containmentMask: control.leaving ? MenuOpener.emptyMask() : null
            Accessible.name: qsTr("Number of the color")
            validator: RegularExpressionValidator { regularExpression: /#[0-9a-fA-F]{6}/ }
            onEditingFinished: {
                if (!control.opened) return
                const color = text.toLowerCase()
                control.take(color)
                control.picked(color)
            }
        }
    }
}
