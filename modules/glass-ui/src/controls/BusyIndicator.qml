// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

T.BusyIndicator {
    id: control
    implicitWidth: 16 * GlassTheme.unit
    implicitHeight: 16 * GlassTheme.unit
    contentItem: Item {
        id: wheel
        property int step: 0
        visible: control.running
        Timer {
            interval: 100
            repeat: true
            running: control.running && control.visible
            onTriggered: wheel.step = (wheel.step + 1) % 8
        }
        Repeater {
            model: 8
            RoundRect {
                required property int index
                width: wheel.width / 8
                height: wheel.height * 0.28
                x: (wheel.width - width) / 2
                radius: width / 2
                color: GlassTheme.ink(1)
                opacity: 0.55 - 0.45 * ((wheel.step - index + 8) % 8) / 7
                transform: Rotation {
                    origin.x: width / 2
                    origin.y: wheel.height / 2
                    angle: 45 * index
                }
            }
        }
    }
}
