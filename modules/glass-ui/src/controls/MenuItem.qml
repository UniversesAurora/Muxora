// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T

T.MenuItem {
    id: control
    // Shown at the right, as the keys that do the same.
    property string shortcut: action?.shortcut ? shortcutText(action.shortcut) : ""
    property bool blinking: false
    // An ampersand in the text stands before the key that chooses the item. It
    // is underlined only on demand, as Windows does it; macOS has none.
    property bool showsAccessKey: false
    // Kept free at the end, for what an item of another kind has there.
    property real endRoom: 0
    readonly property bool lit: ((highlighted && enabled) || (menu as Menu)?.chosen === control) && !blinking
    readonly property real symbolStart: (menu as Menu)?.checkColumn ? 25 * GlassTheme.unit : 11 * GlassTheme.unit
    readonly property real naturalWidth: widthFor(title.implicitWidth, keys.implicitWidth)
    readonly property real titleStart: symbolStart + ((menu as Menu)?.besideSymbols.includes(control) ? 21 * GlassTheme.unit : 0)

    function widthFor(title: real, keys: real): real {
        return titleStart + title + 12 * GlassTheme.unit + (keys > 0 ? 28 * GlassTheme.unit + keys : 0) + (subMenu ? 24 * GlassTheme.unit : 0) + endRoom
    }
    // Translations add the key in brackets where their script has no such
    // letter: 打开(&O).
    function title(text: string): string {
        if (!text.includes("&")) return text
        if (!showsAccessKey) return text.replace(/\(&[^&]\)/, "").replace(/&(.)/g, "$1")
        return text.replace(/</g, "&lt;").replace(/&(?!lt;)(.)/g, (match, key) => key === "&" ? "&amp;" : `<u>${key}</u>`)
    }
    function shortcutText(shortcut: var): string { return typeof shortcut === "string" ? shortcut : "" }

    font: menu ? menu.font : GlassTheme.fontOf(GlassTheme.Regular)
    implicitWidth: naturalWidth
    implicitHeight: visible ? 24 * GlassTheme.unit : 0
    height: implicitHeight
    padding: 0
    hoverEnabled: false // The menu itself follows the pointer.
    // All open menus wait for it to blink, and go together.
    onTriggered: {
        if (subMenu) return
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
            x: control.symbolStart - 1
            size: 15 * GlassTheme.unit
            y: (parent.height - height) / 2
            visible: name !== ""
            name: control.icon.name
            color: control.icon.color.a > 0 && !control.lit ? control.icon.color : title.color
        }
        Text {
            id: title
            x: control.titleStart
            width: control.width - x - 12 * GlassTheme.unit - (keys.text ? 28 * GlassTheme.unit + keys.implicitWidth : 0) - (control.subMenu ? 24 * GlassTheme.unit : 0) - control.endRoom
            height: parent.height
            text: control.title(control.text)
            textFormat: control.showsAccessKey ? Text.StyledText : Text.PlainText
            font: control.font
            color: control.lit ? "white" : control.enabled ? GlassTheme.label : GlassTheme.disabledLabel
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
        Text {
            id: keys
            anchors.right: parent.right
            anchors.rightMargin: 12 * GlassTheme.unit + control.endRoom
            height: parent.height
            text: control.shortcut
            font: control.font
            color: control.lit ? "white" : GlassTheme.disabledLabel
            verticalAlignment: Text.AlignVCenter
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
        color: control.lit ? "white" : control.enabled ? GlassTheme.label : GlassTheme.disabledLabel
    }
    indicator: null
}
