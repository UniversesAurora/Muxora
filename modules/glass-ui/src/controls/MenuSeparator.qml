// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T

T.MenuSeparator {
    implicitHeight: 11
    padding: 0
    contentItem: Item {
        Rectangle {
            x: 11
            y: 5
            width: parent.width - 22
            height: 1
            color: GlassTheme.ink(GlassTheme.dark ? 0.14 : 0.1)
        }
    }
}
