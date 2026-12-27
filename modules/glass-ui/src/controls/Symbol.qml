// SPDX-License-Identifier: MIT
import QtQuick

// An icon by its name in SymbolSet, square. It fills its square exactly at any
// size. On a ground of its own it needs x and y for the middle: centerIn rounds
// both sizes, and one pixel beside the middle is seen there.
Item {
    id: root
    required property string name
    property bool filled: false
    property bool shaded: false // a tint of the colour within the outline
    property real size: 16 * GlassTheme.unit
    property color color: enabled ? GlassTheme.label : GlassTheme.disabledLabel
    readonly property string character: SymbolSet.characters[name] ?? ""

    onNameChanged: if (name !== "" && !(name in SymbolSet.characters)) console.warn("There is no symbol", name)
    width: size
    height: size
    Accessible.ignored: true

    // Fonts only have whole sizes, and whole heights above the line. At this
    // one the square of the characters has both.
    component Character: Text {
        text: root.character
        font.pixelSize: 64
        scale: root.size / font.pixelSize
        transformOrigin: Item.TopLeft
        color: root.color
        renderType: Text.CurveRendering
        textFormat: Text.PlainText
        Accessible.ignored: true
    }
    Loader {
        active: root.shaded
        opacity: 0.25
        sourceComponent: Character { font.family: SymbolSet.areas }
    }
    Character { font.family: root.filled ? SymbolSet.filled : SymbolSet.outline }
}
