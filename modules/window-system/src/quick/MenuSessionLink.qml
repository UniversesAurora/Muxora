// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T

// What ties a menu to the session that fills it.
Connections {
    id: root
    required property T.Menu menu
    required property PopupMenu session
    // Of the row it belongs to; the first menu has none.
    required property MenuEntry entry
    // Not while it fades away.
    property bool showing: false
    target: menu
    function onAboutToHide() {
        showing = false
        if (!entry) session.leaving()
    }
    function onClosed() { if (!entry) session.finished() }
    // Submenus query current state as they open; a root was described just
    // before open(). A host query can destroy the workspace, and Qt continues
    // using this popup after aboutToShow returns, so query after it unwinds.
    function onAboutToShow() {
        showing = true
        if (entry) session.requestCatalogRefresh()
    }
    // Qt measures and selects a submenu before opening it. Its rows are made
    // once it may come to that, as all of them together would hold up a menu.
    function onCurrentIndexChanged() {
        const submenu = menu.itemAt(menu.currentIndex)?.subMenu
        if (submenu) session.prepareSubmenu(submenu)
    }
}
