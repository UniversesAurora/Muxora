// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// A menu as iPadOS has it, which comes out of a round glass button and lies
// where the button was. Its submenus are DropSubmenus. For all others, see Menu.
DropLevel {
    id: control
    required property Item button
    // On the button; it goes into the menu with it.
    property string symbol: "add"
    property real symbolSize: GlassTheme.symbolSize(font)

    modal: !leaving // The rest of the window does not wait for the way back.
    // Not the button, which a press that opens the menu has pulled out of place.
    parent: button.parent
    x: button.x + (alignRight ? button.width - width : 0)
    y: button.y
    drawn: morph.menuRect
    drawnScale: morph.menuScale
    drawnOpacity: morph.moving ? 1 : morph.menuShown
    hinge: Qt.point(morph.buttonPlace.x + morph.buttonPlace.width / 2, morph.buttonPlace.y + morph.buttonPlace.height / 2)

    // Until all is at rest: sooner, the button would jump to its place.
    exit: Transition { PauseAnimation { duration: GlassTheme.reduceMotion ? 250 : 800 } }
    property bool fresh: false
    property point opener
    function rests(at: point): bool {
        if (fresh) opener = button.contains(button.mapFromItem(null, at)) ? at : Qt.point(-1, -1)
        fresh = false
        return Math.hypot(at.x - opener.x, at.y - opener.y) < 0.5
    }
    onAboutToShow: {
        fresh = true
        const right = button.mapToItem(parent, button.width, 0).x
        morph.pressedScale = button.width > 0 ? (right - button.mapToItem(parent, 0, 0).x) / button.width : 1
    }
    Binding {
        target: control.button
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
        buttonPlace: Qt.rect(control.button.x - control.x, control.button.y - control.y, control.button.width, control.button.height)
    }

    background: Item {
        // The press that opened it may go straight on to a row. Above what the
        // button consists of: the item that takes the press ends its way.
        Item {
            parent: control.button
            anchors.fill: parent
            z: 1
            PressHold {
                property Item began: null // the row that came up under it, until it leaves that
                property bool followed: false
                function scene(place: point): point { return control.button.mapToItem(null, place) }
                onPositionChanged: {
                    if (!held || !control.opened) return
                    if (!followed) began = control.rowAt(scene(start))
                    followed = true
                    if (control.rowAt(scene(position)) !== began) began = null
                    control.holdAt(scene(position))
                }
                onHeldChanged: {
                    if (held) followed = false
                    else control.endHold()
                }
                onReleased: if (followed) control.letGo(scene(position), began)
            }
        }
        // The glass of the button turns into that of the menu. As in iOS, a
        // little more shows through both halfway.
        DropGlass {
            id: buttonDrops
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
            // The one that is seen: the outline of the other stays as it was.
            field: morph.still || morph.menuGlass > morph.buttonGlass ? drops : buttonDrops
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
