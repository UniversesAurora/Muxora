// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// A menu as iOS has it, which comes out of the round glass button that is its
// parent and lies where the button was. For all others, see Menu.
T.Menu {
    id: control
    required property BackdropItem backdrop
    // On the button; it goes into the menu with it.
    property string symbol: "add"
    property real symbolSize: 14 * GlassTheme.unit
    // The side of the button that the menu keeps to.
    property bool alignRight: false

    readonly property real rowRadius: 17 * GlassTheme.unit
    readonly property real cornerRadius: rowRadius + padding

    popupType: T.Popup.Item
    modal: true
    dim: false
    x: alignRight && parent ? parent.width - width : 0
    margins: 8 * GlassTheme.unit
    padding: 7.5 * GlassTheme.unit
    font: GlassTheme.fontOf(GlassTheme.Regular)
    implicitWidth: Math.max(190 * GlassTheme.unit, Math.ceil(contentItem.implicitWidth + 2 * padding))
    implicitHeight: Math.ceil(contentItem.implicitHeight + 2 * padding)
    height: Math.min(implicitHeight, (parent?.Window.height ?? 1e6) - 2 * margins)
    delegate: DropMenuItem {}

    enter: null
    // Until it is a button again.
    exit: Transition { PauseAnimation { duration: GlassTheme.reduceMotion ? 250 : 600 } }
    onAboutToShow: {
        const right = parent.mapToItem(parent.parent, parent.width, 0).x
        morph.pressedScale = (right - parent.mapToItem(parent.parent, 0, 0).x) / parent.width
    }
    Binding {
        target: control.parent
        property: "opacity"
        value: 0
        when: control.visible
    }

    component DropGlass: GlassGroup {
        id: glass
        property bool hasMenu: true
        property bool hasButton: true
        anchors.fill: parent
        anchors.margins: -120 * GlassTheme.unit
        backdrop: control.backdrop
        dark: GlassTheme.dark
        opaqueness: GlassTheme.opaqueness
        unit: GlassTheme.unit
        softness: morph.moving ? morph.softness : -1
        Glass {
            group: glass
            visible: glass.hasMenu
            x: morph.menuRect.x - glass.x
            y: morph.menuRect.y - glass.y
            width: morph.menuRect.width
            height: morph.menuRect.height
            radius: morph.menuRadius
        }
        Glass {
            group: glass
            visible: glass.hasButton
            x: morph.buttonRect.x - glass.x
            y: morph.buttonRect.y - glass.y
            width: morph.buttonRect.width
            height: morph.buttonRect.height
            radius: morph.buttonRadius
        }
    }

    MenuMorph {
        id: morph
        open: control.opened
        still: GlassTheme.reduceMotion
        unit: GlassTheme.unit * 13 / 17 // The text of a menu here and in iOS.
        corner: control.cornerRadius
        menuPlace: Qt.rect(0, 0, control.width, control.height)
        buttonPlace: Qt.rect(-control.x, -control.y, control.parent?.width ?? 0, control.parent?.height ?? 0)
    }

    contentItem: MenuList {
        id: list
        open: control.opened
        implicitWidth: {
            let widest = 0
            for (let index = 0; index < control.count; ++index)
                widest = Math.max(widest, control.itemAt(index)?.implicitWidth ?? 0)
            return widest
        }
        model: control.contentModel
        currentIndex: control.currentIndex
        gap: 16 * GlassTheme.unit
        opacity: morph.moving ? 1 : morph.menuShown
        // Where it is drawn on the way, for the pointer.
        transform: [
            Translate { x: control.padding - control.width / 2; y: control.padding },
            Scale { xScale: morph.menuScale; yScale: morph.menuScale },
            Translate { x: morph.menuRect.x + morph.menuRect.width / 2 - control.padding; y: morph.menuRect.y - control.padding }
        ]
    }

    background: Item {
        // The glass of the button turns into that of the menu. As in iOS, a
        // little more shows through both halfway.
        DropGlass {
            visible: opacity > 0
            opacity: morph.buttonGlass
            shortSide: Math.min(morph.buttonPlace.width, morph.buttonPlace.height)
            hasMenu: !morph.still
        }
        DropGlass {
            id: drops
            opacity: morph.menuGlass
            shortSide: Math.min(control.width, control.height)
            hasButton: morph.moving && !morph.still
        }
        Symbol {
            id: symbol
            x: morph.buttonPlace.x + (morph.buttonPlace.width - width) / 2
            y: morph.buttonPlace.y + (morph.buttonPlace.height - height) / 2
            name: control.symbol
            size: control.symbolSize
            opacity: morph.moving ? 1 : morph.buttonShown
            color: GlassTheme.glassLabel
        }
        // On the way both are drawn as seen through the glass.
        LiveLayer {
            id: rowsLayer
            sourceItem: morph.moving ? list : null
            hideSource: true
            sourceRect: Qt.rect(-control.padding, -control.padding, control.width, control.height)
            mipmap: true
            visible: false
        }
        LiveLayer {
            id: symbolLayer
            readonly property real room: 8 * GlassTheme.unit // for its blur
            sourceItem: morph.moving ? symbol : null
            hideSource: true
            sourceRect: Qt.rect(-room, -room, symbol.width + 2 * room, symbol.height + 2 * room)
            mipmap: true
            visible: false
        }
        ShaderEffect {
            anchors.fill: drops
            visible: morph.moving
            fragmentShader: "qrc:/glass-ui/shaders/drops.frag.qsb"
            property Item field: drops
            property Item rows: rowsLayer
            property Item symbol: symbolLayer
            function onDrops(rect: rect): rect { return Qt.rect(rect.x - drops.x, rect.y - drops.y, rect.width, rect.height) }
            property rect menuRect: onDrops(morph.menuRect)
            property rect buttonRect: onDrops(morph.buttonRect)
            property size extent: Qt.size(width, height)
            property size menuSize: Qt.size(control.width, control.height)
            property size symbolSize: Qt.size(symbolLayer.sourceRect.width, symbolLayer.sourceRect.height)
            property real menuScale: morph.menuScale
            property real menuShown: morph.menuShown
            property real menuBlur: morph.menuBlur
            property real buttonScale: morph.buttonScale
            property real buttonShown: morph.buttonShown
            property real buttonBlur: morph.buttonBlur
            property real lensScale: morph.lensScale
            property real lensHeight: morph.lensHeight
            property real lensAmount: morph.lensAmount
        }
    }
}
