// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// A horizontal slider.
T.Slider {
    id: control
    // Marks under the track, evenly from end to end.
    property int ticks: 0
    // Whether the knob is held.
    readonly property bool held: mouse.pressed

    readonly property real knobWidth: 20
    readonly property real knobHeight: 16
    readonly property real travel: width - knobWidth
    readonly property real knobMiddle: knobWidth / 2 + place.value * travel

    implicitWidth: 160
    implicitHeight: 16
    // A press on the track takes the knob there at once, so the mouse is
    // handled here; the template keeps the keys and the wheel.
    MouseArea {
        id: mouse
        property real grab: 0 // from the middle of the knob
        anchors.fill: parent
        preventStealing: true
        function follow(x: real) {
            const share = Math.max(0, Math.min(1, (x - grab - control.knobWidth / 2) / control.travel))
            const value = control.valueAt(control.mirrored ? 1 - share : share)
            if (value === control.value) return
            ControlValue.set(control, "value", value)
            control.moved()
        }
        onPressed: event => {
            control.forceActiveFocus(Qt.MouseFocusReason)
            const from = event.x - control.knobMiddle
            const onKnob = Math.abs(from) <= control.knobWidth / 2
            grab = onKnob ? from : 0
            place.enabled = !onKnob && !GlassTheme.reduceMotion
            if (!onKnob) follow(event.x)
        }
        onPositionChanged: event => follow(event.x)
    }
    SpringValue {
        id: place
        target: control.visualPosition
        enabled: false
        response: 0.27
        damping: 1
        tolerance: 0.002
        onValueChanged: if (value === target) enabled = false
    }

    background: GlassBackdrop {
        id: backdrop
        x: -12
        y: (control.height - 16) / 2 - 12
        width: control.width + 24
        height: 40
        Item {
            x: 12
            y: 12
            width: control.width
            height: 16
            RoundRect {
                y: 5
                width: parent.width
                height: 6
                radius: 3
                opacity: control.enabled ? 1 : GlassTheme.disabledFill
                color: GlassTheme.trackFill
            }
            RoundRect {
                x: control.mirrored ? control.knobMiddle : 0
                y: 5
                width: control.mirrored ? control.width - x : control.knobMiddle
                height: 6
                radius: 3
                visible: control.enabled
                color: control.Window.active ? GlassTheme.accentFill : GlassTheme.inactiveSlider
                RoundRect {
                    anchors.fill: parent
                    visible: knob.lift > 0
                    opacity: knob.lift
                    radius: 3
                    color: GlassTheme.ink(0.098)
                }
            }
            Repeater {
                model: control.ticks
                RoundRect {
                    required property int index
                    x: control.knobWidth / 2 + (control.ticks > 1 ? index / (control.ticks - 1) : 0) * control.travel - 1
                    y: 14
                    width: 2
                    height: 2
                    radius: 1
                    color: GlassTheme.tertiaryLabel
                }
            }
        }
    }
    handle: LensKnob {
        id: knob
        track: backdrop
        material: GlassMaterial.SliderLens
        restWidth: control.knobWidth
        restHeight: control.knobHeight
        growth: 1.25
        held: control.held
        lift: control.held ? 1 : 0
        Behavior on lift {
            NumberAnimation {
                duration: 144
                easing.type: Easing.BezierSpline
                easing.bezierCurve: [0.275, 0.240, 0.437, 0.912, 1, 1]
            }
        }
        center: Qt.point(control.knobMiddle, control.height / 2)
        FocusRing {
            shown: control.visualFocus
            cornerRadius: parent.height / 2
        }
    }
}
