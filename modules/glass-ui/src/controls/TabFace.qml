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
    readonly property bool closes: !amongPinned && !compact && !leaving
    readonly property bool unpins: amongPinned && !compact && !column
    // A pin says so where nothing else tells a pinned tab from the others.
    readonly property bool marked: unpins && !bar.pinnedApart
    readonly property bool shaded: amongPinned && (column ? !bar.stacked : compact)
    // In a line the button takes the place of the symbol, so that nothing is
    // kept free for it and the tab stays even. At the side the pointer is on
    // the symbols as the bar unfolds, where a click must not close anything.
    readonly property bool swaps: !column && symbol !== "" && !marked
    // Rows begin at the left, all other tabs have their content in the middle.
    readonly property bool listed: column && (!amongPinned || bar.stacked)
    readonly property real centered: column && !bar.stacked ? pinnedness.value : column ? 0 : 1

    Accessible.role: Accessible.PageTab
    Accessible.name: title
    Accessible.focusable: true
    Accessible.selected: current
    Accessible.onPressAction: bar.flow.choose(tab)

    // Where the button has a place of its own, that is kept always: the title
    // would jump otherwise as the pointer comes.
    readonly property real before: column || symbol !== "" || marked ? sideRoom : buttonRoom
    readonly property real after: listed && !amongPinned ? 2 * gap + buttonSize : column ? sideRoom : before
    readonly property real sideRoom: (column ? 10 : 8) * GlassTheme.unit
    readonly property real buttonRoom: 25 * GlassTheme.unit
    readonly property real markRoom: marked ? buttonSize + gap : 0
    readonly property real symbolRoom: symbol !== "" ? symbolSize + gap : 0

    // For the width that the tab is about to have: the text is not cut anew
    // on the way there. Where it will not be seen, it fades as it is.
    function measure() {
        const wide = listed ? restWidth + bar.restWidth - bar.width : restWidth
        if (compact || wide < 60 * GlassTheme.unit) return
        titleRoom = Math.max(0, wide - before - after - markRoom - symbolRoom)
    }
    property real titleRoom: 0
    onRestWidthChanged: measure()
    onCompactChanged: measure()
    onBeforeChanged: measure()
    onAfterChanged: measure()
    onMarkRoomChanged: measure()
    onSymbolRoomChanged: measure()

    SpringValue {
        id: pinnedness
        target: tab.amongPinned ? 1 : 0
        enabled: !GlassTheme.reduceMotion
        response: 0.344
        tolerance: 0.002
    }
    SpringValue {
        id: shade
        target: tab.shaded ? 1 : 0
        enabled: !GlassTheme.reduceMotion
        response: 0.344
        tolerance: 0.002
    }
    RoundRect {
        anchors.fill: parent
        radius: height / 2
        color: GlassTheme.ink(GlassTheme.dark ? 0.07 : 0.05)
        opacity: shade.value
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
        readonly property real alone: tab.markRoom + (tab.symbol !== "" ? tab.symbolSize : 0)
        readonly property real groupWidth: tab.markRoom + tab.symbolRoom + label.width
        // Where the symbol alone is, it is in the middle as well.
        readonly property real atSide: Math.min(tab.gap, (tab.width - tab.symbolSize) / 2)
        // The title gives its room away as it fades.
        readonly property real shown: alone + (groupWidth - alone) * label.opacity
        readonly property real inMiddle: Math.max((tab.width - shown) / 2, tab.before * label.opacity)
        readonly property real start: atSide + (inMiddle - atSide) * tab.centered
        width: tab.width
        height: tab.height
        clip: tab.width < groupWidth + 2 * tab.gap
        opacity: tab.compact || tab.column ? 1 : Math.max(0, Math.min(1, tab.width / (16 * GlassTheme.unit) - 1.5))
        Symbol {
            id: symbolSpace
            x: content.start + tab.markRoom
            y: (tab.height - height) / 2
            size: tab.symbolSize
            name: tab.symbol
            color: label.color
            visible: tab.symbol !== "" && opacity > 0
            opacity: tab.swaps ? 1 - action.opacity : 1
            scale: 0.7 + 0.3 * opacity
        }
        Text {
            id: label
            x: content.start + tab.markRoom + tab.symbolRoom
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
        readonly property bool wanted: tab.marked || (tab.hovered && (tab.closes || tab.unpins))
        active: (wanted || opacity > 0) && tab.restWidth > 60 * GlassTheme.unit
        opacity: wanted ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 160 } }
        x: tab.column ? tab.width - width - 8 * GlassTheme.unit
            : tab.marked ? content.start
            : tab.swaps ? content.start + (tab.symbolSize - width) / 2 : 5 * GlassTheme.unit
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
