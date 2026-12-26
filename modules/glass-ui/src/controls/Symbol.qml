// SPDX-License-Identifier: MIT
import QtQuick

// An icon by its name in SymbolSet, square.
Text {
    id: root
    required property string name
    property bool filled: false
    property bool shaded: false // a tint of the colour within the outline
    property real size: 16 * GlassTheme.unit

    text: SymbolSet.characters[name] ?? ""
    onNameChanged: if (name !== "" && text === "") console.warn("There is no symbol", name)
    width: size
    height: size
    font.family: filled ? SymbolSet.filled : SymbolSet.outline
    font.pixelSize: size
    color: enabled ? GlassTheme.label : GlassTheme.disabledLabel
    renderType: Text.CurveRendering
    textFormat: Text.PlainText
    Accessible.ignored: true
    Loader {
        active: root.shaded
        z: -1
        opacity: 0.25
        sourceComponent: Text {
            text: root.text
            font.family: SymbolSet.areas
            font.pixelSize: root.size
            color: root.color
            renderType: Text.CurveRendering
            textFormat: Text.PlainText
            Accessible.ignored: true
        }
    }
}
