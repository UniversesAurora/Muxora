// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// How a menu goes away: the item just chosen blinks, then all of it fades.
Transition {
    id: root
    // Has a `blinking` property; null when nothing was chosen.
    required property Item chosen

    SequentialAnimation {
        ScriptAction { script: if (root.chosen && !GlassTheme.reduceMotion) root.chosen.blinking = true }
        PauseAnimation { duration: root.chosen && !GlassTheme.reduceMotion ? 58 : 0 }
        ScriptAction { script: if (root.chosen) root.chosen.blinking = false }
        PauseAnimation { duration: root.chosen && !GlassTheme.reduceMotion ? 42 : 0 }
        NumberAnimation {
            property: "opacity"
            from: 1
            to: 0
            duration: GlassTheme.reduceMotion ? 0 : 236
            easing.type: Easing.BezierSpline
            easing.bezierCurve: [0.25, 0.1, 0.25, 1, 1, 1]
        }
    }
}
