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
    // What the press selected; dragging adds to it on either side.
    property var first: [0, 0]

    // The character, word or paragraph at a position.
    function unitAt(at: int): var {
        if (presses === 1) return [at, at]
        if (presses === 2) {
            editor.cursorPosition = at
            editor.selectWord()
            return [editor.selectionStart, editor.selectionEnd]
        }
        if (editor instanceof TextInput) return [0, editor.length]
        const text = editor.getText(0, editor.length)
        const end = text.indexOf("\n", at)
        return [at > 0 ? text.lastIndexOf("\n", at - 1) + 1 : 0, end < 0 ? text.length : end]
    }
    // The cursor goes to the side of `at`.
    function selectTo(at: int) {
        const unit = unitAt(at)
        if (unit[0] < first[0]) editor.select(first[1], unit[0])
        else editor.select(first[0], Math.max(first[1], unit[1]))
    }

    anchors.fill: parent
    cursorShape: Qt.IBeamCursor
    preventStealing: true
    onPressed: event => {
        if (event.source !== Qt.MouseEventNotSynthesized) {
            // A finger scrolls, and brings up the keyboard: Qt does that.
            event.accepted = false
            return
        }
        const near = Math.abs(event.x - last.x) + Math.abs(event.y - last.y) < Application.styleHints.startDragDistance
        const extending = event.modifiers & Qt.ShiftModifier
        presses = !extending && next.running && near ? presses % 3 + 1 : 1
        last = Qt.point(event.x, event.y)
        next.restart()

        if (editor.preeditText) Qt.inputMethod.commit()
        editor.forceActiveFocus(Qt.MouseFocusReason)
        const at = editor.positionAt(event.x, event.y)
        if (extending) {
            const from = editor.cursorPosition === editor.selectionStart ? editor.selectionEnd : editor.selectionStart
            first = [from, from]
        } else {
            first = unitAt(at)
        }
        selectTo(at)
    }
    onPositionChanged: event => selectTo(editor.positionAt(event.x, event.y))
    Timer {
        id: next
        interval: Application.styleHints.mouseDoubleClickInterval
    }
}
