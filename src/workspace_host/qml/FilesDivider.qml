import QtQuick
import GlassUi

// The line between two parts of a page, to pull at. Where to and how far is
// up to the page.
Item {
    id: root
    signal moved(position: real) // In what the line lies in.
    signal finished()
    signal reset() // By a double click.

    width: 1
    z: 2

    Rectangle {
        anchors.fill: parent
        color: GlassTheme.separator
    }

    MouseArea {
        property real grabbedAt: 0
        x: -4 * GlassTheme.unit
        width: 8 * GlassTheme.unit
        height: parent.height
        cursorShape: Qt.SplitHCursor
        preventStealing: true
        onPressed: mouse => grabbedAt = mapToItem(root, mouse.x, 0).x
        onPositionChanged: mouse => root.moved(mapToItem(root.parent, mouse.x, 0).x - grabbedAt)
        onReleased: root.finished()
        onDoubleClicked: { root.reset(); root.finished() }
    }
}
