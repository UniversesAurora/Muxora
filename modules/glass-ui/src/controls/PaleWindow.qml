// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// What lies over a window while a sheet or an alert of it is open.
Rectangle {
    color: GlassTheme.pale
    Behavior on opacity { NumberAnimation { duration: Arrival.duration } }
}
