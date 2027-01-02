import QtQuick
import GlassUi

// Says how large the terminal that it lies over is while that changes.
Item {
    id: root
    required property Item terminal
    readonly property real unit: GlassTheme.unit

    function show(columns: int, rows: int) {
        label.text = columns + " × " + rows
        still.restart()
    }

    objectName: "TerminalSizeSign"
    anchors.centerIn: parent
    width: label.implicitWidth + 36 * unit
    height: 40 * unit
    visible: opacity > 0
    opacity: 0
    states: State {
        name: "shown"
        when: still.running
        PropertyChanges { root.opacity: 1 }
    }
    transitions: Transition {
        from: "shown"
        NumberAnimation { property: "opacity"; duration: GlassTheme.reduceMotion ? 0 : 250; easing.type: Easing.InOutQuad }
    }
    Timer { id: still; interval: 750 } // As Ghostty.

    TerminalGlass { terminal: root.terminal }
    Label {
        id: label
        anchors.centerIn: parent
        color: GlassTheme.glassLabel
        font.pixelSize: 15 * root.unit
    }
}
