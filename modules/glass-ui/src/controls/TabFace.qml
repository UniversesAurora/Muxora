// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// One tab of a TabBar. It only draws over the pill of the bar; what is below
// the text belongs to the bar where the tab is the current one.
TabItem {
    id: tab
    required property string title
    required property string symbol
    required property TabBar bar

    readonly property bool column: bar.arrangement === TabFlow.Column
    readonly property real buttonSize: (column ? 20 : 16) * GlassTheme.unit
    readonly property real symbolSize: (column ? 16 : 13) * GlassTheme.unit
    readonly property real gap: (column ? 10 : 5) * GlassTheme.unit
    // Only the pinned ones that show their title have a button without the
    // pointer: it is what tells them apart.
    readonly property bool unpins: amongPinned && !compact && !column
    readonly property bool closes: !amongPinned && !compact && !leaving
    // Rows begin at the left, all other tabs have their content in the middle.
    readonly property bool listed: column && (!amongPinned || bar.stacked)
    readonly property real centered: column && !bar.stacked ? pinnedness.value : column ? 0 : 1

    Accessible.role: Accessible.PageTab
    Accessible.name: title
    Accessible.focusable: true
    Accessible.selected: current
    Accessible.onPressAction: bar.flow.choose(tab)

    // Room for the button is kept always: the title would jump otherwise as
    // the pointer comes.
    readonly property real buttonRoom: 25 * GlassTheme.unit
    readonly property real before: column ? gap : buttonRoom
    readonly property real after: listed && !amongPinned ? 2 * gap + buttonSize : 8 * GlassTheme.unit

    // For the width that the tab is about to have: the text is not cut anew
    // on the way there. Where it will not be seen, it fades as it is.
    function measure() {
        if (compact || restWidth < 60 * GlassTheme.unit) return
        roomy = symbol !== "" && (column || restWidth >= 90 * GlassTheme.unit)
        titleRoom = Math.max(0, restWidth - before - after - (roomy ? symbolSize + gap : 0))
    }
    property bool roomy: symbol !== "" // for the symbol beside the title
    property real titleRoom: 0
    onRestWidthChanged: measure()
    onCompactChanged: measure()
    onBeforeChanged: measure()
    onAfterChanged: measure()

    SpringValue {
        id: pinnedness
        target: tab.amongPinned ? 1 : 0
        enabled: !GlassTheme.reduceMotion
        response: 0.344
        tolerance: 0.002
    }
    // A pinned tab always lies on something.
    RoundRect {
        anchors.fill: parent
        radius: height / 2
        color: GlassTheme.ink(GlassTheme.dark ? 0.07 : 0.05)
        opacity: pinnedness.value
        visible: opacity > 0 && !tab.current
    }
    RoundRect {
        anchors.fill: parent
        radius: height / 2
        color: GlassTheme.ink(GlassTheme.dark ? 0.07 : 0.05)
        opacity: tab.hovered && !tab.current && !tab.leaving ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: 150 } }
    }
    Rectangle {
        x: -1
        anchors.verticalCenter: parent.verticalCenter
        width: 1
        height: 16 * GlassTheme.unit
        color: GlassTheme.ink(0.12)
        opacity: tab.parted ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: 200 } }
    }

    Item {
        id: content
        readonly property real groupWidth: symbolSpace.visible ? symbolSpace.width + (label.visible ? label.width : -tab.gap) : label.width
        // Where the symbol alone is, it is in the middle as well.
        readonly property real atSide: Math.min(tab.gap, (tab.width - tab.symbolSize) / 2)
        readonly property real inMiddle: Math.max((tab.width - shown) / 2, tab.before * label.opacity)
        // The title gives its room away as it fades.
        readonly property real shown: symbolSpace.visible ? tab.symbolSize + (groupWidth - tab.symbolSize) * label.opacity : groupWidth
        width: tab.width
        height: tab.height
        clip: tab.width < groupWidth + 2 * tab.gap
        opacity: tab.compact ? 1 : Math.max(0, Math.min(1, tab.width / (16 * GlassTheme.unit) - 1.5))
        Item {
            id: symbolSpace
            // Where there is little room, the title has more use for it.
            readonly property bool shown: tab.symbol !== "" && (tab.compact || tab.roomy)
            x: content.atSide + (content.inMiddle - content.atSide) * tab.centered
            width: shown ? tab.symbolSize + tab.gap : 0
            height: parent.height
            visible: shown
            Symbol {
                y: (parent.height - height) / 2
                size: tab.symbolSize
                name: tab.symbol
                color: label.color
            }
        }
        Text {
            id: label
            x: symbolSpace.x + symbolSpace.width
            height: parent.height
            width: Math.min(Math.ceil(implicitWidth), tab.titleRoom)
            verticalAlignment: Text.AlignVCenter
            text: tab.title
            textFormat: Text.PlainText
            elide: Text.ElideMiddle
            font: {
                const font = ControlFont.sized(GlassTheme.baseFont, (tab.column ? 13 : 12) * GlassTheme.unit)
                if (tab.current) font.weight = tab.column ? Font.Medium : Font.DemiBold
                return font
            }
            color: GlassTheme.label
            opacity: Math.max(0, Math.min(1, (tab.width - tab.symbolSize - 24 * GlassTheme.unit) / (32 * GlassTheme.unit)))
            visible: opacity > 0 && tab.titleRoom > 12 * GlassTheme.unit
        }
    }

    Loader {
        id: action
        active: (tab.closes && (tab.hovered || opacity > 0) && tab.restWidth > 60 * GlassTheme.unit) || tab.unpins
        opacity: tab.unpins || (tab.hovered && tab.closes) ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 160 } }
        x: tab.column ? tab.width - width - 8 * GlassTheme.unit : 5 * GlassTheme.unit
        y: (tab.height - height) / 2
        sourceComponent: T.AbstractButton {
            id: button
            implicitWidth: tab.buttonSize
            implicitHeight: tab.buttonSize
            focusPolicy: Qt.NoFocus
            Accessible.name: tab.unpins ? qsTr("Unpin") : qsTr("Close")
            onClicked: tab.unpins ? tab.bar.unpinWanted(tab.tabId) : tab.bar.closeWanted(tab.tabId)
            // Its ground only shows under the pointer.
            background: RoundRect {
                radius: height / 2
                color: GlassTheme.ink(button.down ? 0.2 : 0.1)
                opacity: button.hovered || button.down ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: 150 } }
            }
            contentItem: Item {
                Symbol {
                    anchors.centerIn: parent
                    name: tab.unpins ? "pin" : "close"
                    size: (tab.column ? 12 : 10) * GlassTheme.unit
                    color: button.hovered || button.down ? GlassTheme.label : GlassTheme.secondaryLabel
                }
            }
        }
    }

    HoverHandler { id: hover }
    hovered: hover.hovered
    TapHandler {
        onPressedChanged: if (pressed && !(action.item as T.AbstractButton)?.hovered) tab.bar.flow.choose(tab)
    }
    TapHandler { acceptedButtons: Qt.MiddleButton; onTapped: tab.bar.closeWanted(tab.tabId) }
    TapHandler { acceptedButtons: Qt.RightButton; onTapped: tab.bar.menuWanted(tab.tabId) }
    DragHandler {
        target: null
        dragThreshold: 4
        enabled: !(action.item as T.AbstractButton)?.down
        function place(): point { return tab.bar.flow.mapFromItem(null, centroid.scenePosition) }
        onActiveChanged: active ? tab.bar.flow.take(tab, place()) : Qt.callLater(tab.bar.flow.drop)
        onCentroidChanged: if (active) tab.bar.flow.carry(place())
        onCanceled: tab.bar.flow.cancel() // comes after the end
    }
}
