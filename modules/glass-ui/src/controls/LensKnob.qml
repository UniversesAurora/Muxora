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
    required property real growth // of the lens
    required property point center
    // From the white knob at 0 to the lens at 1; it may swing past them.
    required property real lift
    required property bool held

    // Of what the track lies on; it can only be seen through the lens.
    property color ground: "transparent"
    onHeldChanged: if (held) ground = Surface.under(GlassTheme.window)

    readonly property real shownLift: Math.max(0, Math.min(1, lift))
    readonly property real size: GlassTheme.reduceMotion ? 1 : 1 + (growth - 1) * lift
    width: restWidth * size
    height: restHeight * size
    x: center.x - width / 2
    y: center.y - height / 2
    transform: SlideTransform {
        held: root.held && !GlassTheme.reduceMotion
        position: root.center
        size: Qt.size(root.width, root.height)
    }

    component Shadow: RectangularShadow {
        anchors.fill: parent
        radius: height / 2
        color: Qt.rgba(0, 0, 0, 0.1 * (1 - 0.7 * root.shownLift))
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
        formed: root.shownLift
    }
    RoundRect {
        anchors.fill: parent
        visible: opacity > 0
        opacity: 1 - root.shownLift
        radius: height / 2
        color: "white"
    }
}
