// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T

T.MenuSeparator {
    id: control
    readonly property MenuList list: ListView.view as MenuList
    implicitHeight: list?.gap ?? 11 * GlassTheme.unit
    padding: 0
    contentItem: Item {
        Rectangle {
            x: control.list?.titleColumn ?? 11 * GlassTheme.unit
            y: Math.floor((parent.height - height) / 2)
            width: parent.width - x - 11 * GlassTheme.unit
            height: 1
            color: GlassTheme.ink(GlassTheme.dark ? 0.14 : 0.1)
        }
    }
}
