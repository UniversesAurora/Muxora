// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

T.ProgressBar {
    id: control
    implicitWidth: 160 * GlassTheme.unit
    implicitHeight: 8 * GlassTheme.unit
    background: RoundRect {
        radius: height / 2
        color: GlassTheme.ink(0.06)
        // One pixel of the screen.
        borderWidth: 1 / Screen.devicePixelRatio
        borderColor: GlassTheme.ink(0.07)
    }
    contentItem: Item {
        clip: control.indeterminate
        RoundRect {
            id: bar
            property real sweep: 0
            readonly property real length: control.indeterminate ? parent.width * 0.3 : control.visualPosition * parent.width
            x: control.indeterminate ? sweep * (parent.width - length) : control.mirrored ? parent.width - length : 0
            visible: length > 0
            width: Math.max(height, length)
            height: parent.height
            radius: height / 2
            color: control.Window.active ? GlassTheme.accentFill : GlassTheme.inactiveProgress
            SequentialAnimation on sweep {
                running: control.indeterminate && control.visible
                loops: Animation.Infinite
                NumberAnimation { to: 1; duration: 900; easing.type: Easing.InOutSine }
                NumberAnimation { to: 0; duration: 900; easing.type: Easing.InOutSine }
            }
        }
    }
}
