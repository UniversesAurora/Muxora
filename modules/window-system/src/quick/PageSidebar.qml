// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// The list at the left of a page, darker than the rest. Its color goes as far
// as the background of the page does.
Item {
    id: root
    required property Page page
    property bool whole: false // It is all that the page shows.

    height: page.height
    Rectangle {
        x: root.page.ground.x
        y: root.page.ground.y
        width: (root.whole ? root.page.ground.right : root.width) - x
        height: root.page.ground.height
        color: Window.active ? GlassTheme.sidebar : GlassTheme.inactiveSidebar
    }
    Rectangle {
        visible: !root.whole
        x: root.width - width
        width: 1
        height: root.height
        color: GlassTheme.ink(0.1)
    }
}
