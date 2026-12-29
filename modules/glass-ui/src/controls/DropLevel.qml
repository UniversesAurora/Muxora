// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// What a DropMenu and its submenus have in common. The numbers are those of
// iPadOS 27.3, in its points; how it gives way to the pointer is in PressMotion.
MenuBase {
    id: control
    property BackdropItem backdrop
    // The text of a menu is 15 points there and 13 here.
    readonly property real point: GlassTheme.unit * 13 / 15
    readonly property real rowRadius: 18 * point
    readonly property real cornerRadius: 26 * point
    readonly property bool hasSymbols: {
        for (let index = 0; index < count; ++index)
            if (itemAt(index)?.icon?.name) return true
        return false
    }
    readonly property bool hasSubmenus: {
        for (let index = 0; index < count; ++index)
            if (itemAt(index)?.subMenu) return true
        return false
    }

    readonly property DropLevel outer: (parent as T.MenuItem)?.menu as DropLevel
    readonly property DropLevel outermost: outer?.outermost ?? control
    // The side of the button that the first menu keeps to.
    property bool alignRight: outer?.alignRight ?? false

    // Where it is drawn, before it makes room for a submenu, and how much of
    // its rows is cut off there at the left and the top.
    property rect drawn: Qt.rect(0, 0, width, height)
    property real drawnScale: 1
    property real drawnOpacity: 1
    property real rowsShown: 1 // without the title of a submenu
    property real cut: 0
    // It gets a little smaller while a submenu is open, unless it already is.
    property bool small: false
    property point corner: Qt.point(alignRight ? width : 0, 0)
    property point hinge
    readonly property real yielding: yieldingValue.value
    readonly property rect place: {
        const still = afterCover ? corner : hinge
        return Qt.rect(still.x + (drawn.x - still.x) * yielding, still.y + (drawn.y - still.y) * yielding,
                       drawn.width * yielding, drawn.height * yielding)
    }
    readonly property real placeScale: drawnScale * yielding
    readonly property DropLevel inner: {
        const submenu = itemAt(currentIndex)?.subMenu as DropLevel
        return submenu?.visible && !submenu.leaving ? submenu : null
    }
    // A submenu lies beside its menu, or over it where there is no room.
    property bool over: false
    // The submenu lies over it, and is all there is to choose from.
    readonly property bool covered: inner?.over ?? false
    readonly property real coveredScale: 0.97
    property bool afterCover: false // also while that goes away
    onInnerChanged: if (inner) afterCover = inner.over
    SpringValue {
        id: yieldingValue
        target: !control.inner || GlassTheme.reduceMotion ? 1 : control.covered ? control.coveredScale : control.small ? 1 : 0.99
        response: control.afterCover ? 0.4 : control.inner ? 0.2 : 0.25
        damping: control.inner ? 0.85 : 1
        tolerance: 0.0002
    }

    // A button of the mouse is held, maybe since the press that opened the
    // first menu. The menu that the pointer came to last gives way to it.
    property bool held: false
    property point heldAt
    function rowAt(scene: point): Item {
        const at = list.contentItem.mapFromItem(null, scene)
        return list.itemAt(at.x, at.y)
    }
    // As the menu comes up under the pointer that opened it, no row is chosen
    // before that moves.
    function rests(at: point): bool { return false }
    function endHold() { for (let each = control; each; each = each.inner) each.held = false }
    function levelAt(scene: point): DropLevel {
        const within = inner?.levelAt(scene) ?? null
        if (within || covered) return within
        const at = list.mapFromItem(null, scene)
        return at.x >= -padding && at.y >= -padding && at.x < list.width + padding && at.y < list.height + padding ? control : null
    }
    function holdAt(scene: point) {
        const level = levelAt(scene)
        for (let each = control; each; each = each.inner) {
            if (level) each.held = each === level
            const popup = each.contentItem.parent
            const at = popup.parent.mapFromItem(null, scene)
            each.heldAt = Qt.point(at.x - popup.x - each.place.x, at.y - popup.y - each.place.y)
            if (each !== level) each.pointer.leave()
        }
        if (level) level.list.pointAt(level.list.mapFromItem(null, scene))
    }
    // The row where it began has the click itself.
    function letGo(scene: point, began: Item) {
        if (!opened) return
        const level = levelAt(scene)
        const row = level?.itemAt(level.currentIndex) as DropMenuItem
        if (!row || row === began || !row.contains(row.mapFromItem(null, scene))) return
        row.choose()
    }

    // Neither side has room for the submenu.
    function covers(submenu: DropLevel): bool {
        const popup = contentItem.parent
        const wide = Math.min(submenu.implicitWidth, submenu.maxWidth) - 10 * point
        return popup.x + width + wide > (popup.parent?.width ?? 1e6) - margins && popup.x - wide < margins
    }
    function delayOf(submenu: MenuBase): int {
        return !covers(submenu as DropLevel) ? 100 : held ? 500 : -1
    }

    // Also turns back one that is still going away. Nothing is left of what was
    // chosen on that way out.
    function show() {
        if (leaving) clearCurrent()
        MenuOpener.open(control)
    }

    popupType: T.Popup.Item
    dim: false
    margins: 8 * GlassTheme.unit
    padding: 8 * point
    cascade: true
    font: GlassTheme.fontOf(GlassTheme.Regular)
    readonly property real maxWidth: Math.max(1, (parent?.Window.width ?? 1e6) - 2 * margins)
    implicitWidth: Math.max((hasSubmenus || checkColumn ? 236 : 224) * point, Math.ceil(contentItem.implicitWidth + 2 * padding))
    width: Math.min(implicitWidth, maxWidth)
    // Not from the list, which tells it only after it got this height.
    implicitHeight: {
        let sum = (header ? titleHeight : 0) + 2 * padding
        for (let index = 0; index < count; ++index)
            sum += itemAt(index)?.height ?? 0
        return sum
    }
    height: Math.min(implicitHeight, (parent?.Window.height ?? 1e6) - 2 * margins)
    property Component header: null
    readonly property real titleHeight: 54 * point
    delegate: DropMenuItem {}
    // Stops the way out, on which it may still be.
    enter: Transition { PauseAnimation { duration: 0 } }
    onAboutToHide: held = false
    onLeavingChanged: MenuOpener.setPopupPassThrough(control, leaving)

    readonly property MenuList list: contentItem as MenuList
    contentItem: MenuList {
        id: list
        open: control.opened && !control.covered
        interactive: open && contentHeight > height
        onPointed: (row, at) => {
            if (!open || control.rests(at)) return
            (row as DropMenuItem)?.aim(at)
            control.pointer.move(row, at)
        }
        onUnpointed: if (open && !control.held) control.pointer.leave()
        implicitWidth: control.widestItem
        model: control.contentModel
        currentIndex: -1 // see Menu
        gap: 17 * control.point
        titleColumn: 12 * control.point
        lineEnd: titleColumn
        lineOpacity: 0.08 * control.rowsShown
        header: control.header
        // Half as strong once a submenu is over it.
        opacity: control.drawnOpacity * (control.afterCover ? 1 - 0.5 * Math.min(1, (1 - control.yielding) / 0.03) : 1)
        // Where it is drawn, for the pointer.
        transform: [
            Translate { x: control.padding - control.cut; y: control.padding - control.cut },
            Scale { xScale: control.placeScale; yScale: control.placeScale },
            Translate { x: control.place.x - control.padding; y: control.place.y - control.padding }
        ]
        Connections {
            target: control
            function onCurrentIndexChanged() { Qt.callLater(list.showCurrent) }
        }
        function showCurrent() { if (control.currentIndex >= 0) positionViewAtIndex(control.currentIndex, ListView.Contain) }

        // One highlight for all rows, which slides from one to the next.
        RoundRect {
            id: pill
            parent: list.contentItem
            readonly property Item row: {
                const item = control.itemAt(control.currentIndex)
                return item?.enabled && !control.covered ? item : null
            }
            z: -1
            x: slideX.value
            y: slide.value
            width: slideWidth.value
            height: slideHeight.value
            radius: Math.min(control.rowRadius, height / 2)
            visible: opacity > 0
            opacity: fade.value
            additive: GlassTheme.dark
            color: GlassTheme.dark ? Qt.rgba(1, 1, 1, 0.11) : Qt.rgba(0, 0, 0, 0.12)
            readonly property rect place: {
                const lit = (row as DropMenuItem)?.lit ?? Qt.rect(0, 0, 0, 0)
                return Qt.rect(lit.x, (row?.y ?? -1) + lit.y, lit.width, lit.height)
            }
            onPlaceChanged: {
                fade.target = place.width > 0 ? 1 : 0
                if (place.width <= 0) return
                for (const [value, target] of [[slideX, place.x], [slide, place.y], [slideWidth, place.width], [slideHeight, place.height]]) {
                    if (fade.value < 0.01) value.jump(target)
                    else value.target = target
                }
            }
            SpringValue { id: fade; response: 0.3; tolerance: 0.004; enabled: !GlassTheme.reduceMotion }
            component Slide: SpringValue {
                response: 0.12
                tolerance: 0.1
                enabled: !GlassTheme.reduceMotion
            }
            Slide { id: slideX }
            Slide { id: slide }
            Slide { id: slideWidth }
            Slide { id: slideHeight }
        }
        Item {
            id: cover
            parent: list
            anchors.fill: parent
            z: 2
            PressHold {
                id: hold
                enabled: control.opened
                property Item began: null
                onHeldChanged: {
                    if (held) {
                        const at = cover.mapToItem(null, position)
                        began = control.rowAt(at)
                        control.outermost.holdAt(at)
                    } else {
                        control.outermost.endHold()
                    }
                }
                onReleased: control.outermost.letGo(cover.mapToItem(null, position), began)
                onPositionChanged: if (held) control.outermost.holdAt(cover.mapToItem(null, position))
            }
        }
    }
}
