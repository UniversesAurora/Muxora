// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// Lies over what scrolls and shows only while it does. Under the pointer it
// gets wide, and stays so until it goes. The times are those of macOS 27.3.
T.ScrollBar {
    id: control
    readonly property real inset: 3 * GlassTheme.unit
    readonly property real thickness: Math.round(6 + 5 * grown) * GlassTheme.unit
    property real grown: 0
    // While it is out of sight, what lies below takes the pointer.
    interactive: knob.opacity > 0
    padding: inset
    leftPadding: orientation === Qt.Vertical ? width - inset - thickness : inset
    topPadding: orientation === Qt.Horizontal ? height - inset - thickness : inset
    implicitWidth: 17 * GlassTheme.unit
    implicitHeight: 17 * GlassTheme.unit
    minimumSize: 26 * GlassTheme.unit / Math.max(26 * GlassTheme.unit, orientation === Qt.Vertical ? availableHeight : availableWidth)
    visible: policy !== T.ScrollBar.AlwaysOff && size < 1
    // Keys scroll too, without a gesture.
    onPositionChanged: still.restart()
    Timer { id: still; interval: 1 }

    SequentialAnimation {
        running: control.hovered && control.interactive && control.grown < 1
        PauseAnimation { duration: 70 }
        PropertyAction { target: track; property: "visible"; value: true }
        NumberAnimation { target: control; property: "grown"; to: 1; duration: GlassTheme.reduceMotion ? 0 : 150; easing.type: Easing.InOutQuad }
    }

    background: Item {
        RoundRect {
            id: track
            x: control.leftPadding
            y: control.topPadding
            width: control.availableWidth
            height: control.availableHeight
            radius: control.thickness / 2
            color: GlassTheme.ink(0.047)
            opacity: knob.opacity
            visible: false
        }
    }
    contentItem: RoundRect {
        id: knob
        radius: control.thickness / 2
        color: GlassTheme.ink(0.5)
        opacity: 0
        visible: opacity > 0
        states: State {
            name: "shown"
            when: control.active || still.running || control.policy === T.ScrollBar.AlwaysOn
            PropertyChanges { knob.opacity: 1 }
        }
        transitions: Transition {
            from: "shown"
            SequentialAnimation {
                PauseAnimation { duration: 500 }
                NumberAnimation { property: "opacity"; duration: 250; easing.type: Easing.InOutQuad }
                ScriptAction {
                    script: {
                        control.grown = 0
                        track.visible = false
                    }
                }
            }
        }
    }
}
