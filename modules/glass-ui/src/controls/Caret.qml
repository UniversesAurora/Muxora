// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// The text cursor, which fades in and out. It stays while it moves, and gives
// way to a selection.
RoundRect {
    id: root
    required property Item editor
    readonly property int half: Application.styleHints.cursorFlashTime / 2
    property bool dimmed: false

    width: 2 * GlassTheme.unit
    radius: width / 2
    color: GlassTheme.accent
    visible: editor.cursorVisible && editor.selectionStart === editor.selectionEnd
    opacity: dimmed ? 0 : 1
    Behavior on opacity { NumberAnimation { duration: 150 } }
    onVisibleChanged: dimmed = false
    Timer {
        id: blink
        interval: root.half
        repeat: true
        running: root.visible && root.half > 0
        onTriggered: root.dimmed = !root.dimmed
    }
    Connections {
        target: root.editor
        function onCursorPositionChanged() {
            root.dimmed = false
            if (blink.running) blink.restart()
        }
    }
}
