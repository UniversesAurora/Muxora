// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Shapes
import QtQuick.Templates as T
import GlassUi

// One of some colors, or any other, as macOS lets one choose its accent color.
Row {
    id: root
    // Each with a label, a value and a color.
    property var colors: []
    // The value of one of them, or "#rrggbb".
    property string value
    signal chosen(value: string)
    readonly property bool own: !colors.some(color => color.value === value)

    spacing: 8 * GlassTheme.unit
    Accessible.role: Accessible.Grouping

    component Dot: T.AbstractButton {
        id: dot
        property color color
        width: 16 * GlassTheme.unit
        height: width
        focusPolicy: Qt.TabFocus
        Accessible.role: Accessible.RadioButton
        Accessible.name: text
        Accessible.checked: checked
        Keys.onLeftPressed: nextItemInFocusChain(false).forceActiveFocus(Qt.BacktabFocusReason)
        Keys.onRightPressed: nextItemInFocusChain().forceActiveFocus(Qt.TabFocusReason)
        ToolTip {
            visible: dot.hovered
            text: dot.text
        }
        background: RoundRect {
            radius: height / 2
            color: dot.color
            borderWidth: 1
            borderColor: GlassTheme.ink(0.1)
            RoundRect {
                anchors.fill: parent
                visible: dot.down
                radius: parent.radius
                color: GlassTheme.pressed
            }
            // Around the one that is chosen.
            RoundRect {
                anchors.fill: parent
                anchors.margins: -3 * GlassTheme.unit
                visible: dot.checked
                radius: height / 2
                color: "transparent"
                borderWidth: 2 * GlassTheme.unit
                borderColor: dot.color
            }
            FocusRing {
                shown: dot.visualFocus
                cornerRadius: parent.radius
            }
        }
    }

    Repeater {
        model: root.colors
        Dot {
            id: swatch
            required property var modelData
            objectName: "ColorDot/" + modelData.value
            text: modelData.label
            color: modelData.color
            checked: modelData.value === root.value
            onClicked: root.chosen(modelData.value)
            // The one that is not a color of its own but that of the system.
            contentItem: Item {
                Symbol {
                    visible: swatch.modelData.value === "system"
                    x: (parent.width - width) / 2
                    y: (parent.height - height) / 2
                    name: "computer"
                    filled: true
                    size: 10 * GlassTheme.unit
                    color: GlassTheme.onColor(swatch.color)
                }
            }
        }
    }
    Dot {
        id: other
        objectName: "ColorDot/other"
        text: qsTr("Another color…")
        checked: root.own
        color: root.own ? root.value : GlassTheme.accent
        onClicked: panel.open()
        contentItem: Shape {
            visible: !root.own
            preferredRendererType: Shape.CurveRenderer
            ShapePath {
                strokeColor: "transparent"
                fillGradient: ConicalGradient {
                    centerX: other.width / 2
                    centerY: other.height / 2
                    GradientStop { position: 0; color: "#ff383c" }
                    GradientStop { position: 0.17; color: "#ff2d92" }
                    GradientStop { position: 0.34; color: "#7a4dff" }
                    GradientStop { position: 0.5; color: "#0a84ff" }
                    GradientStop { position: 0.67; color: "#34c759" }
                    GradientStop { position: 0.84; color: "#ffcc00" }
                    GradientStop { position: 1; color: "#ff383c" }
                }
                PathAngleArc {
                    centerX: other.width / 2
                    centerY: other.height / 2
                    radiusX: other.width / 2
                    radiusY: radiusX
                    sweepAngle: 360
                }
            }
        }
        ColorPanel {
            id: panel
            onAboutToShow: take(root.own ? root.value : GlassTheme.accent)
            onPicked: color => root.chosen(color)
        }
    }
}
