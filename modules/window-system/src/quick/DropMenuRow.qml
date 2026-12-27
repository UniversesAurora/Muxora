// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi as Ui

Ui.DropMenuItem {
    id: control
    required property PopupMenu session
    required property MenuEntry entry
    readonly property bool shown: entry?.visible ?? false
    objectName: entry?.id ?? ""
    text: entry?.title ?? ""
    shortcut: entry?.shortcut ?? ""
    showsAccessKey: session.mnemonicsShown
    icon.name: entry?.iconName ?? ""
    visible: shown
    enabled: shown && entry.enabled
    checkable: entry?.checkable ?? false
    checked: entry?.checked ?? false
    implicitWidth: !shown ? 0 : other.item ? Math.max(naturalWidth, widthFor(other.item.titleWidth, other.item.keysWidth)) : naturalWidth
    implicitHeight: shown ? 38 * point : 0
    onTriggered: {
        if (subMenu) session.prepareSubmenu(subMenu) // An access key opens it without pointing at it.
        if (entry) entry.activate()
    }
    Loader {
        id: other
        active: (control.entry?.otherTitle ?? "") !== ""
        sourceComponent: OtherTitle { entry: control.entry; font: control.font }
    }
}
