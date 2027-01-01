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
    Connections {
        target: root.dialog
        function onValuesChanged() {
            if (!root.item || root.field.kind === "info") return
            const value = root.dialog.values[root.field.id]
            if (root.field.kind === "choice") {
                const next = root.field.choices.findIndex(choice => choice.value === value)
                if (next >= 0 && root.item.currentIndex !== next) root.item.currentIndex = next
                return
            }
            const property = ({ check: "checked", integer: "number", keys: "sequence" })[root.field.kind] ?? "text"
            const next = property === "checked" ? Boolean(value) : property === "number" ? Number(value ?? 0) : String(value ?? "")
            if (root.item[property] !== next) root.item[property] = next
        }
    }
    sourceComponent: ({ integer: number, check: labelled ? toggle : check, choice: choice, lines: lines, keys: keys, info: info })[field.kind]
        ?? (field.choices.length > 0 ? combo : line)

    Component {
        id: line
        TextField {
            // Qt blanks Accessible.name when passwordEdit is set.
            Accessible.name: root.field.label
            Accessible.description: root.field.kind === "password" ? root.field.label : ""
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
    Component {
        id: info
        Label {
            Accessible.role: Accessible.StaticText
            Accessible.name: root.field.label
            Accessible.description: text
            text: String(root.dialog.values[root.field.id] ?? "")
            color: GlassTheme.secondaryLabel
            horizontalAlignment: Text.AlignRight
            elide: Text.ElideMiddle
        }
    }
}
