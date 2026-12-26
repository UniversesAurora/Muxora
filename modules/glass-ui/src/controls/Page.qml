// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// What fills a part of the window. Its content keeps to the page itself, the
// background goes further where something floats beside the content, such as a
// sidebar: seen through the glass, it is one with the page.
FocusScope {
    id: root
    // Where the background goes, in the page. Set by what shows the page.
    property rect backgroundArea
    property color background: GlassTheme.window
    // The same, also where nothing set it.
    readonly property rect ground: backgroundArea.width > 0 ? backgroundArea : Qt.rect(0, 0, width, height)

    Rectangle {
        x: root.ground.x
        y: root.ground.y
        width: root.ground.width
        height: root.ground.height
        color: root.background
    }
}
