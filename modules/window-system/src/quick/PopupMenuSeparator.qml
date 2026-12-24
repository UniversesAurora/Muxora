// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi as Ui

Ui.MenuSeparator {
    id: control
    required property PopupMenu session
    required property MenuEntry entry
    visible: entry.visible
    height: entry.visible ? implicitHeight : 0
}
