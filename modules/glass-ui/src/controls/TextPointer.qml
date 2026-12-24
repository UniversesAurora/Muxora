// SPDX-License-Identifier: MIT
import QtQuick

// Places the cursor of a text field or area and selects with the mouse. Those of
// Qt wait with a press until the pointer has gone some way, and forget it when
// that takes longer than a press and hold.
MouseArea {
    id: root
    required property Item editor
    property int presses: 0 // in a row at one place
    property point last

    anchors.fill: parent
    cursorShape: Qt.IBeamCursor
    preventStealing: true
    onPressed: event => {
        const near = Math.abs(event.x - last.x) + Math.abs(event.y - last.y) < Application.styleHints.startDragDistance
        presses = next.running && near ? presses % 3 + 1 : 1
        last = Qt.point(event.x, event.y)
        next.restart()

        if (editor.preeditText) Qt.inputMethod.commit()
        editor.forceActiveFocus(Qt.MouseFocusReason)
        const at = editor.positionAt(event.x, event.y)
        if (presses === 3) {
            editor.selectAll()
        } else if (presses === 2) {
            editor.cursorPosition = at
            editor.selectWord()
        } else if (event.modifiers & Qt.ShiftModifier) {
            editor.moveCursorSelection(at, TextInput.SelectCharacters)
        } else {
            editor.deselect()
            editor.cursorPosition = at
        }
    }
    onPositionChanged: event => {
        if (presses < 3)
            editor.moveCursorSelection(editor.positionAt(event.x, event.y), presses === 2 ? TextInput.SelectWords : TextInput.SelectCharacters)
    }
    Timer {
        id: next
        interval: Application.styleHints.mouseDoubleClickInterval
    }
}
