// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi as Ui

Ui.Menu {
    id: control
    required property PopupMenu session
    property MenuEntry entry
    // Not while it fades away.
    property bool showing: false
    title: entry ? entry.title : ""
    enabled: !entry || (entry.enabled && entry.visible)
    popupType: T.Popup.Window
    cascade: true
    delegate: PopupMenuRow {
        session: control.session
        entry: subMenu ? (subMenu as PopupMenuNode).entry : null
    }
    onAboutToHide: showing = false
    onClosed: if (!entry) session.finished()
    // Submenus query current state as they open; a root was described just
    // before open(). A host query can destroy the workspace, and Qt continues
    // using this popup after aboutToShow returns, so query after it unwinds.
    onAboutToShow: {
        showing = true
        if (entry) session.requestCatalogRefresh()
    }
    // Qt measures and selects a submenu before opening it. Its rows are made
    // once it may come to that, as all of them together would hold up a menu.
    onCurrentIndexChanged: {
        const submenu = itemAt(currentIndex)?.subMenu
        if (submenu) session.prepareSubmenu(submenu)
    }
    function insertBranch(index: int, child: QtObject): Item {
        insertMenu(index, child as PopupMenuNode)
        return itemAt(index)
    }
    function removeBranch(child: QtObject): void { removeMenu(child as PopupMenuNode) }
    function placeItem(index: int, item: Item): void {
        if (itemAt(index) === item) return
        for (let from = 0; from < count; ++from) {
            if (itemAt(from) === item) { moveItem(from, index); return }
        }
    }
    function showAt(anchor: Item, point: point): void { popup(anchor, point) }
    // Between a menu and its submenu. In one that the pointer opened nothing is
    // chosen yet, and Qt has no use for these keys there.
    function cross(into: bool): bool {
        if (!(parent instanceof T.MenuItem) || (into && currentIndex >= 0)) return false
        if (into) selectBoundary(false)
        else makeWay()
        return true
    }

    function selectBoundary(last: bool): void {
        for (let offset = 0; offset < count; ++offset) {
            const index = last ? count - 1 - offset : offset
            const item = itemAt(index)
            if (item && item.visible && item.enabled && item.activeFocusOnTab) {
                currentIndex = index
                return
            }
        }
    }
}
