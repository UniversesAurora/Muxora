// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// The bar of a command panel, to type in.
TextField {
    id: root
    required property CommandPanel panel
    objectName: "PanelSearch"
    focus: true
    leftPadding: 54 * GlassTheme.unit
    rightPadding: 24 * GlassTheme.unit
    font: ControlFont.sized(GlassTheme.baseFont, 20 * GlassTheme.unit)
    placeholderText: panel.placeholder
    Accessible.name: panel.title || placeholderText
    background: null
    onTextChanged: panel.search(text)
    onAccepted: panel.accept()
    Symbol {
        x: 22 * GlassTheme.unit
        anchors.verticalCenter: parent.verticalCenter
        name: "search"
        size: 20 * GlassTheme.unit
        color: GlassTheme.secondaryLabel
    }
}
