// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// A menu as iPadOS has it, which comes out of a piece of glass with buttons and
// lies where that was. Its submenus are DropSubmenus. For all others, see Menu.
DropLevel {
    id: control
    required property Item button
    // The press on it, from whoever saw that begin.
    property PressHold hold: null
    // What is on the glass; it goes into the menu with it.
    property Item face: (button as ToolGroup)?.face ?? null
    // Whether the button stays, as a title in a menu bar does. The menu then
    // comes out of it `gap` beside the glass that the button is in.
    property bool keepsButton: false
    property real gap: 6 * GlassTheme.unit
    // It opens towards the middle of the window.
    property bool upwards: false

    readonly property bool sourceAlive: button !== null && button.visible && button.Window.window !== null
        && button.width > 0 && button.height > 0
    readonly property bool shouldReplace: !keepsButton && sourceAlive

    modal: !leaving // The rest of the window does not wait for the way back.
    // Not the button, which a press that opens the menu has pulled out of place.
    parent: button.parent
    // Under a button that is wider, it lies in the middle.
    x: button.x + (button.width - width) * (button.width > width && !keepsButton ? 0.5 : alignRight ? 1 : 0)
    y: button.y + (keepsButton ? upwards ? -height - gap : button.height + gap : upwards ? button.height - height : 0)
    drawn: morph.menuRect
    drawnScale: morph.menuScale
    drawnOpacity: morph.moving ? 1 : (opened ? morph.menuShown : 0)
    hinge: Qt.point(morph.buttonPlace.x + morph.buttonPlace.width / 2, morph.buttonPlace.y + morph.buttonPlace.height / 2)

    // The menu together with its button, which may be much wider.
    readonly property rect span: {
        const from = morph.buttonPlace, x = Math.min(0, from.x), y = Math.min(0, from.y)
        return Qt.rect(x, y, Math.max(width, from.x + from.width) - x, Math.max(height, from.y + from.height) - y)
    }

    // All is at rest again, and the button is seen itself.
    readonly property bool isBack: leaving && !morph.moving
    // Ended by morph completion; the transition only keeps the popup alive until then.
    Transition { id: exitHold; PauseAnimation { duration: 10000 } }
    exit: GlassTheme.reduceMotion ? null : exitHold
    function checkExit() {
        if (leaving && !morph.moving) MenuOpener.finishExit(control)
    }
    onLeavingChanged: if (leaving && !morph.moving) Qt.callLater(checkExit)

    property bool fresh: false
    property point opener
    function rests(at: point): bool {
        if (fresh) opener = button.contains(button.mapFromItem(null, at)) ? at : Qt.point(-1, -1)
        fresh = false
        return Math.hypot(at.x - opener.x, at.y - opener.y) < 0.5
    }
    // The keys belong to what had them as soon as the menu is on its way back,
    // which Qt would give them only at the end of that.
    property Item hadFocus: null
    onAboutToHide: {
        const previous = hadFocus
        hadFocus = null
        MenuOpener.restoreFocus(previous, button?.Window.window ?? null, contentItem.parent)
    }
    // A pointer that was quicker than the menu may already lie still on a row.
    onOpened: if (follower.source.position !== follower.source.start) follower.follow()
    onAboutToShow: {
        fresh = true
        if (!hadFocus) hadFocus = button?.Window.activeFocusItem ?? null
        const place = button.mapToItem(null, 0, button.height / 2)
        upwards = place.y > button.Window.height / 2
        const right = button.mapToItem(parent, button.width, 0).x
        morph.pressedScale = button.width > 0 ? (right - button.mapToItem(parent, 0, 0).x) / button.width : 1
    }
    // One menu at a time owns hiding the button; releasing restores only if still owner.
    readonly property bool replacesButton: visible && shouldReplace && !isBack
    onReplacesButtonChanged: MenuOpener.claimButton(button, control, replacesButton)
    Component.onDestruction: MenuOpener.claimButton(button, control, false)

    component DropGlass: GlassGroup {
        id: glass
        property bool hasMenu: true
        property bool hasButton: true
        property bool hasFlex: false // the menu gives way with it
        readonly property real reach: 120 * GlassTheme.unit
        x: control.span.x - reach
        y: control.span.y - reach
        width: control.span.width + 2 * reach
        height: control.span.height + 2 * reach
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
        replacesButton: control.shouldReplace
        still: GlassTheme.reduceMotion
        unit: control.point
        corner: control.cornerRadius
        menuPlace: Qt.rect(0, 0, control.width, control.height)
        buttonPlace: Qt.rect(control.button.x - control.x, control.button.y - control.y, control.button.width, control.button.height)
        onMovingChanged: control.checkExit()
    }

    background: Item {
        // The press that opened it may go straight on to a row. Above what the
        // button consists of: the item that takes the press ends its way.
        Item {
            parent: control.button
            anchors.fill: parent
            z: 1
            PressHold { id: ownHold }
            Connections {
                id: follower
                readonly property PressHold source: control.hold ?? ownHold
                property Item began: null // the row that came up under it, until it leaves that
                property bool followed: false
                target: source
                function scene(place: point): point { return source.parent.mapToItem(null, place) }
                function onPositionChanged() { follow() }
                function follow() {
                    if (!source.held || !control.opened) return
                    if (!followed) began = control.rowAt(scene(source.start))
                    followed = true
                    if (control.rowAt(scene(source.position)) !== began) began = null
                    control.holdAt(scene(source.position))
                }
                function onHeldChanged() {
                    if (source.held) followed = false
                    else control.endHold()
                }
                function onReleased() { if (followed) control.letGo(scene(source.position), began) }
            }
        }
        // The glass of the button turns into that of the menu. As in iOS, a
        // little more shows through both halfway.
        DropGlass {
            id: buttonDrops
            visible: opacity > 0 && !control.isBack
            opacity: morph.buttonGlass
            shortSide: Math.min(morph.buttonPlace.width, morph.buttonPlace.height)
            hasButton: control.shouldReplace
            hasMenu: !morph.still
        }
        DropGlass {
            id: drops
            visible: opacity > 0
            opacity: morph.menuGlass
            shortSide: Math.min(control.width, control.height)
            hasButton: morph.moving && !morph.still && control.shouldReplace
            hasFlex: true
        }
        // On the way both are drawn as seen through the glass.
        LiveLayer {
            id: faceLayer
            readonly property real room: 8 * GlassTheme.unit // for its blur
            readonly property size faceSize: Qt.size(control.face?.width ?? 0, control.face?.height ?? 0)
            sourceItem: morph.moving && control.shouldReplace ? control.face : null
            sourceRect: Qt.rect(-room, -room, faceSize.width + 2 * room, faceSize.height + 2 * room)
            mipmap: true
            visible: false
        }
        DropRows {
            level: control
            // The one that is seen: the outline of the other stays as it was.
            field: morph.still || morph.menuGlass > morph.buttonGlass ? drops : buttonDrops
            visible: morph.moving && (morph.menuGlass > 0 || morph.buttonGlass > 0)
            symbol: faceLayer
            buttonRect: onDrops(morph.buttonRect)
            symbolSize: Qt.size(faceLayer.sourceRect.width, faceLayer.sourceRect.height)
            menuShown: morph.menuShown
            menuBlur: morph.menuBlur
            buttonScale: morph.buttonScale
            buttonShown: control.shouldReplace ? morph.buttonShown : 0
            buttonBlur: morph.buttonBlur
            lensScale: morph.lensScale
            lensHeight: morph.lensHeight
            lensAmount: morph.lensAmount
        }
    }
}
