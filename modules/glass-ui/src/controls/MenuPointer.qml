// SPDX-License-Identifier: MIT
import QtQuick

// What the pointer does in a menu, as macOS has it: the item under it is lit,
// and its submenu opens after a moment and goes at once when another item is
// reached. On the way to an open submenu the items passed are not taken: that
// way seldom keeps to the item it starts from.
QtObject {
    id: root
    required property Menu menu
    // The last place on the item that is lit.
    property point from
    // Reached on the way to the submenu.
    property Item passed: null

    function openSubmenu(): Menu {
        const submenu = menu.itemAt(menu.currentIndex)?.subMenu as Menu
        return submenu?.visible ? submenu : null
    }

    function move(row: Item, at: point) {
        const submenu = openSubmenu()
        if (submenu && row !== menu.itemAt(menu.currentIndex) && isHeadingFor(submenu, at)) {
            passed = row
            if (!patience.running) patience.start()
        } else {
            patience.stop()
            from = at
            take(row)
        }
    }

    function leave() {
        patience.stop()
        if (!openSubmenu()) take(null)
    }

    function reset() {
        patience.stop()
        opening.stop()
    }

    // Between the lines from where it left the item to the near corners.
    function isHeadingFor(submenu: Menu, at: point): bool {
        const rows = submenu.contentItem
        const start = menu.contentItem.mapToGlobal(menu.contentItem.mapFromItem(null, from))
        const now = menu.contentItem.mapToGlobal(menu.contentItem.mapFromItem(null, at))
        const corner = rows.mapToGlobal(0, 0)
        const edge = corner.x > start.x ? corner.x : corner.x + rows.width
        const done = (now.x - start.x) / (edge - start.x)
        const slack = 4 * GlassTheme.unit
        return done > 0
            && now.y >= start.y + (corner.y - start.y) * done - slack
            && now.y <= start.y + (corner.y + rows.height - start.y) * done + slack
    }

    function take(row: Item) {
        if (row === menu.itemAt(menu.currentIndex)) return
        opening.stop()
        const before = openSubmenu()
        if (row) menu.choose(row)
        else menu.clearCurrent()
        before?.makeWay()
        if ((row as MenuItem)?.subMenu) {
            opening.row = row
            opening.start()
        }
    }

    // Without waiting any longer.
    function openNow(row: Item) {
        take(row)
        opening.stop()
        const submenu = (row as MenuItem)?.subMenu
        if (submenu && !submenu.visible) submenu.open()
    }

    // On macOS a submenu is there 220 ms after its item is lit. Making its
    // window takes the rest of that.
    property Timer opening: Timer {
        property Item row
        interval: 160
        // The keys may have gone on to another item.
        onTriggered: if (row && row === root.menu.itemAt(root.menu.currentIndex)) (row as MenuItem).subMenu.open()
    }
    // As long as macOS waits for the pointer to arrive.
    property Timer patience: Timer {
        interval: 500
        onTriggered: root.take(root.passed)
    }
}
