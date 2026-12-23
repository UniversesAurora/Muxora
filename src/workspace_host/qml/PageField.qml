import QtQuick
import QtQuick.Controls.Basic as Basic

// A line of text on a page.
Basic.TextField {
    id: control
    required property var look
    // What the page holds. The field shows it unless somebody types there.
    property string value
    signal changed(string value)
    onValueChanged: if (!activeFocus) text = value
    onEditingFinished: if (text !== value) changed(text)
    readonly property real unit: look.scale
    font: look.bodyFont
    implicitHeight: look.controlHeight
    implicitWidth: 0
    color: look.colors.text
    placeholderTextColor: look.colors.mutedText
    selectionColor: look.colors.selection
    selectedTextColor: look.colors.selectionText
    leftPadding: 8 * unit
    rightPadding: 8 * unit
    topPadding: 0
    bottomPadding: 0
    verticalAlignment: TextInput.AlignVCenter
    selectByMouse: true
    background: Rectangle {
        radius: 6 * control.unit
        color: control.look.colors.surface
        border.width: control.activeFocus ? 2 * control.unit : control.unit
        border.color: control.activeFocus ? control.look.colors.accent : control.look.colors.border
    }
}
