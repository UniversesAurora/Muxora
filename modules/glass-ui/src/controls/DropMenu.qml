// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// A menu as iPadOS has it, which comes out of the round glass button that is
// its parent and lies where the button was. Its submenus are DropSubmenus. For
// all others, see Menu.
DropLevel {
    id: control
    // On the button; it goes into the menu with it.
    property string symbol: "add"
    property real symbolSize: 14 * GlassTheme.unit

    modal: true
    x: alignRight && parent ? parent.width - width : 0
    drawn: morph.menuRect
    drawnScale: morph.menuScale
    drawnOpacity: morph.moving ? 1 : morph.menuShown
    hinge: Qt.point(morph.buttonPlace.x + morph.buttonPlace.width / 2, morph.buttonPlace.y + morph.buttonPlace.height / 2)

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
        property bool hasFlex: false // the menu gives way with it
        anchors.fill: parent
        anchors.margins: -120 * GlassTheme.unit
        backdrop: control.backdrop
        dark: GlassTheme.dark
        opaqueness: GlassTheme.opaqueness
        unit: control.point
        softness: morph.moving ? morph.softness : -1
        Glass {
            group: glass
            visible: glass.hasMenu
            x: control.place.x - glass.x
            y: control.place.y - glass.y
            width: control.place.width
            height: control.place.height
            radius: morph.menuRadius * control.yielding
            isMenu: true
            flexItem: glass.hasFlex ? control.contentItem.parent : null
            pressed: control.held && !GlassTheme.reduceMotion
            pressPoint: control.heldAt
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
        unit: control.point
        corner: control.cornerRadius
        menuPlace: Qt.rect(0, 0, control.width, control.height)
        buttonPlace: Qt.rect(-control.x, -control.y, control.parent?.width ?? 0, control.parent?.height ?? 0)
    }

    background: Item {
        // The press that opened it may go straight on to a row. Above what the
        // button consists of: the item that takes the press ends its way.
        Item {
            parent: control.parent
            anchors.fill: parent
            z: 1
            PressHold {
                property Item began: null // the row that came up under it, until it leaves that
                property bool followed: false
                function scene(place: point): point { return control.parent.mapToItem(null, place) }
                onPositionChanged: {
                    if (!held || !control.opened) return
                    if (!followed) began = control.rowAt(scene(start))
                    followed = true
                    if (control.rowAt(scene(position)) !== began) began = null
                    control.holdAt(scene(position))
                }
                onHeldChanged: {
                    if (!held && followed) control.letGo(scene(position), began)
                    followed = false
                }
            }
        }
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
            hasFlex: true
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
            id: symbolLayer
            readonly property real room: 8 * GlassTheme.unit // for its blur
            sourceItem: morph.moving ? symbol : null
            hideSource: true
            sourceRect: Qt.rect(-room, -room, symbol.width + 2 * room, symbol.height + 2 * room)
            mipmap: true
            visible: false
        }
        DropRows {
            level: control
            field: drops
            visible: morph.moving
            symbol: symbolLayer
            buttonRect: onDrops(morph.buttonRect)
            symbolSize: Qt.size(symbolLayer.sourceRect.width, symbolLayer.sourceRect.height)
            menuShown: morph.menuShown
            menuBlur: morph.menuBlur
            buttonScale: morph.buttonScale
            buttonShown: morph.buttonShown
            buttonBlur: morph.buttonBlur
            lensScale: morph.lensScale
            lensHeight: morph.lensHeight
            lensAmount: morph.lensAmount
        }
    }
}
