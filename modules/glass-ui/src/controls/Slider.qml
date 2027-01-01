// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// A horizontal slider.
T.Slider {
    id: control
    // Marks under the track, evenly from end to end.
    property int ticks: 0
    // Of the track, where the colors say what a place on it means.
    property Gradient colors: null
    // Whether the knob is held.
    readonly property bool held: mouse.pressed

    readonly property real knobWidth: 20 * GlassTheme.unit
    readonly property real knobHeight: 16 * GlassTheme.unit
    readonly property real knobMiddle: trackStart + knobWidth / 2 + place.value * (trackLength - knobWidth)

    // Pulled past an end, the track goes along a little, longer and thinner.
    readonly property real trackLength: width + 0.73 * Math.abs(pulled.value)
    readonly property real trackStart: 0.77 * pulled.value - (trackLength - width) / 2
    readonly property real trackHeight: (6 - 4 * Math.min(1, Math.abs(pulled.value) / (knobHeight / 2))) * GlassTheme.unit

    implicitWidth: 160 * GlassTheme.unit
    implicitHeight: 16 * GlassTheme.unit
    function accessibleIncreaseAction() { if (enabled) { increase(); moved() } }
    function accessibleDecreaseAction() { if (enabled) { decrease(); moved() } }
    // A press on the track takes the knob there at once, so the mouse is
    // handled here; the template keeps the keys and the wheel.
    MouseArea {
        id: mouse
        property real grab: 0   // from the middle of the knob
        property real beyond: 0 // how far it is past an end
        anchors.fill: parent
        preventStealing: true
        function follow(x: real) {
            const way = control.width - control.knobWidth
            const along = x - grab - control.knobWidth / 2
            const share = Math.max(0, Math.min(1, along / way))
            beyond = along - share * way
            const value = control.valueAt(control.mirrored ? 1 - share : share)
            if (value === control.value) return
            ControlValue.set(control, "value", value)
            control.moved()
        }
        function letGo() {
            pulled.enabled = true
            beyond = 0
        }
        onPressed: event => {
            pulled.enabled = false
            control.forceActiveFocus(Qt.MouseFocusReason)
            const from = event.x - control.knobMiddle
            const onKnob = Math.abs(from) <= control.knobWidth / 2
            grab = onKnob ? from : 0
            place.enabled = !onKnob && !GlassTheme.reduceMotion
            if (!onKnob) follow(event.x)
        }
        onPositionChanged: event => follow(event.x)
        onReleased: letGo()
        onCanceled: letGo()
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

    SpringValue {
        id: pulled
        target: GlassTheme.reduceMotion ? 0 : knob.pull(mouse.beyond)
        response: 0.4
        damping: 1
    }

    // The bar ends below the middle of the knob, but reaches the ends of the
    // track with it: over the last bit of the way it goes there.
    readonly property real barLength: {
        const share = place.value
        const covered = knobWidth * Math.min(1, Math.min(share, 1 - share) / 0.02)
        return covered / 2 + share * (trackLength - covered)
    }

    background: GlassBackdrop {
        id: backdrop
        // For the lens past an end.
        readonly property real room: 20 * GlassTheme.unit
        x: -room
        y: (control.height - 16 * GlassTheme.unit) / 2 - room
        width: control.width + 2 * room
        height: 16 * GlassTheme.unit + 2 * room
        Item {
            x: backdrop.room
            y: backdrop.room
            width: control.width
            height: 16 * GlassTheme.unit
            RoundRect {
                id: track
                x: control.trackStart
                y: 8 * GlassTheme.unit - height / 2
                width: control.trackLength
                height: control.trackHeight
                radius: height / 2
                opacity: control.enabled ? 1 : GlassTheme.disabledFill
                color: GlassTheme.trackFill
                Rectangle {
                    anchors.fill: parent
                    visible: control.colors
                    radius: parent.radius
                    gradient: control.colors
                }
            }
            RoundRect {
                x: track.x + (control.mirrored ? control.barLength : 0)
                y: track.y
                objectName: "bar"
                width: control.mirrored ? track.width - control.barLength : control.barLength
                height: track.height
                radius: track.radius
                visible: control.enabled && !control.colors
                color: control.Window.active ? GlassTheme.accentFill : GlassTheme.inactiveFill
                RoundRect {
                    anchors.fill: parent
                    visible: knob.lift > 0
                    opacity: knob.lift
                    radius: parent.radius
                    color: GlassTheme.ink(0.098)
                }
            }
            Repeater {
                model: control.ticks
                RoundRect {
                    required property int index
                    x: control.knobWidth / 2 + (control.ticks > 1 ? index / (control.ticks - 1) : 0) * (control.width - control.knobWidth) - GlassTheme.unit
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
        enlargement: 1.25
        held: control.held
        center: Qt.point(control.knobMiddle, control.height / 2)
        FocusRing {
            shown: control.visualFocus
            cornerRadius: parent.height / 2
        }
    }
}
