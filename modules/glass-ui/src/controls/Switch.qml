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
    readonly property real inset: (trackHeight - knobHeight) / 2
    readonly property real way: trackWidth - 2 * inset - knobWidth // of the knob
    // What the switch shows: while it is held, its color changes when the knob
    // gets to the other end, and the value only on the release.
    readonly property bool shownOn: mouse.held ? mouse.on : checked

    font: GlassTheme.fontOf(controlSize)
    spacing: 8 * GlassTheme.unit
    implicitWidth: trackWidth + (text ? spacing + implicitContentWidth : 0)
    implicitHeight: Math.max(trackHeight, implicitContentHeight)
    Accessible.role: Accessible.Switch

    // The knob goes with the pointer from where it was taken.
    MouseArea {
        id: mouse
        property real grabbed: 0 // position of the pointer when the knob was at 0
        property real reach: 0   // of the knob: 0 and 1 are the ends
        property bool held: false
        property bool on: false
        property bool turned: false
        anchors.fill: parent
        preventStealing: true
        function along(x: real): real { return (control.mirrored ? -x : x) / control.way }
        function place(): real {
            const end = Math.max(0, Math.min(1, reach))
            return end + knob.pull((reach - end) * control.way) / control.way
        }
        onPressed: event => {
            control.forceActiveFocus(Qt.MouseFocusReason)
            on = control.checked
            turned = false
            reach = travel.value
            grabbed = along(event.x) - reach
            held = true
        }
        onPositionChanged: event => {
            reach = along(event.x) - grabbed
            if (on ? reach <= 0 : reach >= 1) {
                on = !on
                turned = true
            }
        }
        onReleased: event => finish(turned ? on : contains(Qt.point(event.x, event.y)) ? !control.checked : control.checked)
        onCanceled: finish(control.checked)
        function finish(on: bool) {
            held = false
            if (on !== control.checked) control.click()
        }
    }
    SpringValue {
        id: travel
        enabled: !GlassTheme.reduceMotion || mouse.held
        target: mouse.held ? mouse.place() : control.checked ? 1 : 0
        response: 0.3
        damping: 1
    }
    SpringValue {
        id: tone
        enabled: !GlassTheme.reduceMotion
        target: control.shownOn ? 1 : 0
        response: target ? 0.68 : 0.4
        tolerance: 0.001
        damping: 1
    }

    indicator: Item {
        y: (control.height - height) / 2
        width: control.trackWidth
        height: control.trackHeight
        GlassBackdrop {
            id: backdrop
            anchors.fill: parent
            anchors.margins: -room
            // For the lens past an end.
            readonly property real room: 24 * GlassTheme.unit
            RoundRect {
                id: track
                x: backdrop.room
                y: backdrop.room
                width: control.trackWidth
                height: control.trackHeight
                radius: height / 2
                opacity: control.enabled ? 1 : GlassTheme.disabledFill
                readonly property color onColor: control.Window.active ? GlassTheme.accentFill : GlassTheme.inactiveFill
                readonly property color offColor: GlassTheme.trackFill
                // The color comes in from the left as a long, soft edge: a
                // ramp of 8 widths of the track, which moves by 9.
                function colorAt(share: real): color {
                    const on = Math.max(0, Math.min(1, (9 * tone.value - share) / 8))
                    const between = channel => offColor[channel] + (onColor[channel] - offColor[channel]) * on
                    return Qt.rgba(between("r"), between("g"), between("b"), between("a"))
                }
                color: colorAt(control.mirrored ? 1 : 0)
                farColor: colorAt(control.mirrored ? 0 : 1)
                RoundRect {
                    anchors.fill: parent
                    visible: knob.lift > 0
                    opacity: knob.lift
                    radius: parent.radius
                    color: GlassTheme.pressed
                }
            }
        }
        LensKnob {
            id: knob
            track: backdrop
            material: GlassMaterial.SwitchLens
            restWidth: control.knobWidth
            restHeight: control.knobHeight
            enlargement: 1.57
            held: mouse.held || control.pressed
            center: Qt.point(control.inset + control.knobWidth / 2 + (control.mirrored ? 1 - travel.value : travel.value) * control.way,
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
