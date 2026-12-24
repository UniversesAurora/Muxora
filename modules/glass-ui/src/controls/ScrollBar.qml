// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// Lies over what scrolls and shows only while it does.
T.ScrollBar {
    id: control
    padding: 3
    implicitWidth: 12
    implicitHeight: 12
    minimumSize: 26 / Math.max(26, orientation === Qt.Vertical ? availableHeight : availableWidth)
    visible: policy !== T.ScrollBar.AlwaysOff && size < 1

    contentItem: RoundRect {
        id: knob
        implicitWidth: 6
        implicitHeight: 6
        radius: 3
        color: GlassTheme.ink(0.5)
        opacity: 0
        visible: opacity > 0
        states: State {
            name: "shown"
            when: control.active || control.policy === T.ScrollBar.AlwaysOn
            PropertyChanges { knob.opacity: 1 }
        }
        transitions: Transition {
            from: "shown"
            SequentialAnimation {
                PauseAnimation { duration: 600 }
                NumberAnimation { property: "opacity"; duration: 150 }
            }
        }
    }
}
