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

    readonly property real knobWidth: 20 * GlassTheme.unit
    readonly property real knobHeight: 16 * GlassTheme.unit
    readonly property real travel: width - knobWidth
    readonly property real knobMiddle: knobWidth / 2 + place.value * travel

    implicitWidth: 160 * GlassTheme.unit
    implicitHeight: 16 * GlassTheme.unit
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

    // The knob covers the end of the bar, which still reaches the end of the
    // track with it.
    component AtEnd: SpringValue {
        response: 0.05
        damping: 1
    }
    AtEnd { id: empty; target: place.value <= 0 ? 1 : 0 }
    AtEnd { id: full; target: place.value >= 1 ? 1 : 0 }
    readonly property real barEnd: knobMiddle + (full.value - empty.value) * knobWidth / 2

    background: GlassBackdrop {
        id: backdrop
        x: -12 * GlassTheme.unit
        y: (control.height - 16 * GlassTheme.unit) / 2 - 12 * GlassTheme.unit
        width: control.width + 24 * GlassTheme.unit
        height: 40 * GlassTheme.unit
        Item {
            x: 12 * GlassTheme.unit
            y: 12 * GlassTheme.unit
            width: control.width
            height: 16 * GlassTheme.unit
            RoundRect {
                y: 5 * GlassTheme.unit
                width: parent.width
                height: 6 * GlassTheme.unit
                radius: 3 * GlassTheme.unit
                opacity: control.enabled ? 1 : GlassTheme.disabledFill
                color: GlassTheme.trackFill
            }
            RoundRect {
                x: control.mirrored ? control.barEnd : 0
                y: 5 * GlassTheme.unit
                objectName: "bar"
                width: control.mirrored ? control.width - x : control.barEnd
                height: 6 * GlassTheme.unit
                radius: 3 * GlassTheme.unit
                visible: control.enabled
                color: control.Window.active ? GlassTheme.accentFill : GlassTheme.inactiveFill
                RoundRect {
                    anchors.fill: parent
                    visible: knob.lift > 0
                    opacity: knob.lift
                    radius: 3 * GlassTheme.unit
                    color: GlassTheme.ink(0.098)
                }
            }
            Repeater {
                model: control.ticks
                RoundRect {
                    required property int index
                    x: control.knobWidth / 2 + (control.ticks > 1 ? index / (control.ticks - 1) : 0) * control.travel - GlassTheme.unit
                    y: 14 * GlassTheme.unit
                    width: 2 * GlassTheme.unit
                    height: 2 * GlassTheme.unit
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
