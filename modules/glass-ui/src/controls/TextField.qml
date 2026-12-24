// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T

T.TextField {
    id: control
    property int controlSize: GlassTheme.Regular
    property real cornerRadius: Math.min(height / 2, GlassTheme.fieldRadiusOf(controlSize))

    font: GlassTheme.fontOf(controlSize)
    implicitWidth: 160
    implicitHeight: GlassTheme.heightOf(controlSize)
    padding: 0
    leftPadding: 7
    rightPadding: 7
    verticalAlignment: TextInput.AlignVCenter
    color: enabled ? GlassTheme.label : GlassTheme.disabledLabel
    placeholderTextColor: GlassTheme.secondaryLabel
    selectionColor: activeFocus ? GlassTheme.selectedText : GlassTheme.inactiveSelection
    selectedTextColor: color
    T.ContextMenu.menu: TextMenu { editor: control }

    background: FieldFrame {
        field: control
        cornerRadius: control.cornerRadius
    }
    Text {
        x: control.leftPadding
        width: control.availableWidth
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
