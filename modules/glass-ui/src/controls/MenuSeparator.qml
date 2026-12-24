// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T

T.MenuSeparator {
    id: control
    implicitHeight: 11 * GlassTheme.unit
    padding: 0
    contentItem: Item {
        Rectangle {
            x: (control.ListView.view as MenuList)?.titleColumn ?? 11 * GlassTheme.unit
            y: 5 * GlassTheme.unit
            width: parent.width - x - 11 * GlassTheme.unit
            height: 1
            color: GlassTheme.ink(GlassTheme.dark ? 0.14 : 0.1)
        }
    }
}
