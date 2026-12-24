// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

T.CheckBox {
    id: control
    property int controlSize: GlassTheme.Regular
    readonly property real boxSize: GlassTheme.bySize(controlSize, 12, 14, 16, 18)
    readonly property bool marked: checkState !== Qt.Unchecked

    font: GlassTheme.fontOf(controlSize)
    spacing: 6
    implicitWidth: implicitContentWidth
    implicitHeight: Math.max(boxSize, implicitContentHeight)

    indicator: Item {
        y: (control.height - height) / 2
        width: control.boxSize
        height: control.boxSize
        RoundRect {
            id: box
            anchors.fill: parent
            opacity: control.enabled ? 1 : GlassTheme.disabledFill
            radius: GlassTheme.bySize(control.controlSize, 3.5, 4.5, 5.5, 6.5)
            color: !control.marked ? GlassTheme.trackFill
                 : control.Window.active ? GlassTheme.accentFill : GlassTheme.inactiveCheck
            RoundRect {
                anchors.fill: parent
                visible: control.down
                radius: parent.radius
                color: GlassTheme.pressed
            }
        }
        Mark {
            anchors.centerIn: parent
            anchors.alignWhenCentered: false
            visible: control.checkState === Qt.Checked
            width: control.boxSize * 0.5
            height: control.boxSize * 0.47
            thickness: control.boxSize / 8
            color: control.enabled ? "white" : GlassTheme.disabledLabel
            path: "M 0 0.58 L 0.34 1 L 1 0"
        }
        RoundRect {
            anchors.centerIn: parent
            anchors.alignWhenCentered: false
            visible: control.checkState === Qt.PartiallyChecked
            width: control.boxSize * 0.41
            height: control.boxSize / 8
            radius: height / 2
            color: control.enabled ? "white" : GlassTheme.disabledLabel
        }
        FocusRing {
            shown: control.visualFocus
            cornerRadius: box.radius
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
