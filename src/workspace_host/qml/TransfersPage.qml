import QtQuick

// What is being copied, and what became of the rest.
FocusScope {
    id: root
    required property QtObject transfers
    required property var texts
    required property var colors
    required property font bodyFont
    required property font titleFont
    required property font subtitleFont
    required property font monoFont
    required property real scale
    readonly property real controlHeight: Math.round(metrics.height + 10 * scale)

    FontMetrics { id: metrics; font: root.bodyFont }

    component Label: Text {
        color: root.colors.text
        font: root.bodyFont
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
        textFormat: Text.PlainText
    }

    Row {
        id: actions
        x: 8 * root.scale
        y: 8 * root.scale
        spacing: 8 * root.scale
        PageButton { objectName: "TransfersPauseAll"; look: root; text: root.transfers.allPaused ? root.texts.resumeAll : root.texts.pauseAll; onClicked: root.transfers.pauseAll() }
        PageButton { objectName: "TransfersRemoveDone"; look: root; text: root.texts.removeDone; onClicked: root.transfers.removeDone() }
    }
    Label {
        anchors.top: actions.bottom
        anchors.topMargin: 12 * root.scale
        x: 10 * root.scale
        width: parent.width - 20 * root.scale
        visible: list.count === 0
        color: root.colors.mutedText
        text: root.texts.empty
    }

    ListView {
        id: list
        objectName: "TransfersList"
        readonly property var windowSystemContextKeys: ({transfersFocus: true})
        anchors.top: actions.bottom
        anchors.topMargin: 8 * root.scale
        anchors.bottom: parent.bottom
        width: parent.width
        clip: true
        focus: true
        activeFocusOnTab: true
        boundsBehavior: Flickable.StopAtBounds
        currentIndex: root.transfers.current
        highlightMoveDuration: 0
        keyNavigationEnabled: false
        model: root.transfers
        Accessible.role: Accessible.List
        Keys.onUpPressed: root.transfers.current = Math.max(0, root.transfers.current - 1)
        Keys.onDownPressed: root.transfers.current = Math.min(count - 1, root.transfers.current + 1)
        delegate: Rectangle {
            id: row
            required property var model
            required property int index
            readonly property bool chosen: root.transfers.current === index
            readonly property color ink: chosen ? root.colors.selectionText : root.colors.text
            objectName: "Transfer-" + model.name
            width: list.width
            height: 2 * metrics.height + 18 * root.scale
            color: chosen ? root.colors.selection : hover.hovered ? root.colors.buttonHover : "transparent"
            Accessible.role: Accessible.ListItem
            Accessible.name: model.name + ", " + model.state
            PageIcon {
                id: icon
                x: 8 * root.scale
                width: 16 * root.scale
                anchors.verticalCenter: parent.verticalCenter
                name: row.model.upload ? "upward" : "downward"
                color: row.ink
            }
            Column {
                anchors.left: icon.right
                anchors.leftMargin: 8 * root.scale
                anchors.right: buttons.left
                anchors.rightMargin: 8 * root.scale
                anchors.verticalCenter: parent.verticalCenter
                spacing: 3 * root.scale
                Label { width: parent.width; text: row.model.name + "  →  " + row.model.to; color: row.ink }
                Rectangle {
                    width: parent.width
                    height: 3 * root.scale
                    radius: height / 2
                    color: root.colors.border
                    Rectangle {
                        width: parent.width * row.model.progress
                        height: parent.height
                        radius: height / 2
                        color: row.model.failed ? root.colors.danger : root.colors.accent
                    }
                }
                Label {
                    width: parent.width
                    text: row.model.state + "  ·  " + row.model.detail
                    color: row.chosen ? row.ink : row.model.failed ? root.colors.danger : root.colors.mutedText
                }
            }
            // Before the menu of the right button opens, and before the buttons.
            TapHandler {
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onPressedChanged: if (pressed) { list.forceActiveFocus(); root.transfers.current = row.index }
            }
            HoverHandler { id: hover }
            Row {
                id: buttons
                anchors.right: parent.right
                anchors.rightMargin: 8 * root.scale
                anchors.verticalCenter: parent.verticalCenter
                PageButton {
                    objectName: "TransferToggle"
                    look: root
                    visible: row.model.progress < 1 || row.model.paused
                    drawing: row.model.paused ? "play" : "pause"
                    text: row.model.paused ? root.texts.resume : root.texts.pause
                    onClicked: { root.transfers.current = row.index; root.transfers.toggle() }
                }
                PageButton {
                    objectName: "TransferCancel"
                    look: root
                    drawing: "close"
                    text: root.texts.cancel
                    onClicked: { root.transfers.current = row.index; root.transfers.cancel() }
                }
            }
        }
    }
}
