// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T

T.MenuItem {
    id: control
    property color symbolColor: GlassTheme.label
    readonly property real room: 14 * GlassTheme.unit
    readonly property real titleStart: icon.name ? room + 27 * GlassTheme.unit : room

    font: menu ? menu.font : GlassTheme.fontOf(GlassTheme.Regular)
    implicitWidth: titleStart + title.implicitWidth + room
    implicitHeight: 32 * GlassTheme.unit
    height: implicitHeight
    padding: 0
    hoverEnabled: true
    background: RoundRect {
        radius: (control.menu as DropMenu)?.rowRadius ?? 0
        color: control.highlighted || control.down ? GlassTheme.ink(GlassTheme.dark ? 0.15 : 0.12) : "transparent"
    }
    contentItem: Item {
        Symbol {
            x: control.room
            y: (parent.height - height) / 2
            visible: name !== ""
            name: control.icon.name
            size: 17 * GlassTheme.unit
            color: control.enabled ? control.symbolColor : GlassTheme.disabledLabel
        }
        Text {
            id: title
            x: control.titleStart
            width: control.width - x - control.room
            height: parent.height
            text: control.text
            textFormat: Text.PlainText
            font: control.font
            color: control.enabled ? GlassTheme.label : GlassTheme.disabledLabel
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
    }
}
