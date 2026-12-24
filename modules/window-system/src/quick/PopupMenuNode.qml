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
    modal: true // the click that closes it goes nowhere else
    dim: false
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
        // Qt measures and selects a submenu before opening it. Prepare its
        // rows one level ahead, using the retained description only.
        session.prepareSubmenus(control)
        if (entry) session.requestCatalogRefresh()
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
