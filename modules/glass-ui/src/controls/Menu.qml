// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

MenuBase {
    id: control
    // For glass over something in this window; without one the menu is a window
    // of its own, whose glass lies over whatever is behind.
    property BackdropItem backdrop
    popupType: backdrop ? T.Popup.Item : T.Popup.Window
    modal: true // The click that closes it goes nowhere else; see PopupWindow.
    dim: false
    // For a symbol only those do that stand together with an item that has one,
    // without a separator between them.
    readonly property list<Item> besideSymbols: {
        const result = []
        let section = []
        for (let index = 0; index <= count; ++index) {
            const item = itemAt(index)
            if (item && !(item instanceof T.MenuSeparator)) {
                section.push(item)
                continue
            }
            if (section.some(other => other.icon?.name)) result.push(...section)
            section = []
        }
        return result
    }
    // The item just chosen, here or in a submenu, which blinks before the menu fades.
    property Item chosen: null
    // Global anchor geometry set by ContextMenu or PopupMenu for screen-aware placement.
    property rect anchorRect: Qt.rect(0, 0, 0, 0)
    property point pointerAnchor: Qt.point(0, 0)
    property bool hasPointerAnchor: false
    readonly property size available: panel.available

    // The press that opened a menu may go straight on to an item. The pointer
    // is the last menu's then, also over the others.
    function follow(at: point) {
        const place = list.mapFromGlobal(at)
        if (list.contains(place)) {
            list.pointAt(place)
            return
        }
        control.pointer.leave()
        const outer = (parent as MenuItem)?.menu as Menu
        if (outer) outer.follow(at)
    }

    font: GlassTheme.fontOf(GlassTheme.Regular)
    // Whole pixels, as its window has.
    implicitWidth: Math.ceil(contentItem.implicitWidth + 2 * padding)
    implicitHeight: Math.ceil(contentItem.implicitHeight + 2 * padding)
    // No larger than there is room for; the titles give way.
    width: Math.min(implicitWidth, panel.available.width)
    height: Math.min(implicitHeight, panel.available.height)
    padding: 5 * GlassTheme.unit
    margins: 4 * GlassTheme.unit
    overlap: 5 * GlassTheme.unit
    delegate: MenuItem {}
    onAboutToShow: {
        if (chosen) chosen.blinking = false // it was still going away
        chosen = null
        if (popupType === T.Popup.Item) ContextMenu.placeInWindow(control)
    }
    onWidthChanged: if (visible && popupType === T.Popup.Item) ContextMenu.placeInWindow(control)
    onHeightChanged: if (visible && popupType === T.Popup.Item) ContextMenu.placeInWindow(control)
    onClosed: {
        anchorRect = Qt.rect(0, 0, 0, 0)
        hasPointerAnchor = false
    }

    contentItem: MenuList {
        id: list
        open: control.opened
        onPointed: (row, at) => {
            (row as DropMenuItem)?.aim(at)
            control.pointer.move(row, at)
        }
        onUnpointed: control.pointer.leave()
        titleColumn: (control.checkColumn ? 25 : 11) * GlassTheme.unit
        opacity: panel.ready ? 1 : 0
        implicitWidth: control.widestItem
        model: control.contentModel
        // The menu alone knows what is current: the list would answer with an
        // index of its own while items move or go.
        currentIndex: -1
        Connections {
            target: control
            function onCurrentIndexChanged() { Qt.callLater(list.showCurrent) }
        }
        function showCurrent() { if (control.currentIndex >= 0) positionViewAtIndex(control.currentIndex, ListView.Contain) }
    }
    topInset: -panel.room
    bottomInset: -panel.room
    leftInset: -panel.room
    rightInset: -panel.room
    background: GlassPanel {
        id: panel
        backdrop: control.backdrop
        inWindow: control.popupType === T.Popup.Window
        popup: control
        onHeldMoved: at => control.follow(at)
    }

    // Menus are there at once and only fade away, unless another takes over.
    enter: Transition { PropertyAction { property: "opacity"; value: 1 } }
    exit: replaced ? null : fade
    MenuFade {
        id: fade
        chosen: control.chosen
    }
}
