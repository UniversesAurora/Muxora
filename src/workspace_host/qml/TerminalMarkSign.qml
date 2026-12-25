import QtQuick
import GlassUi

// Says that keys move through the terminal that it lies over, and how to type
// again.
Item {
    id: root
    required property QtObject marks
    required property Item terminal
    readonly property rect cursor: terminal?.cursorRectangle ?? Qt.rect(0, 0, 0, 0)
    readonly property real bottomY: parent ? parent.height - height - 10 * unit : 0
    // It makes way for the place that the user has gone to.
    readonly property bool inTheWay: cursor.x + cursor.width > x && cursor.y + cursor.height > bottomY
    readonly property real unit: GlassTheme.unit

    objectName: "TerminalMarkSign"
    width: Math.min(row.implicitWidth + 28 * unit, parent ? parent.width - 20 * unit : 0)
    height: 28 * unit
    x: parent ? parent.width - width - 10 * unit : 0
    y: inTheWay ? cursor.y - height - 10 * unit : bottomY

    TerminalGlass { terminal: root.terminal }
    Row {
        id: row
        x: 14 * root.unit
        height: parent.height
        spacing: 10 * root.unit
        Label {
            objectName: "TerminalMarkMode"
            height: parent.height
            verticalAlignment: Text.AlignVCenter
            color: GlassTheme.glassLabel
            text: root.marks.mode
        }
        Label {
            objectName: "TerminalMarkNote"
            height: parent.height
            verticalAlignment: Text.AlignVCenter
            color: GlassTheme.glassLabel
            visible: text !== ""
            text: root.marks.note
        }
        Label {
            height: parent.height
            verticalAlignment: Text.AlignVCenter
            color: GlassTheme.glassLabel
            opacity: 0.6
            visible: text !== ""
            text: root.marks.hint
        }
    }
}
