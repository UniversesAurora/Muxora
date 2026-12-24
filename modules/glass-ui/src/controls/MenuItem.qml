// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T

T.MenuItem {
    id: control
    // Shown at the right, as the keys that do the same.
    property string shortcut: action?.shortcut ? shortcutText(action.shortcut) : ""
    property bool blinking: false
    readonly property bool lit: ((highlighted && enabled) || (menu as Menu)?.chosen === control) && !blinking
    readonly property real symbolStart: (menu as Menu)?.checkColumn ? 25 : 11
    readonly property real titleStart: symbolStart + ((menu as Menu)?.besideSymbols.includes(control) ? 21 : 0)

    function shortcutText(shortcut: var): string { return typeof shortcut === "string" ? shortcut : "" }

    font: menu ? menu.font : GlassTheme.fontOf(GlassTheme.Regular)
    implicitWidth: titleStart + title.implicitWidth + 12 + (keys.text ? 28 + keys.implicitWidth : 0) + (subMenu ? 24 : 0)
    implicitHeight: visible ? 24 : 0
    height: implicitHeight
    padding: 0
    onTriggered: if (menu instanceof Menu) menu.chosen = control

    background: MenuRow {
        lit: control.lit
        checked: control.checked
    }
    contentItem: Item {
        Symbol {
            x: control.symbolStart - 1
            size: 15
            y: (parent.height - height) / 2
            visible: name !== ""
            name: control.icon.name
            color: title.color
        }
        Text {
            id: title
            x: control.titleStart
            width: control.width - x - 12 - (keys.text ? 28 + keys.implicitWidth : 0) - (control.subMenu ? 24 : 0)
            height: parent.height
            text: control.text
            font: control.font
            color: control.lit ? "white" : control.enabled ? GlassTheme.label : GlassTheme.disabledLabel
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
        Text {
            id: keys
            anchors.right: parent.right
            anchors.rightMargin: 12
            height: parent.height
            text: control.shortcut
            font: control.font
            color: control.lit ? "white" : GlassTheme.disabledLabel
            verticalAlignment: Text.AlignVCenter
        }
    }
    arrow: Mark {
        x: control.width - width - 16
        y: (control.height - height) / 2
        visible: control.subMenu !== null
        width: 4
        height: 8
        thickness: 1.8
        path: "M 0 0 L 1 0.5 L 0 1"
        color: control.lit ? "white" : control.enabled ? GlassTheme.label : GlassTheme.disabledLabel
    }
    indicator: null
}
