// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

T.TextField {
    id: control
    property int controlSize: GlassTheme.Regular
    property BackdropItem backdrop
    property real cornerRadius: Math.min(height / 2, GlassTheme.fieldRadiusOf(controlSize))
    property bool invalid: false

    font: GlassTheme.fontOf(controlSize)
    implicitWidth: 160 * GlassTheme.unit
    implicitHeight: GlassTheme.heightOf(controlSize)
    padding: 0
    leftPadding: 7 * GlassTheme.unit
    rightPadding: 7 * GlassTheme.unit
    verticalAlignment: TextInput.AlignVCenter
    color: enabled ? GlassTheme.label : GlassTheme.disabledLabel
    placeholderTextColor: GlassTheme.secondaryLabel
    selectionColor: activeFocus ? GlassTheme.selectedText : GlassTheme.inactiveSelection
    selectedTextColor: color
    cursorDelegate: Caret { editor: control }
    T.ContextMenu.menu: TextMenu { editor: control }

    background: FieldFrame {
        field: control
        cornerRadius: control.cornerRadius
        backdrop: control.backdrop
        invalid: control.invalid
    }
    TextPointer { editor: control }
    Text {
        x: control.leftPadding
        width: control.width - control.leftPadding - control.rightPadding
        height: control.height
        visible: !control.length && !control.preeditText
        text: control.placeholderText
        font: control.font
        color: control.placeholderTextColor
        horizontalAlignment: control.horizontalAlignment
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
}
