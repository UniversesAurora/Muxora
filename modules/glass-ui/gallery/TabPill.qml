// SPDX-License-Identifier: MIT
import QtQuick
import GlassUi

// One tab of the horizontal bars.
Item {
    id: pill
    required property int index
    required property int tabId
    required property string title
    required property string symbol
    property TabSet tabs
    property ListModel list
    property bool compact: false
    // Where there is little room, it is better used for the title.
    readonly property bool symbolShown: width >= 130
    readonly property bool current: tabs.current === tabId
    readonly property bool lit: hover.hovered && !current

    RoundRect {
        anchors.fill: parent
        radius: height / 2
        color: GlassTheme.ink(GlassTheme.dark ? 0.07 : 0.055)
        opacity: pill.lit ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: GlassTheme.hoverFade } }
    }
    Row {
        anchors.centerIn: parent
        spacing: 5
        Symbol {
            visible: pill.compact || pill.symbolShown
            anchors.verticalCenter: parent.verticalCenter
            size: pill.compact ? 15 : 13
            name: pill.symbol
            color: label.color
        }
        Text {
            id: label
            visible: !pill.compact
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(implicitWidth, pill.width - (hover.hovered ? 52 : 20) - (pill.symbolShown ? 18 : 0))
            text: pill.title
            elide: Text.ElideMiddle
            font.pixelSize: 12
            font.weight: pill.current ? Font.Medium : Font.Normal
            color: pill.current ? GlassTheme.label : GlassTheme.secondaryLabel
        }
    }
    IconButton {
        x: 4
        anchors.verticalCenter: parent.verticalCenter
        visible: hover.hovered && !pill.compact
        size: 11
        icon.name: "close"
        tip: "关闭"
        onClicked: pill.tabs.close(pill.tabId)
    }
    HoverHandler { id: hover }
    TapHandler { onPressedChanged: if (pressed) pill.tabs.current = pill.tabId }
    TapHandler { acceptedButtons: Qt.MiddleButton; onTapped: pill.tabs.close(pill.tabId) }
    TapHandler { acceptedButtons: Qt.RightButton; onTapped: pill.tabs.showMenu(pill.tabId, pill.list === pill.tabs.pinned) }
    DragHandler {
        target: null
        onCentroidChanged: {
            if (!active) return
            const at = pill.parent.mapFromItem(pill, centroid.position)
            const over = pill.parent.childAt(at.x, at.y) as TabPill
            if (over && over !== pill && over.list === pill.list) pill.list.move(pill.index, over.index, 1)
        }
    }
}
