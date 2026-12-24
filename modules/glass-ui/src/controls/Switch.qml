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

    // The knob goes with the pointer from where it was taken, and gives way less
    // and less past the ends.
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
        function pull(reach: real): real {
            const beyond = 0.55 * Math.max(-reach, reach - 1) * control.way
            if (beyond <= 0) return reach
            const most = control.knobHeight / 2
            const given = beyond * most / (beyond + most) / control.way
            return reach < 0 ? -given : 1 + given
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
            const next = along(event.x) - grabbed
            // Small steps are followed at once, longer ones in a short while.
            travel.enabled = travel.value !== travel.target || Math.abs(next - reach) * control.way > GlassTheme.unit
            reach = next
            if (on ? next <= 0 : next >= 1) {
                on = !on
                turned = true
            }
        }
        onReleased: finish(turned ? on : !control.checked)
        onCanceled: finish(control.checked)
        function finish(on: bool) {
            travel.enabled = true
            held = false
            if (on !== control.checked) control.click()
        }
    }
    SpringValue {
        id: travel
        target: mouse.held ? mouse.pull(mouse.reach) : control.checked ? 1 : 0
        response: 0.3
        damping: 1
    }
    SpringValue {
        id: tone
        target: control.shownOn ? 1 : 0
        response: 0.68
        damping: 1
    }
    SpringValue {
        id: lift
        target: mouse.held || control.pressed ? 1 : 0
        response: target ? 0.24 : 0.49
        damping: target ? 0.55 : 0.7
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
                function between(channel: string): real { return offColor[channel] + (onColor[channel] - offColor[channel]) * tone.value }
                color: Qt.rgba(between("r"), between("g"), between("b"), between("a"))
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
            track: backdrop
            material: GlassMaterial.SwitchLens
            restWidth: control.knobWidth
            restHeight: control.knobHeight
            growth: 1.57
            held: mouse.held
            lift: lift.value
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
