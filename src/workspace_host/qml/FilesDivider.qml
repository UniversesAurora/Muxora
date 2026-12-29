import QtQuick
import GlassUi

// The line between two parts of a page, to pull at. Where to and how far is
// up to the page.
Item {
    id: root
    readonly property alias dragging: area.dragging
    signal started()
    signal moved(position: real) // In what the line lies in.
    signal finished()
    signal canceled()
    signal reset() // By a double click.

    width: 1
    z: 2

    Rectangle {
        anchors.fill: parent
        color: GlassTheme.separator
    }

    MouseArea {
        id: area
        property real grabbedAt: 0
        property bool dragging: false
        x: -4 * GlassTheme.unit
        width: 8 * GlassTheme.unit
        height: parent.height
        cursorShape: Qt.SplitHCursor
        preventStealing: true
        function cancel() {
            if (!dragging) return
            dragging = false
            root.canceled()
        }
        onPressed: mouse => {
            grabbedAt = mapToItem(root, mouse.x, 0).x
            dragging = true
            root.started()
        }
        onPositionChanged: mouse => {
            if (dragging) root.moved(mapToItem(root.parent, mouse.x, 0).x - grabbedAt)
        }
        onReleased: {
            if (!dragging) return
            dragging = false
            root.finished()
        }
        onCanceled: cancel()
        onDoubleClicked: {
            dragging = false
            root.reset()
            root.finished()
        }
    }
    Shortcut {
        sequence: "Escape"
        enabled: area.dragging
        onActivated: area.cancel()
    }
}
