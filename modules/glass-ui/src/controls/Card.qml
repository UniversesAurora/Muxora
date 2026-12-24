// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// Settings that belong together, one row below the other with lines between.
T.Control {
    id: control
    default property alias rows: column.data
    padding: 0
    horizontalPadding: 10
    implicitWidth: implicitContentWidth + leftPadding + rightPadding
    implicitHeight: implicitContentHeight
    background: RoundRect {
        radius: 10
        color: GlassTheme.dark ? "#25262b" : "#f7f7f7"
    }
    contentItem: Column { id: column }
}
