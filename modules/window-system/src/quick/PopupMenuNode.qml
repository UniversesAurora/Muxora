// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi as Ui

Ui.Menu {
    id: control
    required property PopupMenu session
    property MenuEntry entry
    readonly property bool showing: link.showing
    title: entry ? entry.title : ""
    enabled: !entry || (entry.enabled && entry.visible)
    popupType: T.Popup.Window
    cascade: true
    delegate: PopupMenuRow {
        session: control.session
        entry: subMenu ? (subMenu as PopupMenuNode).entry : null
    }
    readonly property MenuSessionLink link: MenuSessionLink { menu: control; session: control.session; entry: control.entry }
    function showAt(anchor: Item, point: point): void { popup(anchor, point) }
}
