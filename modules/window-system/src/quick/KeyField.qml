// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// A field that takes the keys pressed in it instead of text, and clears with
// Backspace or its button.
KeySequenceCapture {
    id: control
    property BackdropItem backdrop
    property real cornerRadius: GlassTheme.fieldRadiusOf(GlassTheme.Regular)
    readonly property real unit: GlassTheme.unit
    implicitWidth: 160 * unit
    implicitHeight: GlassTheme.heightOf(GlassTheme.Regular)
    Accessible.role: Accessible.EditableText
    Accessible.description: displayText

    function empty() {
        sequence = ""
        edited()
    }

    FieldFrame {
        anchors.fill: parent
        field: control
        cornerRadius: control.cornerRadius
        backdrop: control.backdrop
    }
    Label {
        x: 7 * control.unit
        width: clear.x - x
        height: parent.height
        text: control.displayText || (control.activeFocus ? qsTranslate("WindowSystem", "Type Shortcut") : qsTranslate("WindowSystem", "None"))
        color: control.displayText ? GlassTheme.label : GlassTheme.secondaryLabel
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    Symbol {
        id: clear
        x: parent.width - width - 5 * control.unit
        anchors.verticalCenter: parent.verticalCenter
        visible: control.sequence !== ""
        name: "error"
        filled: true
        size: 15 * control.unit
        color: area.pressed ? GlassTheme.label : GlassTheme.secondaryLabel
        Accessible.ignored: false
        Accessible.role: Accessible.Button
        Accessible.name: qsTranslate("WindowSystem", "Clear")
        Accessible.onPressAction: control.empty()
        MouseArea {
            id: area
            anchors.fill: parent
            anchors.margins: -3 * control.unit
            onClicked: {
                control.forceActiveFocus(Qt.MouseFocusReason)
                control.empty()
            }
        }
    }
}
