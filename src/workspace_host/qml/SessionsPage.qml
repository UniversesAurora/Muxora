import QtQuick

// The user's own sessions in their folders, and the hosts of the OpenSSH
// configuration. A double click or Enter opens a terminal on one.
FocusScope {
    id: root
    required property QtObject sessions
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

    Flow {
        id: actions
        x: 8 * root.scale
        y: 8 * root.scale
        width: parent.width - 16 * root.scale
        spacing: 8 * root.scale
        PageButton { objectName: "SessionsConnect"; look: root; primary: true; text: root.texts.connect; onClicked: root.sessions.connectQuickly() }
        PageButton { objectName: "SessionsNew"; look: root; text: root.texts.create; onClicked: root.sessions.create() }
    }
    PageField {
        id: search
        objectName: "SessionsFilter"
        look: root
        anchors.top: actions.bottom
        anchors.topMargin: 8 * root.scale
        x: 8 * root.scale
        width: parent.width - 16 * root.scale
        placeholderText: root.texts.filter
        onTextChanged: root.sessions.filter = text
        Keys.onEscapePressed: clear()
        Keys.onDownPressed: list.forceActiveFocus()
    }

    Label {
        id: notice
        objectName: "SessionsNotice"
        anchors.top: search.bottom
        anchors.topMargin: 12 * root.scale
        x: 10 * root.scale
        width: parent.width - 20 * root.scale
        visible: text !== ""
        wrapMode: Text.Wrap
        elide: Text.ElideNone
        color: root.colors.mutedText
        text: root.sessions.problem !== "" ? root.sessions.problem : list.count === 0 && search.text === "" ? root.texts.empty : ""
    }

    ListView {
        id: list
        objectName: "SessionsList"
        anchors.top: notice.visible ? notice.bottom : search.bottom
        anchors.topMargin: 8 * root.scale
        anchors.bottom: parent.bottom
        width: parent.width
        clip: true
        focus: true
        activeFocusOnTab: true
        boundsBehavior: Flickable.StopAtBounds
        currentIndex: -1
        highlightMoveDuration: 0
        model: root.sessions
        Accessible.role: Accessible.List
        onCurrentIndexChanged: root.sessions.current = currentIndex
        Connections {
            target: root.sessions
            function onCurrentChanged() { list.currentIndex = root.sessions.current }
        }
        Keys.onReturnPressed: root.sessions.activate()
        Keys.onEnterPressed: root.sessions.activate()
        Keys.onDeletePressed: if (currentItem && ["session", "host"].includes(currentItem.model.kind)) root.sessions.remove()
        delegate: Rectangle {
            id: row
            required property var model
            required property int index
            readonly property color ink: ListView.isCurrentItem ? root.colors.selectionText : root.colors.text
            objectName: "Session-" + model.name
            width: list.width
            height: root.controlHeight
            color: ListView.isCurrentItem ? root.colors.selection : rowHover.hovered && model.kind !== "group" ? root.colors.buttonHover : "transparent"
            Accessible.role: Accessible.ListItem
            Accessible.name: model.address ? model.name + ", " + model.address : model.name
            PageIcon {
                id: arrow
                visible: row.model.kind === "folder"
                name: "down"
                color: row.ink
                width: 14 * root.scale
                x: (10 + 14 * row.model.depth) * root.scale
                anchors.verticalCenter: parent.verticalCenter
                rotation: row.model.open ? 0 : -90
            }
            Label {
                id: name
                x: row.model.kind === "group" ? 10 * root.scale : arrow.x + arrow.width + 4 * root.scale
                width: Math.min(implicitWidth, parent.width - x - 8 * root.scale)
                height: parent.height
                text: row.model.name
                color: row.model.kind === "group" ? root.colors.mutedText : row.ink
            }
            Label {
                anchors.left: name.right
                anchors.leftMargin: 10 * root.scale
                anchors.right: parent.right
                anchors.rightMargin: 8 * root.scale
                height: parent.height
                text: row.model.address
                color: row.ListView.isCurrentItem ? root.colors.selectionText : root.colors.mutedText
            }
            HoverHandler { id: rowHover }
            TapHandler {
                onTapped: list.forceActiveFocus()
                onDoubleTapped: root.sessions.activate()
            }
            // Before the menu of the right button opens.
            TapHandler {
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onPressedChanged: if (pressed) list.currentIndex = row.index
            }
        }
    }
}
