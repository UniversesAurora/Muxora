// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Effects
import QtQuick.Templates as T
import GlassUi

// Moves as that of macOS 27.3, read from its layers.
T.ProgressBar {
    id: control
    readonly property color fillColor: Window.active ? GlassTheme.accentFill : GlassTheme.inactiveProgress
    implicitWidth: 160 * GlassTheme.unit
    implicitHeight: 8 * GlassTheme.unit

    // Goes to a new value slowly at both ends, and only then on to the latest
    // one: values that come quickly do not hold it up at the slow start.
    property real shownPosition: 0
    onPositionChanged: follow()
    // The first value is there at once.
    Component.onCompleted: moving.complete()
    function follow() {
        if (moving.running || shownPosition === position) return
        moving.to = position
        moving.start()
    }
    onVisibleChanged: if (!visible) moving.complete()
    NumberAnimation {
        id: moving
        target: control
        property: "shownPosition"
        duration: control.visible && !GlassTheme.reduceMotion ? 500 : 0
        easing.type: Easing.Bezier
        easing.bezierCurve: [0.42, 0, 0.58, 1, 1, 1]
        onFinished: control.follow()
    }

    background: RoundRect {
        radius: height / 2
        color: GlassTheme.ink(0.06)
        // One pixel of the screen.
        borderWidth: 1 / Screen.devicePixelRatio
        borderColor: GlassTheme.ink(0.07)
    }
    contentItem: Item {
        id: content
        RoundRect {
            visible: !control.indeterminate
            // A stub is left where there is hardly anything to show.
            readonly property real length: control.shownPosition * parent.width - 0.1 * height
            width: Math.max(height / 2, length)
            height: parent.height
            x: control.mirrored ? parent.width - width : 0
            radius: Math.min(width, height) / 2
            color: control.fillColor
        }
        Loader {
            anchors.fill: parent
            active: control.indeterminate && control.visible
            sourceComponent: Item {
                id: sweep
                // Runs through once each way; it is given in seconds.
                property real time: 0
                readonly property real way: Math.min(1, time % 0.95 / 0.83)
                readonly property real unit: height / 8
                function between(at: real, times: list<real>, values: list<real>): real {
                    let index = 1
                    while (index < times.length - 1 && at > times[index]) ++index
                    const share = Math.max(0, Math.min(1, (at - times[index - 1]) / (times[index] - times[index - 1])))
                    return values[index - 1] + (values[index] - values[index - 1]) * share
                }
                NumberAnimation on time { from: 0; to: 1.9; duration: 1900; loops: Animation.Infinite }
                transform: Scale { origin.x: sweep.width / 2; xScale: sweep.time < 0.95 ? 1 : -1 }
                property real place: 0
                SequentialAnimation on place {
                    loops: Animation.Infinite
                    NumberAnimation { from: 0; to: 1; duration: 830; easing: moving.easing }
                    PauseAnimation { duration: 120 }
                }
                layer.enabled: true
                layer.effect: MultiEffect {
                    maskEnabled: true
                    maskSource: mask
                    maskThresholdMin: 0.5
                    maskSpreadAtMin: 1
                }
                Rectangle {
                    id: pill
                    // Solid in front, and at times nothing at its end.
                    readonly property color end: Qt.alpha(control.fillColor, sweep.between(sweep.way, [0, 0.1, 0.35, 0.55, 0.85, 1], [1, 1, 0, 0, 1, 1]))
                    width: sweep.between(sweep.way, [0, 0.01, 0.21, 0.9, 1], [80, 80, 200, 200, 80]) * sweep.unit
                    height: parent.height
                    radius: height / 2
                    x: -44 * sweep.unit + sweep.place * (parent.width + 40 * sweep.unit)
                    gradient: Gradient {
                        orientation: Gradient.Horizontal
                        GradientStop { position: 0; color: pill.end }
                        GradientStop { position: 0.6; color: control.fillColor }
                    }
                    transform: Scale {
                        origin.y: height / 2
                        xScale: sweep.between(sweep.way, [0, 0.05, 0.818, 1], [0.6, 1, 1, 0.6])
                        yScale: sweep.between(sweep.way, [0, 0.05, 0.58, 1], [1, 0.7, 1, 1])
                    }
                }
                Item {
                    id: mask
                    anchors.fill: parent
                    layer.enabled: true
                    visible: false
                    Rectangle { anchors.fill: parent; radius: height / 2 }
                }
            }
        }
    }
}
