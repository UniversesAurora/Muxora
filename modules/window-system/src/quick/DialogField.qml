// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// The control of one field of a dialog. Its object name is the field's ID.
Loader {
    id: root
    required property DialogWindow dialog
    required property var field
    // Whether the label stands beside it already.
    property bool labelled: false
    signal ready(Item control)

    function store(value: var) { dialog.setValue(field.id, value) }
    onLoaded: {
        item.objectName = field.id
        ready(item)
    }
    sourceComponent: ({ integer: number, check: labelled ? toggle : check, choice: choice, lines: lines, keys: keys })[field.kind]
        ?? (field.choices.length > 0 ? combo : line)

    Component {
        id: line
        TextField {
            Accessible.name: root.field.label
            text: root.field.value ?? ""
            echoMode: root.field.kind === "password" ? TextInput.Password : TextInput.Normal
            onTextEdited: root.store(text)
        }
    }
    Component {
        id: combo
        ChoiceField {
            Accessible.name: root.field.label
            text: root.field.value ?? ""
            choices: root.field.choices.map(choice => choice.label)
            values: root.field.choices.map(choice => choice.value)
            onTextEdited: root.store(text)
            onPicked: text => root.store(text)
        }
    }
    Component {
        id: check
        CheckBox {
            text: root.field.label
            checked: root.field.value ?? false
            onToggled: root.store(checked)
        }
    }
    Component {
        id: toggle
        Switch {
            Accessible.name: root.field.label
            controlSize: GlassTheme.Small
            checked: root.field.value ?? false
            onToggled: root.store(checked)
        }
    }
    Component {
        id: choice
        ComboBox {
            Accessible.name: root.field.label
            textRole: "label"
            model: root.field.choices
            currentIndex: root.field.choices.findIndex(choice => choice.value === root.field.value)
            onActivated: index => root.store(root.field.choices[index].value)
        }
    }
    Component {
        id: number
        NumberField {
            Accessible.name: root.field.label
            minimum: root.field.minimum
            maximum: root.field.maximum
            suffix: root.field.suffix
            emptyText: root.field.emptyText
            number: root.field.value ?? 0
            onEdited: number => root.store(Math.round(number))
        }
    }
    Component {
        id: keys
        KeyField {
            Accessible.name: root.field.label
            sequence: root.field.value ?? ""
            onEdited: root.store(sequence)
        }
    }
    Component {
        id: lines
        TextArea {
            editor.Accessible.name: root.field.label
            readOnly: root.field.readOnly
            text: root.field.value ?? ""
            onTextEdited: root.store(text)
        }
    }
}
