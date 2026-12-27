// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi as Ui

// The room for what a row turns into while a key is held: the menu does not
// change its width while it is open.
Item {
    id: root
    required property MenuEntry entry
    required property font font
    readonly property alias titleWidth: title.implicitWidth
    readonly property alias keysWidth: keys.implicitWidth
    visible: false
    Ui.MenuTitle { id: title; font: root.font; title: root.entry.otherTitle }
    Text { id: keys; font: root.font; text: root.entry.otherShortcut }
}
