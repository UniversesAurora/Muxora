// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// The pictures of the small one of macOS: 24 in 0.8 seconds, in which a spoke
// lights up within three and fades over the others.
T.BusyIndicator {
    id: control
    implicitWidth: 16 * GlassTheme.unit
    implicitHeight: 16 * GlassTheme.unit
    contentItem: Item {
        id: wheel
        property int picture: 0
        visible: control.running
        NumberAnimation on picture {
            running: control.running && control.visible
            from: 0
            to: 24
            duration: 800
            loops: Animation.Infinite
        }
        Repeater {
            model: 8
            RoundRect {
                required property int index
                // Pictures since this spoke was the brightest.
                readonly property int age: (wheel.picture - 3 * index + 48) % 24
                width: wheel.width / 8
                height: wheel.height * 5 / 16
                x: (wheel.width - width) / 2
                radius: width / 2
                color: GlassTheme.ink(1)
                opacity: age <= 21 ? 0.275 - 0.0116 * age : 0.031 + 0.0813 * (age - 21)
                transform: Rotation {
                    origin.x: width / 2
                    origin.y: wheel.height / 2
                    angle: 45 * index
                }
            }
        }
    }
}
