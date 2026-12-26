// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Effects
import GlassUi

// The knob of a slider or a switch: white at rest, a glass lens over its
// track while held.
Item {
    id: root
    required property BackdropItem track
    required property int material
    required property real restWidth
    required property real restHeight
    required property real enlargement // of the lens
    required property point center
    required property bool held

    // Of what the track lies on; it can only be seen through the lens.
    property color ground: "transparent"
    onHeldChanged: if (held) ground = Surface.under(GlassTheme.window)

    // From the white knob at 0 to the lens at 1.
    readonly property real lift: Math.max(0, Math.min(1, lens.glass))
    // How far the knob goes past an end when it is pulled `beyond` it: less
    // and less.
    function pull(beyond: real): real {
        const most = restHeight / 2
        const given = 0.55 * Math.abs(beyond)
        return Math.sign(beyond) * given * most / (given + most)
    }

    width: lens.restSize.width + (lens.heldSize.width - lens.restSize.width) * lens.growth
    height: lens.restSize.height + (lens.heldSize.height - lens.restSize.height) * lens.growth
    x: center.x - width / 2
    y: center.y - height / 2
    transform: LensTransform {
        id: lens
        held: root.held
        stretches: !GlassTheme.reduceMotion
        position: root.center
        restSize: Qt.size(root.restWidth, root.restHeight)
        readonly property real enlargement: GlassTheme.reduceMotion ? 1 : root.enlargement
        heldSize: Qt.size(root.restWidth * enlargement, root.restHeight * enlargement)
    }

    component Shadow: RectangularShadow {
        anchors.fill: parent
        radius: height / 2
        color: Qt.rgba(0, 0, 0, 0.1 * (1 - 0.7 * root.lift))
    }
    Shadow { blur: 12 * GlassTheme.unit; offset.y: 3 * GlassTheme.unit }
    Shadow { blur: 2 * GlassTheme.unit; offset.y: 1 * GlassTheme.unit }
    Glass {
        anchors.fill: parent
        backdrop: root.track
        material: root.material
        dark: GlassTheme.dark
        unit: GlassTheme.unit
        ground: root.ground
        formed: Math.max(0, lens.glass) // it swings past the finished glass
    }
    RoundRect {
        anchors.fill: parent
        visible: opacity > 0
        opacity: 1 - root.lift
        radius: height / 2
        color: "white"
    }
}
