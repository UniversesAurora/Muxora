// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

T.RadioButton {
    id: control
    property int controlSize: GlassTheme.Regular
    readonly property real boxSize: GlassTheme.bySize(controlSize, 12, 14, 16, 18)

    font: GlassTheme.fontOf(controlSize)
    spacing: 6 * GlassTheme.unit
    implicitWidth: implicitContentWidth
    implicitHeight: Math.max(boxSize, implicitContentHeight)

    indicator: RoundRect {
        y: (control.height - height) / 2
        width: control.boxSize
        height: control.boxSize
        radius: height / 2
        opacity: control.enabled ? 1 : GlassTheme.disabledFill
        color: !control.checked ? GlassTheme.trackFill
             : control.Window.active ? GlassTheme.accentFill : GlassTheme.inactiveFill
        RoundRect {
            anchors.fill: parent
            visible: control.down
            radius: parent.radius
            color: GlassTheme.pressed
        }
        RoundRect {
            anchors.centerIn: parent
            anchors.alignWhenCentered: false
            visible: control.checked
            width: control.controlSize === GlassTheme.Mini ? 4 * GlassTheme.unit : 5 * GlassTheme.unit
            height: width
            radius: width / 2
            color: control.Window.active ? GlassTheme.accentLabel : GlassTheme.label
        }
        FocusRing {
            shown: control.visualFocus
            cornerRadius: parent.radius
        }
    }
    contentItem: Label {
        leftPadding: control.boxSize + (text ? control.spacing : 0)
        text: control.text
        font: control.font
        verticalAlignment: Text.AlignVCenter
        wrapMode: Text.Wrap
    }
}
