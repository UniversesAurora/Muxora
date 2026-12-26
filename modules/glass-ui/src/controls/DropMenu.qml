// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Effects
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
    exit: Transition { PauseAnimation { duration: 600 } }
    Binding {
        target: control.parent
        property: "opacity"
        value: 0
        when: control.visible
    }

    MenuMorph {
        id: morph
        open: control.opened
        still: GlassTheme.reduceMotion
        unit: GlassTheme.unit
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
        titleColumn: 14 * GlassTheme.unit

        // It hangs from the top of its glass at its own width.
        readonly property real drawnScale: Math.max(0.001, morph.menuScale * morph.zoom)
        readonly property point origin: Qt.point(
            morph.menuRect.x + (morph.menuRect.width - control.width * drawnScale) / 2 + control.padding * drawnScale,
            morph.menuRect.y + morph.menuRect.height * (1 - morph.zoom) / 2 + control.padding * drawnScale)
        opacity: morph.menuShown
        transform: [
            Scale { xScale: list.drawnScale; yScale: list.drawnScale },
            Translate { x: list.origin.x - control.padding; y: list.origin.y - control.padding }
        ]
        layer.enabled: morph.moving
        layer.effect: MultiEffect {
            autoPaddingEnabled: false
            blurEnabled: morph.blur > 0.05
            blurMax: 16
            blur: Math.min(1, morph.blur / list.drawnScale / blurMax)
            maskEnabled: true
            maskSource: outline
        }
        Item {
            id: outline
            parent: control.background
            width: list.width
            height: list.height
            visible: false
            layer.enabled: morph.moving
            RoundRect {
                x: (morph.menuRect.x - list.origin.x) / list.drawnScale
                y: (morph.menuRect.y - list.origin.y) / list.drawnScale
                width: morph.menuRect.width / list.drawnScale
                height: morph.menuRect.height / list.drawnScale
                radius: morph.menuRadius / list.drawnScale
                color: "black"
            }
        }
    }

    background: Item {
        GlassGroup {
            id: drops
            anchors.fill: parent
            anchors.margins: -120 * GlassTheme.unit
            backdrop: control.backdrop
            material: GlassMaterial.Menu
            dark: GlassTheme.dark
            opaqueness: GlassTheme.opaqueness
            unit: GlassTheme.unit
            spacing: morph.merge
            formed: GlassTheme.reduceMotion ? morph.menuShown : 1
        }
        Glass {
            group: drops
            x: morph.menuRect.x
            y: morph.menuRect.y
            width: morph.menuRect.width
            height: morph.menuRect.height
            radius: morph.menuRadius
        }
        Glass {
            group: drops
            visible: morph.moving && !GlassTheme.reduceMotion
            x: morph.buttonRect.x
            y: morph.buttonRect.y
            width: morph.buttonRect.width
            height: morph.buttonRect.height
            radius: morph.buttonRadius
        }
        Symbol {
            x: morph.buttonRect.x + (morph.buttonRect.width - width) / 2
            y: morph.buttonRect.y + (morph.buttonRect.height - height) / 2
            visible: opacity > 0
            name: control.symbol
            size: control.symbolSize
            scale: morph.buttonScale
            opacity: morph.buttonShown
            color: GlassTheme.glassLabel
        }
    }
}
