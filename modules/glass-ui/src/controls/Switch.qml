// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

T.Switch {
    id: control
    property int controlSize: GlassTheme.Regular
    readonly property real trackWidth: GlassTheme.bySize(controlSize, 36, 44, 54, 64)
    readonly property real trackHeight: GlassTheme.bySize(controlSize, 16, 20, 24, 28)
    readonly property real knobWidth: GlassTheme.bySize(controlSize, 21, 26, 32, 38)
    readonly property real knobHeight: GlassTheme.bySize(controlSize, 13, 16, 20, 24)
    // The side the knob is on, or was dragged to.
    readonly property bool atEnd: position > 0.5

    font: GlassTheme.fontOf(controlSize)
    spacing: 8
    implicitWidth: trackWidth + (text ? spacing + implicitContentWidth : 0)
    implicitHeight: Math.max(trackHeight, implicitContentHeight)

    onPressedChanged: {
        grow.stop()
        if (pressed) {
            grow.from = shrink.value
            grow.start()
        } else {
            shrink.jump(lens.growing)
            shrink.target = 0
        }
    }
    SpringValue {
        id: travel
        target: control.atEnd ? 1 : 0
        response: GlassTheme.reduceMotion ? 0.2 : 0.47
        damping: GlassTheme.reduceMotion ? 1 : 0.7
    }
    SpringValue {
        id: shrink
        response: 0.47
        damping: 0.7
    }
    NumberAnimation {
        id: grow
        target: lens
        property: "growing"
        to: 1
        duration: 200
        easing.type: Easing.BezierSpline
        easing.bezierCurve: [0.42, 0, 0.58, 1, 1, 1]
    }

    indicator: Item {
        y: (control.height - height) / 2
        width: control.trackWidth
        height: control.trackHeight
        GlassBackdrop {
            id: backdrop
            anchors.fill: parent
            anchors.margins: -12
            RoundRect {
                id: track
                x: 12
                y: 12
                width: control.trackWidth
                height: control.trackHeight
                radius: height / 2
                opacity: control.enabled ? 1 : GlassTheme.disabledFill
                // Fades when switched, but not when the window becomes active.
                property real on: control.atEnd ? 1 : 0
                readonly property color onColor: control.Window.active ? GlassTheme.accentFill : GlassTheme.inactiveFill
                readonly property color offColor: GlassTheme.trackFill
                function between(channel: string): real { return offColor[channel] + (onColor[channel] - offColor[channel]) * on }
                color: Qt.rgba(between("r"), between("g"), between("b"), between("a"))
                Behavior on on { NumberAnimation { duration: 240; easing.type: Easing.OutCubic } }
                RoundRect {
                    anchors.fill: parent
                    visible: lens.shownLift > 0
                    opacity: lens.shownLift
                    radius: parent.radius
                    color: GlassTheme.pressed
                }
            }
        }
        LensKnob {
            id: lens
            property real growing: 0
            readonly property real inset: (control.trackHeight - control.knobHeight) / 2
            track: backdrop
            material: GlassMaterial.SwitchLens
            restWidth: control.knobWidth
            restHeight: control.knobHeight
            growth: 1.56
            held: control.pressed
            lift: control.pressed ? growing : shrink.value
            center: Qt.point(inset + control.knobWidth / 2 + travel.value * (control.trackWidth - 2 * inset - control.knobWidth),
                             control.trackHeight / 2)
        }
        FocusRing {
            shown: control.visualFocus
            cornerRadius: control.trackHeight / 2
        }
    }
    contentItem: Label {
        leftPadding: control.trackWidth + (text ? control.spacing : 0)
        text: control.text
        font: control.font
        verticalAlignment: Text.AlignVCenter
    }
}
