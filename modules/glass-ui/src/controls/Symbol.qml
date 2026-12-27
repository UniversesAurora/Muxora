// SPDX-License-Identifier: MIT
import QtQuick

// An icon by its name in SymbolSet (a symbol, an "os/..." logo, or a local or
// provider image URL), square. It fills its square exactly at any size. On a
// ground of its own it needs x and y for the middle: centerIn rounds both
// sizes, and one pixel beside the middle is seen there.
Item {
    id: root
    required property string name
    property bool filled: false
    property bool shaded: false // a tint of the colour within the outline; ignored for logos and images
    property real size: 16 * GlassTheme.unit
    readonly property bool isImage: SymbolSet.isImage(name)
    readonly property bool isLogo: SymbolSet.isLogo(name)
    readonly property color brand: SymbolSet.logoColor(name)
    readonly property color ownColor: !enabled ? GlassTheme.disabledLabel
        : brand.a > 0 ? brand : GlassTheme.label
    property color color: ownColor
    readonly property string character: isLogo ? SymbolSet.logos[name.slice(3)].character
        : (SymbolSet.characters[name] ?? "")
    readonly property bool fromLogoFont: isLogo && !SymbolSet.logos[name.slice(3)].phosphor

    onNameChanged: if (name !== "" && !SymbolSet.has(name)) console.warn("There is no symbol", name)
    width: size
    height: size
    Accessible.ignored: true

    // Fonts only have whole sizes, and whole heights above the line. At this
    // one the square of the characters has both. Logos from font-logos vary in
    // width and height, so they are fitted and centered inside the square.
    component Character: Text {
        text: root.character
        font.pixelSize: 64
        readonly property real extent: root.fromLogoFont ? Math.max(implicitWidth, implicitHeight, font.pixelSize) : font.pixelSize
        scale: root.size / extent
        x: root.fromLogoFont ? (root.size - implicitWidth * scale) / 2 : 0
        y: root.fromLogoFont ? (root.size - implicitHeight * scale) / 2 : 0
        transformOrigin: Item.TopLeft
        color: root.color
        renderType: Text.CurveRendering
        textFormat: Text.PlainText
        Accessible.ignored: true
    }
    Loader {
        active: !root.isImage && !root.isLogo && root.shaded
        opacity: 0.25
        sourceComponent: Character { font.family: SymbolSet.areas }
    }
    Character {
        visible: !root.isImage && root.character !== ""
        font.family: root.fromLogoFont ? SymbolSet.logoFont
            : (root.filled || root.isLogo) ? SymbolSet.filled : SymbolSet.outline
    }
    Loader {
        anchors.fill: parent
        active: root.isImage
        sourceComponent: Image {
            source: root.name
            // Logical pixels: QQuickImageBase multiplies sourceSize by the
            // window's devicePixelRatio for requestedSize and reloads when DPR
            // changes.
            sourceSize: Qt.size(Math.max(1, Math.round(root.size)), Math.max(1, Math.round(root.size)))
            fillMode: Image.PreserveAspectFit
            smooth: true
            asynchronous: true
            opacity: root.enabled ? 1 : GlassTheme.disabledFill
            Accessible.ignored: true
        }
    }
}
