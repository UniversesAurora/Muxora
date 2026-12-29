import QtQuick

// Inline fish-style suggestion showing the remaining suffix of the top candidate.
Text {
    id: root
    required property QtObject autocomplete
    readonly property rect cursor: autocomplete?.cursorRect ?? Qt.rect(0, 0, 0, 0)

    objectName: "TerminalAutocompleteHint"
    x: cursor.x
    y: cursor.y
    height: cursor.height
    width: parent ? Math.max(0, parent.width - x - 8) : 0
    text: autocomplete?.inlineHint ?? ""
    textFormat: Text.PlainText
    font: autocomplete ? autocomplete.terminalFont : Qt.font({ pointSize: 10 })
    color: autocomplete?.hintColor ?? "#7f7f7f"
    opacity: 0.65
    verticalAlignment: Text.AlignVCenter
    elide: Text.ElideRight
    visible: text.length > 0 && width > 0
    enabled: false
    focus: false
}
