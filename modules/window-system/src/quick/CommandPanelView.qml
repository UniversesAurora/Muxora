// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// The command palette and all other lists to choose from, after Spotlight:
// a bar to type in and below it, a piece of glass of its own, what matches.
// The window has `room` around both for their shadow.
Item {
    id: root
    required property CommandPanel panel
    readonly property real unit: GlassTheme.unit
    readonly property real room: Math.round(48 * unit)
    readonly property real barHeight: 52 * unit
    readonly property real gap: 10 * unit
    readonly property real tallestList: 410 * unit
    implicitWidth: Math.round(600 * unit) + 2 * room
    implicitHeight: barHeight + gap + tallestList + 2 * room
    // Whether something is drawn there.
    function covers(at: point): bool {
        return bar.contains(bar.mapFromItem(root, at)) || results.contains(results.mapFromItem(root, at))
    }

    // It comes a little too large and settles.
    SpringValue {
        id: arrival
        response: 0.28
        damping: 0.68
        tolerance: 0.001
        Component.onCompleted: {
            jump(0)
            target = Qt.binding(() => behind.ready ? 1 : 0)
        }
    }
    opacity: Math.max(0, Math.min(1, arrival.value))
    transform: Scale {
        origin.x: root.width / 2
        origin.y: root.room + root.barHeight / 2
        xScale: GlassTheme.reduceMotion ? 1 : 1.12 - 0.12 * arrival.value
        yScale: xScale
    }

    WindowBackdrop {
        id: behind
        anchors.fill: parent
    }

    GlassPanel {
        id: bar
        backdrop: behind.available ? behind : null
        x: root.room
        y: root.room
        width: root.width - 2 * root.room
        height: root.barHeight
        cornerRadius: height / 2

        TextField {
            id: search
            objectName: "PanelSearch"
            anchors.fill: parent
            focus: true
            leftPadding: 24 * root.unit
            rightPadding: 24 * root.unit
            font: ControlFont.sized(GlassTheme.baseFont, 20 * root.unit)
            placeholderText: root.panel.placeholder
            background: null
            onTextChanged: root.panel.search(text)
            onAccepted: root.panel.accept()
        }
    }

    GlassPanel {
        id: results
        backdrop: bar.backdrop
        x: bar.x
        y: bar.y + bar.height + root.gap
        width: bar.width
        height: length.value
        cornerRadius: 26 * root.unit

        SpringValue {
            id: length
            response: 0.2
            damping: 0.95
            enabled: behind.ready && !GlassTheme.reduceMotion
            target: Math.min(root.height - results.y - root.room,
                (heading.visible ? heading.height : 0) + (root.panel.rows.length ? root.panel.rows.length * list.rowHeight + 2 * list.margin : 44 * root.unit))
        }

        Label {
            id: heading
            objectName: "PanelHeading"
            x: 20 * root.unit
            width: parent.width - 2 * x
            height: 38 * root.unit
            topPadding: 6 * root.unit
            visible: root.panel.heading.length > 0
            text: root.panel.heading
            font.pixelSize: 11 * root.unit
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
        ListView {
            id: list
            objectName: "PanelList"
            readonly property real margin: 7 * root.unit
            // All alike, so that they line up.
            readonly property bool twoLines: root.panel.rows.some(row => row.detail.length > 0)
            readonly property bool symbols: root.panel.rows.some(row => row.symbol.length > 0)
            readonly property real rowHeight: (twoLines ? 44 : 32) * root.unit
            anchors.fill: parent
            anchors.topMargin: (heading.visible ? heading.height : 0) + margin
            anchors.bottomMargin: margin
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            acceptedButtons: Qt.NoButton // Of the mouse; a finger scrolls.
            model: root.panel.rows
            currentIndex: root.panel.current
            highlightFollowsCurrentItem: false
            T.ScrollBar.vertical: ScrollBar {
                topPadding: 13 * root.unit
                bottomPadding: 13 * root.unit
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
                readonly property color ink: modelData.enabled ? GlassTheme.label : GlassTheme.disabledLabel
                width: ListView.view.width
                height: list.rowHeight
                Accessible.role: Accessible.ListItem
                Accessible.name: modelData.title
                Accessible.selected: current

                RoundRect {
                    anchors.fill: parent
                    anchors.leftMargin: list.margin
                    anchors.rightMargin: list.margin
                    radius: Math.min(height / 2, results.cornerRadius - list.margin)
                    visible: row.current
                    color: GlassTheme.ink(0.1)
                }
                Symbol {
                    id: symbol
                    x: 20 * root.unit
                    anchors.verticalCenter: parent.verticalCenter
                    visible: list.symbols
                    name: row.modelData.symbol
                    size: 20 * root.unit
                    color: row.ink
                }
                Column {
                    anchors.verticalCenter: parent.verticalCenter
                    x: list.symbols ? symbol.x + symbol.width + 12 * root.unit : symbol.x
                    width: keys.x - x - 12 * root.unit
                    spacing: 1 * root.unit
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
                    anchors.verticalCenter: parent.verticalCenter
                    x: parent.width - width - 20 * root.unit
                    spacing: 6 * root.unit
                    Repeater {
                        model: row.modelData.keys
                        RoundRect {
                            required property string modelData
                            implicitWidth: label.implicitWidth + 12 * root.unit
                            implicitHeight: 18 * root.unit
                            radius: 5 * root.unit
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
                    onPressed: root.panel.select(row.index)
                    onClicked: root.panel.activate(row.index)
                }
                HoverHandler { id: pointer }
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
}
