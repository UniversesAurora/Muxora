// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T
import GlassUi

// One entry of a snug TabBar: a symbol, and the name beside it as far as there
// is room.
TabShell {
    id: tab
    required property string title
    required property string symbol
    required property int count
    readonly property real size: 32 * GlassTheme.unit
    readonly property real nameWidth: Math.min(Math.ceil(name.implicitWidth), tab.bar.greatestNameWidth)
    // In a column all are as wide as the widest, with the same room at its end
    // as a symbol has.
    ownWidth: size + nameWidth + (column ? 12 : 8) * GlassTheme.unit

    Accessible.role: Accessible.PageTab
    Accessible.name: title
    Accessible.focusable: true
    Accessible.selected: current
    Accessible.onPressAction: bar.flow.choose(tab)

    RoundRect {
        anchors.fill: parent
        anchors.margins: 2 * GlassTheme.unit
        radius: height / 2
        color: tab.tint.a > 0 ? Qt.alpha(tab.tint, tab.tint.a * (GlassTheme.dark ? 0.32 : 0.24)) : GlassTheme.ink(0.1)
        // Lifted it has the ground of the current one.
        visible: opacity > 0
        opacity: tab.tint.a > 0 || (tab.hovered && !tab.current) || (tab.held && !tab.current) ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: GlassTheme.hoverFade } }
    }
    Item {
        anchors.fill: parent
        clip: name.visible && name.opacity < 1
        Symbol {
            id: symbolSpace
            x: tab.column && tab.bar.onRight ? tab.width - width - 8 * GlassTheme.unit : 8 * GlassTheme.unit
            y: (parent.height - height) / 2
            size: 16 * GlassTheme.unit
            name: tab.symbol
            shaded: true
            color: symbolSpace.isLogo ? (symbolSpace.brand.a > 0 ? symbolSpace.brand : GlassTheme.glassLabel)
                : tab.tint.a > 0 ? Qt.tint(GlassTheme.glassLabel, Qt.alpha(tab.tint, 0.75)) : GlassTheme.glassLabel
        }
        Text {
            id: name
            x: tab.column && tab.bar.onRight ? tab.width - tab.size - width : tab.column ? tab.size : 29 * GlassTheme.unit
            width: tab.nameWidth
            height: parent.height
            verticalAlignment: Text.AlignVCenter
            text: tab.title
            textFormat: Text.PlainText
            elide: Text.ElideRight
            font: GlassTheme.fontOf(GlassTheme.Regular)
            color: GlassTheme.glassLabel
            opacity: Math.max(0, Math.min(1, tab.column ? (tab.width - tab.size - width) / (10 * GlassTheme.unit)
                                                        : 2 * (tab.width - tab.size) / (tab.ownWidth - tab.size) - 1))
            visible: opacity > 0
        }
    }
    CountMark { count: tab.count }
    ToolTip {
        text: tab.title
        visible: tab.hovered && !tab.held && !tab.bar.dragging && (name.opacity < 0.5 ? !tab.column : name.truncated)
    }
    TapHandler {
        gesturePolicy: TapHandler.DragThreshold
        onTapped: {
            if (tapCount === 1) tab.bar.flow.choose(tab)
            else if (tapCount === 2) tab.bar.doubleClicked(tab.tabId)
        }
    }
    TapHandler { acceptedButtons: Qt.MiddleButton; onTapped: tab.bar.middleClicked(tab.tabId) }
}
