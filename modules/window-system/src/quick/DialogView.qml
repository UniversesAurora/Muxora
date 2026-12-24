// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls.Basic as Basic

// A dialog's content, as QInputDialog lays it out: the text, each field
// under its label, and the buttons at the bottom right. Fields of several
// lines share the height left over.
Rectangle {
    id: root
    required property DialogWindow dialog
    readonly property SettingsStyle style: dialog.style
    readonly property real unit: style.unit
    readonly property real margin: 12 * unit
    readonly property var singleLine: dialog.fields.filter(field => field.kind !== "lines")
    readonly property var lines: dialog.fields.filter(field => field.kind === "lines")
    color: style.colors.surface
    // The scroll bars draw with these; their defaults are the system's colors.
    palette.mid: style.colors.border
    palette.dark: style.colors.muted
    palette.text: style.colors.text
    // The window sets the width; the text wraps to it.
    implicitWidth: buttons.implicitWidth + 2 * margin
    implicitHeight: header.height + (lines.length ? 8 * unit + lines.length * (100 * unit + labelHeight) : 0)
        + buttons.height + 12 * unit + 2 * margin
    readonly property real labelHeight: metrics.height + 4 * unit
    // Typing starts in the first field with its text selected, as in
    // QInputDialog; without any to fill in, on the accept button.
    readonly property string firstId: dialog.fields.find(field => !field.readOnly)?.id ?? ""
    function takeFocus(control) {
        if (control.objectName !== firstId) return
        // Several lines of text take the focus in their editor, not its frame.
        const target = control.editor ?? control
        target.forceActiveFocus(Qt.PopupFocusReason)
        if (target.selectAll) target.selectAll()
    }

    FontMetrics { id: metrics; font: root.style.font }

    component Label: Text {
        font: root.style.font
        color: root.style.colors.text
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
    }

    // The buttons stay in sight when there is more than fits on the screen.
    Flickable {
        id: fields
        objectName: "DialogFields"
        x: root.margin
        y: root.margin
        width: root.width - x // The scroll bar is in the margin.
        height: Math.min(contentHeight, linesArea.visible ? contentHeight : buttons.y - 12 * root.unit - y)
        contentHeight: header.height
        interactive: contentHeight > height
        clip: interactive
        boundsBehavior: Flickable.StopAtBounds
        Basic.ScrollBar.vertical: Basic.ScrollBar {}
        readonly property Item focused: Window.activeFocusItem
        onFocusedChanged: {
            let entry = focused
            while (entry && entry.parent !== header) entry = entry.parent
            if (entry) contentY = Math.max(Math.min(contentY, entry.y), entry.y + entry.height - height)
        }

        Column {
            id: header
            width: root.width - 2 * root.margin
            spacing: 8 * root.unit
            Label {
                width: parent.width
                visible: text.length > 0
                text: root.dialog.text
            }
            Repeater {
                model: root.singleLine
                delegate: Column {
                    id: field
                    required property var modelData
                    width: header.width
                    spacing: 4 * root.unit
                    Label { width: parent.width; visible: text.length > 0 && field.modelData.kind !== "check"; text: field.modelData.label }
                    Loader {
                        width: parent.width
                        sourceComponent: ({integer: numberField, check: checkField, choice: choiceField})[field.modelData.kind] ?? textField
                        Component {
                            id: textField
                            SettingTextField {
                                objectName: field.modelData.id
                                style: root.style
                                text: field.modelData.value ?? ""
                                echoMode: field.modelData.kind === "password" ? TextInput.Password : TextInput.Normal
                                onTextEdited: root.dialog.setValue(field.modelData.id, text)
                                Component.onCompleted: root.takeFocus(this)
                            }
                        }
                        Component {
                            id: checkField
                            SettingCheckBox {
                                objectName: field.modelData.id
                                style: root.style
                                text: field.modelData.label
                                checked: field.modelData.value ?? false
                                onToggled: root.dialog.setValue(field.modelData.id, checked)
                            }
                        }
                        Component {
                            id: choiceField
                            SettingComboBox {
                                objectName: field.modelData.id
                                Accessible.name: field.modelData.label
                                style: root.style
                                model: field.modelData.choices
                                currentChoice: field.modelData.value
                                onActivated: root.dialog.setValue(field.modelData.id, currentValue)
                                Component.onCompleted: root.takeFocus(this)
                            }
                        }
                        Component {
                            id: numberField
                            SettingSpinBox {
                                objectName: field.modelData.id
                                style: root.style
                                minimum: field.modelData.minimum
                                maximum: field.modelData.maximum
                                suffix: field.modelData.suffix
                                emptyText: field.modelData.emptyText
                                number: field.modelData.value ?? 0
                                onEdited: (number) => root.dialog.setValue(field.modelData.id, Math.round(number))
                                Component.onCompleted: root.takeFocus(this)
                            }
                        }
                    }
                }
            }
        }
    }

    Column {
        id: linesArea
        x: root.margin
        y: fields.y + header.height + 8 * root.unit
        width: header.width
        height: buttons.y - 12 * root.unit - y
        visible: root.lines.length > 0
        Repeater {
            model: root.lines
            delegate: Column {
                id: lineField
                required property var modelData
                width: linesArea.width
                height: linesArea.height / root.lines.length
                spacing: 4 * root.unit
                Label { id: lineLabel; width: parent.width; visible: text.length > 0; text: lineField.modelData.label }
                SettingTextArea {
                    objectName: lineField.modelData.id
                    style: root.style
                    width: parent.width
                    readOnly: lineField.modelData.readOnly
                    height: parent.height - (lineLabel.visible ? lineLabel.height + parent.spacing : 0)
                    text: lineField.modelData.value ?? ""
                    onTextChanged: root.dialog.setValue(lineField.modelData.id, text)
                    Component.onCompleted: root.takeFocus(this)
                }
            }
        }
    }

    Label {
        objectName: "DialogProblem"
        anchors.left: parent.left
        anchors.leftMargin: root.margin
        anchors.right: buttons.left
        anchors.rightMargin: 12 * root.unit
        anchors.verticalCenter: buttons.verticalCenter
        maximumLineCount: 2
        text: root.dialog.problem
    }

    Row {
        id: buttons
        anchors.right: parent.right
        anchors.rightMargin: root.margin
        anchors.bottom: parent.bottom
        anchors.bottomMargin: root.margin
        spacing: 6 * root.unit
        SettingButton {
            objectName: "DialogAccept"
            style: root.style
            text: root.dialog.acceptText
            enabled: root.dialog.acceptable
            implicitWidth: Math.max(80 * root.unit, implicitContentWidth + leftPadding + rightPadding)
            onClicked: root.dialog.accept()
            Component.onCompleted: if (!root.firstId) forceActiveFocus(Qt.PopupFocusReason)
        }
        SettingButton {
            objectName: "DialogCancel"
            style: root.style
            visible: root.dialog.cancellable
            text: root.dialog.cancelText
            implicitWidth: Math.max(80 * root.unit, implicitContentWidth + leftPadding + rightPadding)
            onClicked: root.dialog.reject()
        }
    }
}
