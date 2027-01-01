// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// The content of a dialog that is a sheet: title and text, the fields as rows
// of a card, those of several lines below it, which share the height left
// over if it is more than they need, and the buttons. The buttons stay in
// sight when the rest scrolls.
FocusScope {
    id: root
    required property DialogWindow dialog
    signal ready(Item control)
    function shows(field: var): bool { return dialog.shown.includes(field.id) }

    readonly property real unit: GlassTheme.unit
    readonly property real margin: 20 * unit
    readonly property var rows: dialog.fields.filter(field => field.kind !== "lines")
    readonly property var lines: dialog.fields.filter(field => field.kind === "lines")
    readonly property int shownLines: lines.filter(shows).length
    readonly property real linesHeight: shownLines * 130 * unit // that they need
    implicitWidth: Math.max(440 * unit, buttons.implicitWidth + 2 * margin)
    implicitHeight: margin + top.height + linesHeight + 16 * unit + buttons.height + margin

    Flickable {
        id: fields
        objectName: "DialogFields"
        width: parent.width
        height: Math.min(contentHeight, room)
        readonly property real room: buttons.y - 16 * root.unit
        contentHeight: root.margin + top.height + area.height
        interactive: contentHeight > height
        clip: interactive
        boundsBehavior: Flickable.StopAtBounds
        acceptedButtons: Qt.NoButton // Of the mouse; a finger scrolls.
        T.ScrollBar.vertical: ScrollBar {}
        readonly property Item focused: Window.activeFocusItem
        onFocusedChanged: showFocused()
        onHeightChanged: showFocused()
        function showFocused() {
            let entry = focused
            while (entry && !(entry instanceof CardRow) && entry.parent !== area) entry = entry.parent
            if (!entry) return
            const y = entry.mapToItem(contentItem, 0, 0).y
            contentY = Math.min(Math.max(contentY, y + entry.height - height), y)
        }

        Column {
            id: top
            x: root.margin
            y: root.margin
            width: root.width - 2 * x
            spacing: 6 * root.unit
            Label {
                width: parent.width
                visible: text.length > 0
                text: root.dialog.title
                font.weight: Font.Bold
                wrapMode: Text.Wrap
            }
            Label {
                width: parent.width
                visible: root.dialog.textVisible
                text: root.dialog.text
                color: GlassTheme.secondaryLabel
                wrapMode: Text.Wrap
                Accessible.role: Accessible.StaticText
                Accessible.name: text
            }
            Row {
                spacing: 8 * root.unit
                visible: root.dialog.textVisible && root.dialog.textActions.length > 0
                Repeater {
                    model: root.dialog.textActions
                    delegate: Button {
                        required property var modelData
                        objectName: modelData.id
                        controlSize: GlassTheme.Small
                        text: modelData.text
                        onClicked: root.dialog.runAction(modelData.id)
                    }
                }
            }
            Item { width: 1; height: 4 * root.unit; visible: root.rows.length > 0 }
            Card {
                width: parent.width
                visible: root.rows.length > 0
                Repeater {
                    model: root.rows
                    delegate: CardRow {
                        id: row
                        required property var modelData
                        objectName: "DialogRow/" + modelData.id
                        readonly property string actionText: String(root.dialog.actionTexts[modelData.id] ?? "")
                        title: modelData.label
                        detail: modelData.detail ?? ""
                        visible: root.shows(modelData)
                        Row {
                            spacing: 8 * root.unit
                            readonly property real room: row.title ? Math.max(0.6 * row.width, row.width - row.titleWidth - 16 * root.unit) : row.width
                            readonly property real buttonRoom: actionButton.visible ? actionButton.implicitWidth + spacing : 0
                            DialogField {
                                anchors.verticalCenter: parent.verticalCenter
                                dialog: root.dialog
                                field: row.modelData
                                labelled: true
                                // Text has room to be typed, and the whole row without a label;
                                // the rest is as wide as it needs.
                                readonly property real available: Math.max(0, parent.room - parent.buttonRoom)
                                width: field.kind === "info" ? available : ["text", "password", "keys"].includes(field.kind)
                                    ? Math.max(0, Math.round(row.title ? 0.6 * row.width : row.width) - parent.buttonRoom)
                                    : Math.min(implicitWidth, available)
                                onReady: control => root.ready(control)
                            }
                            Button {
                                id: actionButton
                                objectName: row.modelData.id + "Action"
                                anchors.verticalCenter: parent.verticalCenter
                                controlSize: GlassTheme.Small
                                visible: row.actionText.length > 0
                                text: row.actionText
                                onClicked: root.dialog.triggerAction(row.modelData.id)
                            }
                        }
                    }
                }
            }
        }
        Column {
            id: area
            x: root.margin
            y: root.margin + top.height
            width: root.width - 2 * x
            height: root.shownLines ? Math.max(root.linesHeight, fields.room - y) : 0
            visible: root.shownLines > 0
            Repeater {
                model: root.lines
                delegate: Item {
                    id: part
                    required property var modelData
                    readonly property string actionText: String(root.dialog.actionTexts[modelData.id] ?? "")
                    width: area.width
                    visible: root.shows(modelData)
                    height: visible ? area.height / Math.max(1, root.shownLines) : 0
                    Item {
                        id: header
                        y: 10 * root.unit
                        width: parent.width
                        height: Math.max(label.implicitHeight, linesAction.visible ? linesAction.implicitHeight : 0)
                        visible: part.modelData.label.length > 0 || linesAction.visible
                        Label {
                            id: label
                            anchors.verticalCenter: parent.verticalCenter
                            width: parent.width - (linesAction.visible ? linesAction.width + 8 * root.unit : 0)
                            text: part.modelData.label
                            elide: Text.ElideRight
                        }
                        Button {
                            id: linesAction
                            objectName: part.modelData.id + "Action"
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            controlSize: GlassTheme.Small
                            visible: part.actionText.length > 0
                            text: part.actionText
                            onClicked: root.dialog.triggerAction(part.modelData.id)
                        }
                    }
                    Label {
                        id: linesDetail
                        objectName: part.modelData.id + "Detail"
                        y: header.visible ? header.y + header.height + 2 * root.unit : 10 * root.unit
                        width: parent.width
                        visible: text.length > 0
                        text: part.modelData.detail ?? ""
                        font: GlassTheme.fontOf(GlassTheme.Small)
                        color: GlassTheme.secondaryLabel
                        wrapMode: Text.Wrap
                    }
                    DialogField {
                        dialog: root.dialog
                        field: part.modelData
                        y: linesDetail.visible ? linesDetail.y + linesDetail.height + 6 * root.unit
                            : header.visible ? header.y + header.height + 6 * root.unit : 10 * root.unit
                        width: parent.width
                        height: Math.max(0, parent.height - y)
                        onReady: control => root.ready(control)
                    }
                }
            }
        }
    }
    Label {
        objectName: "DialogProblem"
        x: root.margin
        width: buttons.x - 12 * root.unit - x
        anchors.verticalCenter: buttons.verticalCenter
        maximumLineCount: 2
        elide: Text.ElideRight
        wrapMode: Text.Wrap
        text: root.dialog.problem || root.dialog.note
        color: GlassTheme.secondaryLabel
        font: GlassTheme.fontOf(GlassTheme.Small)
        Accessible.role: text.length > 0 ? Accessible.StaticText : Accessible.NoRole
        Accessible.name: text
    }
    Row {
        id: buttons
        x: root.width - width - root.margin
        y: root.height - height - root.margin
        spacing: 8 * root.unit
        Button {
            objectName: "DialogDiscard"
            controlSize: GlassTheme.Large
            visible: root.dialog.discardText.length > 0
            destructive: root.dialog.discardDestructive
            width: Math.max(84 * root.unit, implicitWidth)
            text: root.dialog.discardText
            onClicked: root.dialog.discard()
        }
        Button {
            objectName: "DialogCancel"
            controlSize: GlassTheme.Large
            visible: root.dialog.cancellable
            width: Math.max(84 * root.unit, implicitWidth)
            text: root.dialog.cancelText
            onClicked: root.dialog.reject()
        }
        Button {
            objectName: "DialogAccept"
            controlSize: GlassTheme.Large
            highlighted: root.dialog.enterAccepts
            destructive: root.dialog.destructive
            enabled: root.dialog.acceptable
            width: Math.max(84 * root.unit, implicitWidth)
            text: root.dialog.acceptText
            onClicked: root.dialog.accept()
        }
    }
}
