// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T

T.MenuItem {
    id: control
    // Shown at the right, as the keys that do the same.
    property string shortcut: action?.shortcut ? shortcutText(action.shortcut) : ""
    property bool blinking: false
    // See MenuTitle.
    property bool showsAccessKey: false
    // Kept free at the end, for what an item of another kind has there.
    property real endRoom: 0
    // Set when a subclass provides its own tooltip.
    property bool hasCustomToolTip: false
    readonly property bool lit: ((highlighted && enabled) || (menu as Menu)?.chosen === control) && !blinking
    readonly property real symbolStart: (menu as Menu)?.checkColumn ? 25 * GlassTheme.unit : 11 * GlassTheme.unit
    readonly property real naturalWidth: widthFor(title.implicitWidth, keys.implicitWidth)
    readonly property real titleStart: symbolStart + ((menu as Menu)?.besideSymbols.includes(control) ? 21 * GlassTheme.unit : 0)
    readonly property real rightRoom: 12 * GlassTheme.unit + (subMenu ? 24 * GlassTheme.unit : 0) + endRoom
    readonly property bool showsKeys: shortcut !== "" && width - titleStart - rightRoom - (28 * GlassTheme.unit + keys.implicitWidth) >= 48 * GlassTheme.unit

    function widthFor(title: real, keys: real): real {
        return titleStart + title + 12 * GlassTheme.unit + (keys > 0 ? 28 * GlassTheme.unit + keys : 0) + (subMenu ? 24 * GlassTheme.unit : 0) + endRoom
    }
    function shortcutText(shortcut: var): string { return typeof shortcut === "string" ? shortcut : "" }

    font: menu ? menu.font : GlassTheme.fontOf(GlassTheme.Regular)
    implicitWidth: naturalWidth
    implicitHeight: visible ? 24 * GlassTheme.unit : 0
    height: implicitHeight
    padding: 0
    hoverEnabled: false // The menu itself follows the pointer.
    Accessible.ignored: !(menu?.opened ?? true)
    Accessible.expandable: subMenu !== null
    Accessible.expanded: subMenu?.opened ?? false
    // All open menus wait for it to blink, and go together.
    onTriggered: {
        if (subMenu) {
            (menu as MenuBase)?.openBranch(control)
            return
        }
        for (let open = menu as Menu; open; open = (open.parent as MenuItem)?.menu as Menu) open.chosen = control
    }
    // The keys only pass over what is disabled.
    Binding {
        target: control
        property: "enabled"
        value: false
        when: !control.visible && control.menu?.opened === true
    }

    // Qt would take a click for the key that opens the submenu, which also goes
    // to its first item.
    MouseArea {
        anchors.fill: parent
        visible: control.subMenu !== null
        onPressed: (control.menu as Menu)?.openBranch(control)
    }

    background: MenuRow {
        lit: control.lit
        checked: control.checked
    }
    contentItem: Item {
        Symbol {
            id: glyph
            x: control.symbolStart - 1
            size: 15 * GlassTheme.unit
            y: (parent.height - height) / 2
            visible: name !== ""
            enabled: control.enabled
            name: control.icon.name
            color: control.lit ? title.color
                : glyph.isLogo ? glyph.ownColor
                : control.icon.color.a > 0 ? control.icon.color : title.color
        }
        MenuTitle {
            id: title
            x: control.titleStart
            width: Math.max(0, control.width - x - control.rightRoom - (control.showsKeys ? 28 * GlassTheme.unit + keys.implicitWidth : 0))
            height: parent.height
            title: control.text
            showsAccessKey: control.showsAccessKey
            font: control.font
            color: control.lit ? GlassTheme.accentLabel : control.enabled ? GlassTheme.label : GlassTheme.disabledLabel
        }
        Text {
            id: keys
            anchors.right: parent.right
            anchors.rightMargin: 12 * GlassTheme.unit + control.endRoom
            height: parent.height
            visible: control.showsKeys
            text: control.shortcut
            font: control.font
            color: control.lit ? GlassTheme.accentLabel : GlassTheme.disabledLabel
            verticalAlignment: Text.AlignVCenter
        }
        Loader {
            active: !control.hasCustomToolTip && title.truncated && control.lit && (control.menu?.opened ?? false)
            sourceComponent: ToolTip {
                parent: control
                popupType: T.Popup.Window
                visible: true
                text: title.plainText
            }
        }
    }
    arrow: Mark {
        x: control.width - width - 16 * GlassTheme.unit
        y: (control.height - height) / 2
        visible: control.subMenu !== null
        width: 4 * GlassTheme.unit
        height: 8 * GlassTheme.unit
        thickness: 1.8 * GlassTheme.unit
        path: "M 0 0 L 1 0.5 L 0 1"
        color: control.lit ? GlassTheme.accentLabel : control.enabled ? GlassTheme.label : GlassTheme.disabledLabel
    }
    indicator: null
}
