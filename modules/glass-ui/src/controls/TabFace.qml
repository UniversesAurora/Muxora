// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// One tab of a TabBar. It only draws over the pill of the bar; what is below
// the text belongs to the bar where the tab is the current one.
TabShell {
    id: tab
    required property string title
    required property string symbol
    // More than one where it stands for all that is dragged.
    required property int count

    readonly property real buttonSize: (column ? 20 : 16) * GlassTheme.unit
    readonly property real symbolSize: (column ? 16 : 13) * GlassTheme.unit
    readonly property real gap: (column ? 10 : 5) * GlassTheme.unit
    // Without a title the symbol is in the middle, where a click is for the tab.
    readonly property bool closes: !amongPinned && titled && label.opacity > 0.9 && !leaving
    readonly property bool unpins: amongPinned && !compact && !column
    // A pin says so where nothing else tells a pinned tab from the others.
    readonly property bool marked: unpins && !bar.pinnedApart
    readonly property bool shaded: amongPinned && (column ? !bar.stacked : compact)
    // In a line the button takes the place of the symbol, so that nothing is
    // kept free for it and the tab stays even. Not in the middle of a tab,
    // where the symbol is beside a very short title.
    // In a column it lies away from the edge of the window: there the pointer
    // is as the bar unfolds, and a click must not close anything.
    readonly property bool closesAtEnd: column && !bar.onRight
    readonly property bool swaps: symbol !== "" && !marked && (column ? bar.onRight : label.implicitWidth >= buttonSize)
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
    readonly property real before: closesAtEnd || swaps || marked ? sideRoom : column ? sideRoom + buttonSize : buttonRoom
    readonly property real after: listed && !amongPinned && closesAtEnd ? 2 * gap + buttonSize : column ? sideRoom : before
    readonly property real sideRoom: indent + (column ? 10 : 8) * GlassTheme.unit
    readonly property real buttonRoom: 25 * GlassTheme.unit
    readonly property real markRoom: marked ? buttonSize + gap : 0
    readonly property real symbolRoom: symbol !== "" ? symbolSize + gap : 0

    // For the width that the tab is about to have: the text is not cut anew
    // on the way there. Where it will not be seen, it fades as it is.
    // One that would be cut down to a few letters is not shown at all.
    function measure() {
        const wide = listed ? restWidth + bar.restWidth - bar.width : restWidth
        const room = wide - before - after - markRoom - symbolRoom
        titled = !compact && room >= Math.min(Math.ceil(label.implicitWidth), 44 * GlassTheme.unit)
        if (titled) titleRoom = room
    }
    property real titleRoom: 0
    property bool titled: false
    onTitleChanged: measure()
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
    // Smaller than it is high it is a dot, which fits into the round end of the
    // bar.
    RoundRect {
        anchors.centerIn: parent
        width: parent.width
        height: tab.column ? parent.height : Math.min(parent.height, width)
        radius: height / 2
        color: Qt.alpha(tab.tint, tab.tint.a * (tab.current ? 0.2 : GlassTheme.dark ? 0.32 : 0.24))
        visible: tab.tint.a > 0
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
        readonly property real start: atSide + (inMiddle - atSide) * tab.centered + tab.indent
        width: tab.width
        height: tab.height
        clip: tab.width < groupWidth + 2 * tab.gap
        opacity: tab.buried ? 0 : 1
        Behavior on opacity { NumberAnimation { duration: 150 } }
        Symbol {
            id: symbolSpace
            x: content.start + tab.markRoom
            y: (tab.height - height) / 2
            size: tab.symbolSize
            name: tab.symbol
            shaded: true
            color: tab.tint.a > 0 ? Qt.tint(GlassTheme.label, Qt.alpha(tab.tint, 0.75)) : label.color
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
            property real shown: tab.titled ? 1 : 0
            // A new one is in place at once.
            Behavior on shown { enabled: tab.visible && tab.opacity === 1; NumberAnimation { duration: 150 } }
            // Comes and goes with the width as well.
            readonly property real least: tab.symbolSize + 24 * GlassTheme.unit
            readonly property real range: tab.restWidth > least ? Math.min(32 * GlassTheme.unit, tab.restWidth - least) : 32 * GlassTheme.unit
            opacity: Math.min(shown, Math.max(0, (tab.width - least) / range))
            visible: opacity > 0 && !tab.naming
            onImplicitWidthChanged: tab.measure()
        }
    }

    Loader {
        active: tab.naming
        x: label.x - 4 * GlassTheme.unit
        y: (tab.height - height) / 2
        width: Math.max(0, tab.width - x - 8 * GlassTheme.unit)
        height: 20 * GlassTheme.unit
        sourceComponent: NameField { shell: tab; name: tab.title; font: label.font }
    }
    Loader {
        id: action
        readonly property bool wanted: tab.naming ? false : tab.marked || (tab.hovered && (tab.closes || tab.unpins))
        active: wanted || opacity > 0
        opacity: wanted ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 160 } }
        x: tab.closesAtEnd ? tab.width - width - 8 * GlassTheme.unit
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
                    x: (parent.width - width) / 2
                    y: (parent.height - height) / 2
                    name: tab.unpins ? "pin" : "close"
                    size: (tab.column ? 12 : 10) * GlassTheme.unit
                    color: button.hovered || button.down ? GlassTheme.label : GlassTheme.secondaryLabel
                }
            }
        }
    }

    // How many tabs come along, at the corner as on all that is dragged on macOS.
    RoundRect {
        visible: tab.count > 1
        anchors { right: parent.right; top: parent.top; margins: -4 * GlassTheme.unit }
        width: Math.max(height, number.implicitWidth + 8 * GlassTheme.unit)
        height: 16 * GlassTheme.unit
        radius: height / 2
        color: GlassTheme.destructive
        Text {
            id: number
            anchors.centerIn: parent
            text: tab.count
            color: "white"
            font: ControlFont.sized(GlassTheme.baseFont, 11 * GlassTheme.unit)
        }
    }
    ToolTip {
        text: tab.title
        visible: tab.hovered && !tab.held && !tab.naming && !tab.bar.dragging && (tab.compact || label.truncated || !label.visible)
    }

    draggable: !(action.item as T.AbstractButton)?.down
    TapHandler {
        enabled: !tab.buried && !tab.naming
        onPressedChanged: if (pressed && !(action.item as T.AbstractButton)?.hovered) tab.bar.flow.choose(tab)
    }
    TapHandler { enabled: !tab.buried; acceptedButtons: Qt.MiddleButton; onTapped: tab.bar.middleClicked(tab.tabId) }
}
