// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T

T.MenuSeparator {
    id: control
    implicitHeight: 11
    padding: 0
    contentItem: Item {
        Rectangle {
            x: (control.ListView.view as MenuList)?.titleColumn ?? 11
            y: 5
            width: parent.width - x - 11
            height: 1
            color: GlassTheme.ink(GlassTheme.dark ? 0.14 : 0.1)
        }
    }
}
