// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi as Ui

Ui.DropSubmenu {
    id: control
    required property PopupMenu session
    required property MenuEntry entry
    title: entry.title
    icon.name: entry.iconName
    enabled: entry.enabled && entry.visible
    delegate: DropMenuRow {
        session: control.session
        entry: subMenu ? (subMenu as DropSubmenuNode).entry : null
    }
    readonly property MenuSessionLink link: MenuSessionLink { menu: control; session: control.session; entry: control.entry }
}
