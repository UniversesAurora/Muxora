// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

T.Menu {
    id: control
    // For glass over something in this window; without one the menu is a window
    // of its own, whose glass lies over whatever is behind.
    property BackdropItem backdrop
    popupType: backdrop ? T.Popup.Item : T.Popup.Window
    modal: true // The click that closes it goes nowhere else; see PopupWindow.
    dim: false
    // The titles leave room for a check mark once an item can have one.
    readonly property bool checkColumn: {
        for (let index = 0; index < count; ++index)
            if (itemAt(index)?.checkable) return true
        return false
    }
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

    // Before nothing is current, its item has to give back the focus: Qt would
    // take it from the window that the menu belongs to, not from the menu's
    // own, and leave that window with an item of the menu as the one in focus.
    // It crashes once the menu is gone.
    function releaseCurrent() {
        const item = itemAt(currentIndex)
        if (item) item.focus = false
    }
    function choose(item: Item) {
        for (let index = 0; index < count; ++index)
            if (itemAt(index) === item) ControlValue.set(control, "currentIndex", index)
    }
    function clearCurrent() {
        releaseCurrent()
        ControlValue.set(control, "currentIndex", -1)
    }

    // The press that opened a menu may go straight on to an item. The pointer
    // is the last menu's then, also over the others.
    function follow(at: point) {
        const place = list.mapFromGlobal(at)
        if (list.contains(place)) {
            list.pointAt(place)
            return
        }
        pointer.leave()
        const outer = (parent as MenuItem)?.menu as Menu
        if (outer) outer.follow(at)
    }

    // Goes at once, while the menu it belongs to stays.
    property bool replaced: false
    function makeWay() {
        const inner = itemAt(currentIndex)?.subMenu as Menu
        if (inner?.visible) inner.makeWay()
        replaced = true
        close()
    }
    function openBranch(item: Item) { pointer.openNow(item) }
    MenuPointer {
        id: pointer
        menu: control
    }

    font: GlassTheme.fontOf(GlassTheme.Regular)
    // Whole pixels, as its window has.
    implicitWidth: Math.ceil(contentItem.implicitWidth + 2 * padding)
    implicitHeight: Math.ceil(contentItem.implicitHeight + 2 * padding)
    // No larger than the screen; the titles give way.
    width: Math.min(implicitWidth, panel.available.width)
    height: Math.min(implicitHeight, panel.available.height)
    padding: 5 * GlassTheme.unit
    margins: 4 * GlassTheme.unit
    overlap: 5 * GlassTheme.unit
    delegate: MenuItem {}
    onAboutToShow: {
        if (chosen) chosen.blinking = false // it was still going away
        chosen = null
        replaced = false
    }
    onAboutToHide: {
        pointer.reset()
        releaseCurrent() // Qt clears it once the menu is hidden.
    }

    contentItem: MenuList {
        id: list
        open: control.opened
        onPointed: (row, at) => pointer.move(row, at)
        onUnpointed: pointer.leave()
        titleColumn: (control.checkColumn ? 25 : 11) * GlassTheme.unit
        opacity: panel.ready ? 1 : 0
        implicitWidth: {
            let widest = 0
            for (let index = 0; index < control.count; ++index)
                widest = Math.max(widest, control.itemAt(index)?.implicitWidth ?? 0)
            return widest
        }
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
