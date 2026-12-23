import QtQuick

// The hosts of the OpenSSH configuration. A double click or Enter opens a
// terminal on one.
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
    readonly property real rowHeight: metrics.height + 10 * scale

    FontMetrics { id: metrics; font: root.bodyFont }

    component Label: Text {
        color: root.colors.text
        font: root.bodyFont
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
        textFormat: Text.PlainText
    }

    Rectangle {
        id: connect
        objectName: "SessionsConnect"
        x: 8 * root.scale
        y: 8 * root.scale
        width: Math.min(parent.width - 16 * root.scale, caption.implicitWidth + 24 * root.scale)
        height: root.rowHeight
        radius: 4 * root.scale
        color: hover.hovered ? root.colors.buttonHover : root.colors.raisedSurface
        border.color: root.colors.border
        Label {
            id: caption
            anchors.centerIn: parent
            width: Math.min(implicitWidth, parent.width - 8 * root.scale)
            text: root.texts.connect
        }
        HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
        TapHandler { onTapped: root.sessions.connectQuickly() }
    }

    Label {
        id: notice
        objectName: "SessionsNotice"
        anchors.top: connect.bottom
        anchors.topMargin: 12 * root.scale
        x: 10 * root.scale
        width: parent.width - 20 * root.scale
        visible: text !== ""
        wrapMode: Text.Wrap
        elide: Text.ElideNone
        color: root.colors.mutedText
        text: root.sessions.problem !== "" ? root.sessions.problem : list.count === 0 ? root.texts.empty : ""
    }

    ListView {
        id: list
        objectName: "SessionsList"
        anchors.top: notice.visible ? notice.bottom : connect.bottom
        anchors.topMargin: 8 * root.scale
        anchors.bottom: parent.bottom
        width: parent.width
        clip: true
        focus: true
        activeFocusOnTab: true
        boundsBehavior: Flickable.StopAtBounds
        currentIndex: -1
        model: root.sessions.hosts
        Accessible.role: Accessible.List
        Keys.onReturnPressed: if (currentItem) root.sessions.open(currentItem.modelData)
        Keys.onEnterPressed: if (currentItem) root.sessions.open(currentItem.modelData)
        delegate: Rectangle {
            id: row
            required property string modelData
            required property int index
            width: list.width
            height: root.rowHeight
            color: ListView.isCurrentItem ? root.colors.selection : rowHover.hovered ? root.colors.buttonHover : "transparent"
            Accessible.role: Accessible.ListItem
            Accessible.name: modelData
            Label {
                anchors.fill: parent
                leftPadding: 12 * root.scale
                rightPadding: 8 * root.scale
                text: row.modelData
                color: row.ListView.isCurrentItem ? root.colors.selectionText : root.colors.text
            }
            HoverHandler { id: rowHover }
            TapHandler {
                onTapped: { list.currentIndex = row.index; list.forceActiveFocus() }
                onDoubleTapped: root.sessions.open(row.modelData)
            }
        }
    }
}
