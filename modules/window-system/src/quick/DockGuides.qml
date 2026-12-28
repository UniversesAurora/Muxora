// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Effects
import GlassUi
import WindowSystem.Internal

// The squares that tabs can be dropped on, each a small picture of the window
// with the part that they would get, and that part in the window itself.
Item {
    id: root
    required property DockGuideItem dock
    anchors.fill: parent

    component Moving: SpringValue { response: 0.3; tolerance: 0.3; enabled: preview.shown && preview.opacity > 0.2 && !GlassTheme.reduceMotion }
    RoundRect {
        id: preview
        readonly property bool shown: root.dock.preview.width > 0
        // The last one while it fades.
        property rect area
        readonly property rect wanted: root.dock.preview
        onWantedChanged: if (shown) area = wanted
        Moving { id: left; target: preview.area.x }
        Moving { id: top; target: preview.area.y }
        Moving { id: right; target: preview.area.x + preview.area.width }
        Moving { id: bottom; target: preview.area.y + preview.area.height }
        x: left.value
        y: top.value
        width: Math.max(0, right.value - left.value)
        height: Math.max(0, bottom.value - top.value)
        radius: Math.min(12 * GlassTheme.unit, width / 2, height / 2)
        color: Qt.alpha(GlassTheme.accent, 0.18)
        borderWidth: 2
        borderColor: Qt.alpha(GlassTheme.accent, 0.7)
        visible: opacity > 0
        opacity: shown ? 1 : 0
        Behavior on opacity { enabled: !GlassTheme.reduceMotion; NumberAnimation { duration: 120 } }
    }

    Repeater {
        model: root.dock.squares
        RoundRect {
            id: square
            required property var modelData
            required property int index
            readonly property bool chosen: root.dock.selected === index
            readonly property int side: modelData.side // left, right, top, bottom
            readonly property bool across: side === 0 || side === 1
            x: modelData.area.x
            y: modelData.area.y
            width: modelData.area.width
            height: modelData.area.height
            radius: 7 * GlassTheme.unit
            color: chosen ? GlassTheme.accent : GlassTheme.panel
            borderWidth: 1
            borderColor: chosen ? "transparent" : GlassTheme.panelBorder
            scale: chosen ? 1.08 : 1
            Behavior on scale { enabled: !GlassTheme.reduceMotion; NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }
            RectangularShadow {
                z: -1
                anchors.fill: parent
                radius: square.radius
                blur: 10 * GlassTheme.unit
                offset.y: 2 * GlassTheme.unit
                color: Qt.rgba(0, 0, 0, GlassTheme.dark ? 0.4 : 0.18)
            }
            RoundRect {
                id: picture
                readonly property color ink: square.chosen ? GlassTheme.accentLabel : GlassTheme.secondaryLabel
                readonly property real part: square.modelData.slim ? 0.16 : square.modelData.atEdge ? 0.36 : 0.5
                anchors.fill: parent
                anchors.margins: Math.round(square.width / 4.6)
                radius: 3 * GlassTheme.unit
                color: "transparent"
                borderWidth: 1.4 * GlassTheme.unit
                borderColor: ink
                Item {
                    readonly property real inset: 2.6 * GlassTheme.unit
                    readonly property real wide: picture.width - 2 * inset
                    readonly property real high: picture.height - 2 * inset
                    x: inset + (square.side === 1 ? wide - width : 0)
                    y: inset + (square.side === 3 ? high - height : 0)
                    width: square.across ? wide * picture.part : wide
                    height: square.side > 1 ? high * picture.part : high
                    RoundRect { anchors.fill: parent; radius: Math.min(1.2 * GlassTheme.unit, width / 2, height / 2); color: picture.ink }
                }
            }
        }
    }

    RoundRect {
        visible: preview.visible && words.text !== ""
        opacity: preview.opacity
        // Above the squares, which lie around the middle.
        x: Math.max(0, Math.min(root.width - width, preview.area.x + (preview.area.width - width) / 2))
        y: Math.max(preview.area.y + 8 * GlassTheme.unit, preview.area.y + (preview.area.height - height) / 2 - 72 * GlassTheme.unit)
        width: words.implicitWidth + 24 * GlassTheme.unit
        height: 28 * GlassTheme.unit
        radius: height / 2
        color: GlassTheme.panel
        borderWidth: 1
        borderColor: GlassTheme.panelBorder
        Text {
            id: words
            anchors.centerIn: parent
            // It stays while it fades.
            property string latest
            readonly property string now: root.dock.caption
            onNowChanged: if (now !== "") latest = now
            text: latest
            textFormat: Text.PlainText
            color: GlassTheme.label
            font: GlassTheme.fontOf(GlassTheme.Regular)
        }
    }
}
