import QtQuick
import QtQuick.Templates as T
import GlassUi

// Completion list anchored to the terminal cursor, modelled as a compact version
// of the command panel results list without stealing focus from the terminal.
Item {
    id: root
    required property QtObject autocomplete
    required property Item terminal
    readonly property real unit: GlassTheme.unit
    readonly property int maxVisibleRows: 8
    readonly property real cornerRadius: 12 * unit
    readonly property real listMargin: 4 * unit
    readonly property real rowHeight: 24 * unit
    readonly property real gap: 4 * unit
    readonly property real edgeMargin: 6 * unit
    readonly property rect cursor: autocomplete?.cursorRect ?? Qt.rect(0, 0, 0, 0)
    readonly property var rows: autocomplete?.rows ?? []
    readonly property int current: autocomplete?.current ?? -1
    readonly property string notice: autocomplete?.notice ?? ""
    readonly property real noticeHeight: notice.length > 0 ? 24 * unit : 0
    readonly property real listNaturalHeight: rows.length > 0 ? Math.min(rows.length, maxVisibleRows) * rowHeight + 2 * listMargin : 0
    readonly property real naturalHeight: listNaturalHeight + noticeHeight
    readonly property real paneWidth: parent ? parent.width : 0
    readonly property real paneHeight: parent ? parent.height : 0
    readonly property real spaceBelow: Math.max(0, paneHeight - (cursor.y + cursor.height + gap) - edgeMargin)
    readonly property real spaceAbove: Math.max(0, (cursor.y - gap) - edgeMargin)
    readonly property bool openAbove: naturalHeight > spaceBelow && spaceAbove > spaceBelow

    objectName: "TerminalAutocompletePopup"
    Accessible.role: Accessible.PopupMenu
    focus: false
    activeFocusOnTab: false
    visible: rows.length > 0 || notice.length > 0
    width: Math.max(0, Math.min(380 * unit, paneWidth - 2 * edgeMargin))
    height: Math.min(naturalHeight, openAbove ? spaceAbove : spaceBelow)
    x: Math.max(edgeMargin, Math.min(cursor.x, paneWidth - width - edgeMargin))
    y: openAbove
        ? Math.max(edgeMargin, cursor.y - gap - height)
        : Math.min(Math.max(edgeMargin, paneHeight - height - edgeMargin), cursor.y + cursor.height + gap)

    TerminalGlass {
        terminal: root.terminal
        radius: root.cornerRadius
    }

    // Absorbs pointer events on the popup surface so they do not reach the terminal below.
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        hoverEnabled: true
        onWheel: wheel => wheel.accepted = true
    }

    ListView {
        id: list
        objectName: "TerminalAutocompleteList"
        readonly property real margin: root.listMargin
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: noticeBar.visible ? noticeBar.top : parent.bottom
        anchors.topMargin: margin
        anchors.bottomMargin: margin
        visible: root.rows.length > 0
        clip: true
        focus: false
        activeFocusOnTab: false
        keyNavigationEnabled: false
        boundsBehavior: Flickable.StopAtBounds
        acceptedButtons: Qt.NoButton
        model: root.rows
        currentIndex: root.current
        highlightFollowsCurrentItem: false
        T.ScrollBar.vertical: ScrollBar {
            topPadding: 6 * root.unit
            bottomPadding: 6 * root.unit
        }
        Connections {
            target: root.autocomplete
            function onCurrentChanged() { Qt.callLater(list.showCurrent) }
        }
        function showCurrent() {
            if (root.autocomplete && root.autocomplete.current >= 0)
                positionViewAtIndex(root.autocomplete.current, ListView.Contain)
        }
        delegate: Item {
            id: row
            required property int index
            required property var modelData
            objectName: "TerminalAutocompleteRow/" + index
            readonly property bool current: index === root.current
            width: ListView.view ? ListView.view.width : 0
            height: root.rowHeight
            Accessible.role: Accessible.ListItem
            Accessible.name: modelData.text
            Accessible.description: modelData.detail
            Accessible.selected: current
            Accessible.onPressAction: if (root.autocomplete) root.autocomplete.activate(row.index)

            RoundRect {
                anchors.fill: parent
                anchors.leftMargin: list.margin
                anchors.rightMargin: list.margin
                radius: Math.min(height / 2, root.cornerRadius - list.margin)
                visible: row.current
                color: GlassTheme.ink(0.1)
            }
            Symbol {
                id: symbol
                x: 10 * root.unit
                anchors.verticalCenter: parent.verticalCenter
                name: row.modelData.symbol
                shaded: true
                size: 14 * root.unit
            }
            Text {
                id: detail
                anchors.verticalCenter: parent.verticalCenter
                anchors.right: parent.right
                anchors.rightMargin: 10 * root.unit
                visible: text.length > 0
                width: Math.min(implicitWidth, Math.max(0, (row.width - symbol.x - symbol.width - 28 * root.unit) * 0.45))
                text: row.modelData.detail
                textFormat: Text.PlainText
                font: GlassTheme.fontOf(GlassTheme.Small)
                color: GlassTheme.secondaryLabel
                horizontalAlignment: Text.AlignRight
                elide: Text.ElideRight
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                anchors.left: symbol.right
                anchors.leftMargin: 8 * root.unit
                anchors.right: detail.visible ? detail.left : parent.right
                anchors.rightMargin: 10 * root.unit
                text: row.modelData.richText
                textFormat: Text.StyledText
                font: GlassTheme.fontOf(GlassTheme.Regular)
                color: GlassTheme.glassLabel
                elide: Text.ElideRight
            }
            MouseArea {
                anchors.fill: parent
                onClicked: if (root.autocomplete) root.autocomplete.activate(row.index)
            }
        }
    }

    Item {
        id: noticeBar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: root.noticeHeight
        visible: root.notice.length > 0

        Rectangle {
            visible: root.rows.length > 0
            x: 10 * root.unit
            width: parent.width - 2 * x
            height: 1 / Screen.devicePixelRatio
            color: GlassTheme.separator
        }
        Label {
            objectName: "TerminalAutocompleteNotice"
            anchors.fill: parent
            leftPadding: 10 * root.unit
            rightPadding: 10 * root.unit
            verticalAlignment: Text.AlignVCenter
            font: GlassTheme.fontOf(GlassTheme.Small)
            color: GlassTheme.secondaryLabel
            elide: Text.ElideRight
            text: root.notice
        }
    }
}
