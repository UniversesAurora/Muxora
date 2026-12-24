// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// Settings that belong together, one row below the other with lines between.
T.Control {
    id: control
    default property alias rows: column.data
    padding: 0
    horizontalPadding: 10 * GlassTheme.unit
    implicitWidth: implicitContentWidth + leftPadding + rightPadding
    implicitHeight: implicitContentHeight
    Surface.color: face.color
    background: RoundRect {
        id: face
        radius: 10 * GlassTheme.unit
        color: GlassTheme.dark ? "#25262b" : "#f7f7f7"
    }
    contentItem: Column { id: column }
}
