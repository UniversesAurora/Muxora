// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// Lies over what scrolls and shows only while it does.
T.ScrollBar {
    id: control
    padding: 3 * GlassTheme.unit
    implicitWidth: 12 * GlassTheme.unit
    implicitHeight: 12 * GlassTheme.unit
    minimumSize: 26 * GlassTheme.unit / Math.max(26 * GlassTheme.unit, orientation === Qt.Vertical ? availableHeight : availableWidth)
    visible: policy !== T.ScrollBar.AlwaysOff && size < 1

    contentItem: RoundRect {
        id: knob
        implicitWidth: 6 * GlassTheme.unit
        implicitHeight: 6 * GlassTheme.unit
        radius: 3 * GlassTheme.unit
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
