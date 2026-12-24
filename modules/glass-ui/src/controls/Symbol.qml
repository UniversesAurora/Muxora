// SPDX-License-Identifier: MIT
import QtQuick

// An icon by its name in SymbolSet, square.
Text {
    id: root
    required property string name
    property bool filled: false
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
}
