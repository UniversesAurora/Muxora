import QtQuick
import QtQuick.Controls.Basic as Basic

// A check box on a page, whose text may take several lines.
Basic.CheckBox {
    id: control
    required property var look
    readonly property real unit: look.scale
    font: look.bodyFont
    padding: 0
    indicator: Rectangle {
        y: (label.lineHeightOfOne - height) / 2 + 2 * control.unit
        width: 16 * control.unit
        height: width
        radius: 4 * control.unit
        color: control.checked ? control.look.colors.accent : control.look.colors.surface
        border.width: control.visualFocus ? 2 * control.unit : control.checked ? 0 : control.unit
        border.color: control.visualFocus ? control.look.colors.text : control.look.colors.mutedText
        PageIcon {
            anchors.fill: parent
            visible: control.checked
            name: "check"
            color: control.look.colors.accentText
        }
    }
    contentItem: Text {
        id: label
        readonly property real lineHeightOfOne: metrics.height
        FontMetrics { id: metrics; font: control.font }
        leftPadding: 24 * control.unit
        topPadding: 2 * control.unit
        text: control.text
        font: control.font
        wrapMode: Text.Wrap
        color: control.look.colors.text
    }
}
