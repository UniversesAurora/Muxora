// SPDX-License-Identifier: MIT
import QtQuick

// What a page says where it has nothing to show: a symbol, a title, a line of
// explanation, and perhaps a button to do something about it.
Column {
    id: root
    property alias symbol: symbol.name
    property alias title: title.text
    property alias detail: detail.text
    default property alias actions: buttons.data

    anchors.centerIn: parent
    width: Math.min(parent?.width - 32 * GlassTheme.unit, 380 * GlassTheme.unit)
    spacing: 6 * GlassTheme.unit

    Symbol {
        id: symbol
        name: ""
        visible: name !== ""
        anchors.horizontalCenter: parent.horizontalCenter
        height: size + 14 * GlassTheme.unit
        size: 48 * GlassTheme.unit
        color: GlassTheme.tertiaryLabel
    }
    component Line: Label {
        width: root.width
        visible: text !== ""
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        font.pixelSize: 15 * GlassTheme.unit
        color: GlassTheme.secondaryLabel
    }
    Line {
        id: title
        font.weight: Font.Bold
    }
    Line { id: detail }
    Row {
        id: buttons
        visible: children.length > 0
        anchors.horizontalCenter: parent.horizontalCenter
        topPadding: 12 * GlassTheme.unit
        spacing: 8 * GlassTheme.unit
    }
}
