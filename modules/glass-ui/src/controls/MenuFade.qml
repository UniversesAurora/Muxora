// SPDX-License-Identifier: MIT
import QtQuick

// How a menu goes away: the item just chosen blinks, then all of it fades.
Transition {
    id: root
    // Has a `blinking` property; null when nothing was chosen.
    required property Item chosen

    SequentialAnimation {
        ScriptAction { script: if (root.chosen) root.chosen.blinking = true }
        PauseAnimation { duration: root.chosen ? 58 : 0 }
        ScriptAction { script: if (root.chosen) root.chosen.blinking = false }
        PauseAnimation { duration: root.chosen ? 42 : 0 }
        NumberAnimation {
            property: "opacity"
            from: 1
            to: 0
            duration: 236
            easing.type: Easing.BezierSpline
            easing.bezierCurve: [0.25, 0.1, 0.25, 1, 1, 1]
        }
    }
}
