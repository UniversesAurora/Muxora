// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Templates as T

T.MenuItem {
    id: control
    readonly property DropLevel level: menu as DropLevel
    readonly property real point: GlassTheme.unit * 13 / 15
    // As on iPadOS, stronger than the text of a menu of macOS.
    readonly property color ink: enabled ? GlassTheme.dark ? "white" : "black" : GlassTheme.ink(GlassTheme.dark ? 0.4 : 0.3)
    property color symbolColor: ink
    readonly property string symbol: icon.name || (subMenu?.icon.name ?? "")
    // Of the check marks, before the symbols.
    property real column: level?.checkColumn ? 12 * point : 0
    readonly property real titleStart: column + (symbol || level?.hasSymbols ? 47 : 12) * point
    // Shown at the right, as the keys that do the same.
    property string shortcut: typeof action?.shortcut === "string" ? action.shortcut : ""
    property bool showsAccessKey: false // See MenuTitle.
    readonly property real rightPad: (subMenu ? 28 : 12) * point
    readonly property real room: roomFor(keys.implicitWidth)
    readonly property bool showsKeys: shortcut !== "" && width - titleStart - rightPad - (keys.implicitWidth + 24 * point) >= 48 * point
    readonly property real naturalWidth: widthFor(title.implicitWidth, keys.implicitWidth)
    function roomFor(keys: real): real { return (subMenu ? 28 : 12) * point + (keys > 0 ? keys + 24 * point : 0) }
    function widthFor(title: real, keys: real): real { return titleStart + title + roomFor(keys) }
    // How far it has turned into the title of its submenu; -1 for a row.
    property real titled: -1
    property bool wasLit: false
    // The submenu has it for its title.
    readonly property bool taken: {
        const submenu = subMenu as DropLevel
        return submenu !== null && submenu.over && submenu.visible
    }

    // The part of it that the highlight lies on, and what the pointer in the
    // window is on.
    property rect lit: Qt.rect(0, 0, width, height)
    function aim(at: point) {}

    function choose() {
        if (subMenu) level.openBranch(control)
        else click()
    }
    // Qt would take a click for the key that opens the submenu, which also goes
    // to its first item, and cannot turn back one that is going away.
    property bool takesClicks: subMenu !== null
    containmentMask: (level?.leaving ?? false) ? MenuOpener.emptyMask() : null
    MouseArea {
        anchors.fill: parent
        visible: control.takesClicks && (control.menu?.opened ?? true)
        onClicked: mouse => {
            control.aim(mapToItem(null, mouse.x, mouse.y))
            control.choose()
        }
    }

    font: menu ? menu.font : GlassTheme.fontOf(GlassTheme.Regular)
    implicitWidth: naturalWidth
    implicitHeight: 38 * point
    height: implicitHeight
    padding: 0
    hoverEnabled: false // The menu itself follows the pointer.
    Accessible.ignored: !(menu?.opened ?? true)
    Accessible.expandable: subMenu !== null
    Accessible.expanded: subMenu?.opened ?? false
    onTriggered: if (subMenu) level?.openBranch(control)
    background: null
    contentItem: Item {
        opacity: control.taken ? 0 : control.level?.rowsShown ?? 1
        // The highlight that the row had, while it turns into the title.
        RoundRect {
            anchors.fill: parent
            visible: opacity > 0
            opacity: control.wasLit ? 1 - control.titled : 0
            radius: 18 * control.point
            additive: GlassTheme.dark
            color: GlassTheme.dark ? Qt.rgba(1, 1, 1, 0.11) : Qt.rgba(0, 0, 0, 0.12)
        }
        Mark {
            x: 9.75 * control.point
            y: (parent.height - height) / 2
            visible: control.checked
            width: 8 * control.point
            height: 7.6 * control.point
            thickness: 1.6 * control.point
            path: "M 0 0.55 L 0.36 1 L 1 0"
            color: control.ink
        }
        Symbol {
            id: glyph
            x: control.column + 25.25 * control.point - width / 2
            y: (parent.height - height) / 2
            visible: name !== ""
            enabled: control.enabled
            name: control.symbol
            size: 20 * GlassTheme.unit
            color: !control.enabled ? control.ink
                : glyph.isLogo && glyph.brand.a > 0 ? glyph.brand
                : control.symbolColor
        }
        component Title: MenuTitle {
            x: control.titleStart
            width: Math.max(0, control.width - x - (control.showsKeys ? control.room : control.rightPad))
            height: parent.height
            title: control.text
            showsAccessKey: control.showsAccessKey
            color: control.ink
        }
        Title {
            id: title
            font: control.font
            opacity: 1 - Math.max(0, control.titled)
        }
        Title {
            visible: control.titled > 0
            font.family: control.font.family
            font.pixelSize: control.font.pixelSize
            font.weight: Font.DemiBold
            opacity: control.titled
        }
        Text {
            id: keys
            x: parent.width - width - 12 * control.point
            height: parent.height
            visible: control.showsKeys
            text: control.shortcut
            textFormat: Text.PlainText
            font: control.font
            color: GlassTheme.ink(control.enabled ? 0.5 : GlassTheme.dark ? 0.4 : 0.3)
            verticalAlignment: Text.AlignVCenter
        }
        Loader {
            active: title.truncated && control.highlighted && (control.level?.opened ?? false)
            sourceComponent: ToolTip {
                parent: control
                popupType: T.Popup.Window
                visible: true
                text: title.plainText
            }
        }
        Mark {
            x: parent.width - width - 13 * control.point
            y: (parent.height - height) / 2
            visible: control.subMenu !== null || control.titled >= 0
            width: 5.5 * control.point
            height: 10.5 * control.point
            thickness: 1.75 * control.point
            path: "M 0 0 L 1 0.5 L 0 1"
            rotation: 90 * Math.max(0, control.titled)
            color: control.ink
        }
    }
    indicator: null
    arrow: null
}
