// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// What matches in a command panel. Lies on glass with corners of `cornerRadius`.
Item {
    id: root
    required property CommandPanel panel
    property bool interactive: true
    property real cornerRadius: 26 * GlassTheme.unit
    readonly property real natural: (heading.visible ? heading.height : 0)
        + (panel.rows.length ? panel.rows.length * list.rowHeight + 2 * list.margin : 44 * GlassTheme.unit)

    Label {
        id: heading
        objectName: "PanelHeading"
        x: 20 * GlassTheme.unit
        width: parent.width - 2 * x
        height: 38 * GlassTheme.unit
        topPadding: 6 * GlassTheme.unit
        visible: root.panel.heading.length > 0
        text: root.panel.heading
        font.pixelSize: 11 * GlassTheme.unit
        font.weight: Font.DemiBold
        color: GlassTheme.secondaryLabel
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        Rectangle {
            y: parent.height - height
            width: parent.width
            height: 1 / Screen.devicePixelRatio
            color: GlassTheme.separator
        }
    }
    Text {
        objectName: "PanelEmpty"
        anchors.fill: parent
        anchors.topMargin: heading.visible ? heading.height : 0
        visible: !root.panel.rows.length
        text: root.panel.emptyText
        font: GlassTheme.fontOf(GlassTheme.Regular)
        color: GlassTheme.secondaryLabel
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
    // It ends before the edge, where the corners would cut a selected row.
    FontMetrics { id: metrics; font: GlassTheme.fontOf(GlassTheme.Small) }
    ListView {
        id: list
        objectName: "PanelList"
        readonly property real margin: 7 * GlassTheme.unit
        // All alike, so that they line up.
        readonly property bool twoLines: root.panel.rows.some(row => row.detail.length > 0)
        readonly property bool symbols: root.panel.rows.some(row => row.symbol.length > 0)
        readonly property real rowHeight: (twoLines ? 44 : 32) * GlassTheme.unit
        anchors.fill: parent
        anchors.topMargin: (heading.visible ? heading.height : 0) + margin
        anchors.bottomMargin: margin
        clip: true
        interactive: root.interactive
        Accessible.ignored: !root.interactive
        boundsBehavior: Flickable.StopAtBounds
        acceptedButtons: Qt.NoButton // Of the mouse; a finger scrolls.
        model: root.panel.rows
        currentIndex: root.panel.current
        highlightFollowsCurrentItem: false
        T.ScrollBar.vertical: ScrollBar {
            topPadding: 13 * GlassTheme.unit
            bottomPadding: 13 * GlassTheme.unit
        }
        Connections {
            target: root.panel
            function onCurrentChanged() { Qt.callLater(list.showCurrent) }
        }
        function showCurrent() { positionViewAtIndex(Math.max(0, root.panel.current), ListView.Contain) }
        delegate: Item {
            id: row
            required property int index
            required property var modelData
            objectName: "PanelRow/" + modelData.id
            readonly property bool current: index === root.panel.current
            // As many as fit in half of the row: the title says more.
            readonly property var shownKeys: {
                let room = (width - titles.x - 32 * GlassTheme.unit) / 2
                return modelData.keys.filter(key => (room -= metrics.advanceWidth(key) + 18 * GlassTheme.unit) >= 0)
            }
            readonly property color ink: modelData.enabled ? GlassTheme.label : GlassTheme.disabledLabel
            width: ListView.view.width
            height: list.rowHeight
            enabled: modelData.enabled
            Accessible.ignored: !root.interactive
            Accessible.role: Accessible.ListItem
            Accessible.name: modelData.title
            Accessible.description: [modelData.detail, ...modelData.keys].filter(part => part).join(", ")
            Accessible.selected: current
            Accessible.onPressAction: root.panel.activate(row.index)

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
                x: 20 * GlassTheme.unit
                anchors.verticalCenter: parent.verticalCenter
                visible: list.symbols
                enabled: row.modelData.enabled
                name: row.modelData.symbol
                shaded: true
                size: 20 * GlassTheme.unit
            }
            Column {
                id: titles
                objectName: "PanelRowTitle"
                anchors.verticalCenter: parent.verticalCenter
                x: list.symbols ? symbol.x + symbol.width + 12 * GlassTheme.unit : symbol.x
                width: keys.x - x - (keys.width > 0 ? 12 * GlassTheme.unit : 0)
                spacing: 1 * GlassTheme.unit
                Text {
                    width: parent.width
                    text: row.modelData.title
                    textFormat: Text.PlainText
                    font: GlassTheme.fontOf(GlassTheme.Regular)
                    color: row.ink
                    elide: Text.ElideRight
                }
                Text {
                    width: parent.width
                    visible: text.length > 0
                    text: row.modelData.detail
                    textFormat: Text.PlainText
                    font: GlassTheme.fontOf(GlassTheme.Small)
                    color: row.modelData.enabled ? GlassTheme.secondaryLabel : GlassTheme.disabledLabel
                    elide: Text.ElideRight
                }
            }
            Row {
                id: keys
                objectName: "PanelRowKeys"
                anchors.verticalCenter: parent.verticalCenter
                x: parent.width - width - 20 * GlassTheme.unit
                spacing: 6 * GlassTheme.unit
                Repeater {
                    model: row.shownKeys
                    RoundRect {
                        required property string modelData
                        implicitWidth: label.implicitWidth + 12 * GlassTheme.unit
                        implicitHeight: 18 * GlassTheme.unit
                        radius: 5 * GlassTheme.unit
                        color: GlassTheme.ink(0.08)
                        Text {
                            id: label
                            anchors.centerIn: parent
                            text: parent.modelData
                            font: GlassTheme.fontOf(GlassTheme.Small)
                            color: row.modelData.enabled ? GlassTheme.secondaryLabel : GlassTheme.disabledLabel
                        }
                    }
                }
            }
            MouseArea {
                id: area
                anchors.fill: parent
                enabled: root.interactive
                onPressed: root.panel.select(row.index)
                onClicked: root.panel.activate(row.index)
            }
            HoverHandler { id: pointer; enabled: root.interactive }
            Loader {
                active: pointer.hovered && row.modelData.toolTip.length > 0
                sourceComponent: ToolTip {
                    parent: area
                    popupType: T.Popup.Window
                    visible: true
                    text: row.modelData.toolTip
                }
            }
        }
    }
}
