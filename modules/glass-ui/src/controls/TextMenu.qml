// SPDX-License-Identifier: MIT
import QtQuick

// The context menu of a text field or area.
Menu {
    id: control
    required property Item editor
    readonly property bool hasSelection: editor.selectedText.length > 0
    readonly property bool secret: editor instanceof TextInput && editor.echoMode !== TextInput.Normal
    // TextInput reports these as edits of its user, TextEdit only what is typed.
    function edit(change: var) {
        const before = editor.text
        change()
        if (editor instanceof TextEdit && editor.text !== before) editor.textEdited()
    }
    MenuItem {
        text: qsTr("Undo")
        enabled: control.editor.canUndo
        onTriggered: control.edit(() => control.editor.undo())
    }
    MenuItem {
        text: qsTr("Redo")
        enabled: control.editor.canRedo
        onTriggered: control.edit(() => control.editor.redo())
    }
    MenuSeparator {}
    MenuItem {
        text: qsTr("Cut")
        enabled: control.hasSelection && !control.editor.readOnly && !control.secret
        onTriggered: control.edit(() => control.editor.cut())
    }
    MenuItem {
        text: qsTr("Copy")
        enabled: control.hasSelection && !control.secret
        onTriggered: control.editor.copy()
    }
    MenuItem {
        text: qsTr("Paste")
        enabled: control.editor.canPaste
        onTriggered: control.edit(() => control.editor.paste())
    }
    MenuItem {
        text: qsTr("Delete")
        enabled: control.hasSelection && !control.editor.readOnly
        onTriggered: control.edit(() => control.editor.remove(control.editor.selectionStart, control.editor.selectionEnd))
    }
    MenuSeparator {}
    MenuItem {
        text: qsTr("Select All")
        enabled: control.editor.length > 0
        onTriggered: control.editor.selectAll()
    }
}
