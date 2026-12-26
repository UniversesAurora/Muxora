// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// What the menus of macOS and those that come out of a button have in common:
// which item is current follows the pointer.
T.Menu {
    id: root
    readonly property MenuPointer pointer: MenuPointer { menu: root }
    // How long the pointer waits on an item before its submenu opens; less than
    // 0 if it only opens with a click. On macOS a submenu is there 220 ms after
    // its item is lit. Making its window takes the rest of that.
    function delayOf(submenu: MenuBase): int { return 160 }
    // The titles leave room for a check mark once an item can have one.
    readonly property bool checkColumn: {
        for (let index = 0; index < count; ++index)
            if (itemAt(index)?.checkable) return true
        return false
    }
    readonly property real widestItem: {
        let widest = 0
        for (let index = 0; index < count; ++index)
            widest = Math.max(widest, itemAt(index)?.implicitWidth ?? 0)
        return widest
    }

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
            if (itemAt(index) === item) ControlValue.set(root, "currentIndex", index)
    }
    function clearCurrent() {
        releaseCurrent()
        ControlValue.set(root, "currentIndex", -1)
    }

    // Goes for another submenu, while the menu it belongs to stays.
    property bool replaced: false
    function makeWay() {
        const inner = itemAt(currentIndex)?.subMenu as MenuBase
        if (inner?.visible) inner.makeWay()
        replaced = true
        close()
    }
    function openBranch(item: Item) { pointer.openNow(item) }
    function show() { open() }

    // Still seen, but no longer open.
    property bool leaving: false
    onAboutToShow: replaced = leaving = false
    onAboutToHide: {
        leaving = true
        pointer.reset()
        releaseCurrent() // Qt clears it once the menu is hidden.
    }
}
